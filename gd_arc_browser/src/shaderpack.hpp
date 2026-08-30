// Reader for Grim Dawn .ssh shader collections, and just enough DXBC
// reflection to bind the game's shaders from D3D11 without d3dcompiler.
//
// SSH v4 (from GraphicsShader2::Initialize) is a list of per-hardware profiles:
//
//   "SSH" ver(4)
//   repeat: u32 nameLen, char name[nameLen], u32 blockSize, u8 block[blockSize]
//
// Shipped files carry: GeForce3, GeForce4, GeForce5, GeForce6, R200,
// Radeon9000, DirectX11, XBoxOne. Everything but the last two holds legacy D3D9
// token streams; the DirectX11 block holds real DXBC containers compiled as
// vs_5_0 / ps_5_0, which D3D11 can consume directly.
//
// The DXBC chunks we care about:
//   RDEF  constant buffer + bound resource reflection (names, offsets, slots)
//   ISGN  input signature, which drives the input layout
//
// The DirectX11 block is not a bare pile of DXBC. It is three length-prefixed
// records, { u32 tag, u32 size, u8 payload[size] }, which tile the block
// exactly in all 271 shipped shaders:
//
//   tag 0   parameter table -- u32 count, then per parameter
//           { u32 nameLen, char name[], u32 type, u32 arrayCount, float4 default }.
//           The type codes are the same ones .msh materials use: 7 string,
//           8 float2, 9 float3, 10 float. This is the list a material's
//           parameters bind against.
//   tag 1   the constant and resource pool -- u32 count, then per entry a u32
//           type and a payload:
//             0 int | 1 bool | 2 string | 5 vertex program | 6 pixel program
//             8 float2 | 9 float3 | 10 float | 11 float4 | 15 texture name
//           (types 12, 13 and 7 are remapped to 9, 11 and 15 on read.)
//           A program is { bindCount, bind[bindCount], u32 size, DXBC[size] },
//           where a bind is five u32 -- write parameter `param` at byte
//           `offset` of the constant buffer.
//   tag 2   the style table -- u32 count, then per style a length-prefixed
//           name, an i32 sort order, a pass count, and per pass a state count
//           and that many { u32 kind, u32 slot, u32 fromPool, u32 index }.
//
// **Which programs a style runs** is the chain the viewer needs, and it is
// this: a pass state of kind 1 is the vertex program and kind 2 the pixel
// program. Its `index` goes through the parameter table -- whose last two
// fields are a "has default" flag and a **pool index**, not two more float
// defaults -- and lands on a pool entry of type 5 or 6.
//
//     style -> pass -> state{kind 1|2} -> parameter[index].pool -> DXBC
//
// All three readings tile: the DirectX11 block is accounted for exactly in
// 271 of 271 shipped shaders, and all 5,834 vertex and pixel pass states
// resolve to a pool entry of the matching type. See docs/SSH.md.

#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace gdarc {

struct ShaderProfile {
    std::string name;
    std::size_t offset{0};
    std::span<const std::uint8_t> block;
};

enum class ShaderKind { Unknown, Vertex, Pixel, Geometry, Hull, Domain, Compute };

struct CBufferVar {
    std::string name;
    std::uint32_t offset{0};
    std::uint32_t size{0};
};

struct CBufferInfo {
    std::string name;
    std::uint32_t size{0};
    std::vector<CBufferVar> vars;

    [[nodiscard]] const CBufferVar* find(std::string_view n) const;
};

struct BoundResource {
    std::string name;
    std::uint32_t type{0};       // 2 = texture, 3 = sampler
    std::uint32_t slot{0};
};

struct SignatureElement {
    std::string semantic;
    std::uint32_t index{0};
    std::uint32_t reg{0};
    std::uint32_t mask{0};
    std::uint32_t componentType{0};
};

// One entry of the shader's parameter table (tag 0).
struct ShaderParam {
    std::string name;
    std::uint32_t type{};        // 7 string, 8 float2, 9 float3, 10 float
    std::uint32_t count{1};
    // The record's last two fields. The loader zeroes the parameter's "has an
    // explicit value" slot as it reads, so at load time every bind resolves
    // through this pool index -- which is what makes a style's programs
    // findable at all.
    bool hasDefault{false};
    std::uint32_t poolIndex{0xFFFFFFFFu};
};

// One entry of the constant / resource pool (tag 1).
struct ShaderPoolEntry {
    std::uint32_t type{};             // see the header comment
    std::string name;                 // types 2 and 15
    std::uint32_t words[4]{};         // numeric types, raw bits
    std::size_t program{static_cast<std::size_t>(-1)};   // types 5 and 6

    [[nodiscard]] bool is_program() const noexcept { return type == 5 || type == 6; }
};

// "Apply `index`, taken from the pool or the parameter table, as `kind` at
// `slot`." Kind 1 is the vertex program and kind 2 the pixel program; the rest
// are render state and parameter binds whose meanings are not established.
struct ShaderPassState {
    std::uint32_t kind{}, slot{}, fromPool{}, index{};
};

struct ShaderPass {
    std::vector<ShaderPassState> states;
};

struct ShaderStyle {
    std::string name;                 // what FindStyleByName looks up
    std::int32_t sortOrder{0};
    std::vector<ShaderPass> passes;
};

// "Write parameter `param` at `offset` in the constant buffer, `size` bytes."
struct ShaderBind {
    std::uint32_t kind{};
    std::uint32_t offset{};
    std::uint32_t size{};
    std::uint32_t flags{};
    std::uint32_t param{};
};

struct ShaderBlob {
    std::span<const std::uint8_t> bytecode;
    // False when the payload is not a DXBC container at all. Eight shipped
    // shaders carry a legacy D3D9 token stream (version word 0x FFFF0101) in
    // the DirectX11 pool, apparently never recompiled. D3D11 cannot consume
    // one, so the viewer reports it rather than pretending the pass will bind.
    bool container{false};
    ShaderKind kind{ShaderKind::Unknown};
    int major{0}, minor{0};
    std::vector<CBufferInfo> cbuffers;
    std::vector<BoundResource> resources;
    std::vector<SignatureElement> inputs;
};

// A program is one shader plus the constant bindings the block declares for
// it. `blob` indexes ShaderPack::d3d11.
struct ShaderProgram {
    std::uint32_t stage{};              // 5 vertex, 6 pixel
    std::vector<ShaderBind> binds;
    std::size_t blob{0};
};

struct ShaderPack {
    bool valid{false};
    std::string error;
    std::vector<ShaderProfile> profiles;
    std::vector<ShaderBlob> d3d11;      // blobs from the DirectX11 profile

    std::vector<ShaderParam> params;    // tag 0
    std::vector<ShaderPoolEntry> pool;  // tag 1
    std::vector<ShaderProgram> programs;// the pool's type 5 and 6 entries
    std::vector<ShaderStyle> styles;    // tag 2
    std::uint32_t declaredPrograms{0};  // the pool count the block declares
    bool blockTiled{false};             // the three records accounted for it

    [[nodiscard]] const ShaderBlob* first(ShaderKind k) const;

    // The first vertex/pixel pair, which is the shader's main pass. Kept as a
    // floor for a block whose style table did not parse.
    [[nodiscard]] bool main_pass(std::size_t& vs, std::size_t& ps) const;

    [[nodiscard]] std::size_t find_style(std::string_view name) const;

    // The programs a style's pass actually runs, as indices into `d3d11`.
    // This is the chain the header describes; false when the pass declares
    // neither stage.
    [[nodiscard]] bool style_programs(std::size_t style, std::size_t pass,
                                      std::size_t& vsBlob, std::size_t& psBlob) const;

    // The style the viewer should show by default: the first of the names the
    // engine uses for a plain lit pass that this shader actually has, else 0.
    [[nodiscard]] std::size_t preferred_style() const;

    [[nodiscard]] std::string summary() const;
};

// `data` must stay alive for as long as the returned pack is used: blobs are
// spans into it, not copies.
[[nodiscard]] ShaderPack parse_ssh(std::span<const std::uint8_t> data);

// Standalone DXBC reflection, exposed for tooling.
[[nodiscard]] bool reflect_dxbc(std::span<const std::uint8_t> blob, ShaderBlob& out);

[[nodiscard]] const char* kind_name(ShaderKind k) noexcept;

// Names the established parameter type codes; anything else comes back as its
// number.
[[nodiscard]] std::string param_type_name(std::uint32_t t);

}  // namespace gdarc
