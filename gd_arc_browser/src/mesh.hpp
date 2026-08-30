// Parser for Grim Dawn .msh meshes (MSH versions 2 and 3).
//
// MSH is a flat TLV stream:  "MSH" ver | { u32 sectionId, u32 size, u8 body[size] }*
//
// Versions 2 and 3 share the container and every section layout; v2 is simply
// the older stamp, used by 2,719 of the 8,286 shipped meshes (mostly the
// expansion art). Nothing about the body differs, which is why the same
// handlers run for both. See tools/mshscan.cpp for the census that establishes
// this: both versions walk their TLV chain to the exact end of file, and both
// produce the same four vertex declarations.
//
// Section ids, from GraphicsMesh::Initialize and its handlers:
//   0   source asset   u32 len, char path[len]   (the .mif it was compiled from)
//   2   LOD/remap table, not decoded
//   3   attach point script, a plain-text DSL block
//   4   vertex data    u32 elemCount, u32 stride, u32 vertexCount,
//                      u32 semantic[elemCount], then vertexCount * stride bytes
//   5   index data     u32 triangleCount, u32 faceSetCount,
//                      u16 index[3 * triangleCount], then face set records
//   6   named nodes    u32 count, then { char name[32], u32 data[14] }
//   7   materials      u32 count, then { shaderPath, u32 paramCount, params }
//   8   bones          u32 count, then { char name[32], float matrix[16] }
//   10  bounding box   float3 min, float3 max
//   13  header flags   u32 x2, always { 1, 0 }
//
// Face set record (44 bytes + bone list):
//   u32 materialIndex, u32 startTriangle, u32 triangleCount,
//   float x6 (per-set bounds), u32 boneCount, u32 bone[boneCount]

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gdarc {

// Vertex element semantics as stored in the section 4 header.
enum class VertexSemantic : std::uint32_t {
    Position = 0, Normal = 1, Tangent = 2, Binormal = 3, TexCoord = 4,
    BlendWeight = 5, BlendIndex = 6, Color = 14,
};

// Byte width of one element. These cannot be read off the file -- section 4
// stores a bare semantic id per element and no size -- so they were recovered
// by solving the declared strides. The four declarations the game ships
// over-determine the unknowns and the table below is the only one that makes
// all 8,286 meshes add up exactly:
//
//   0,4,1,2,3          stride 56    x5429
//   0,4,1,6,5,2,3      stride 76    x2491
//   0,4,1,14,2,3       stride 60    x314
//   0,4,1,14,6,5,2,3   stride 80    x52
//
// The widths are then confirmed by content: semantic 5 holds four floats that
// sum to 1 on 99.2% of 9.8M vertices, semantic 6 holds four bytes that never
// take a value between 0x1B and 0xFE (small bone index, 0xFF filler), and
// semantic 14 holds packed 0xFFrrggbb. tools/semscan.cpp reruns those checks.
[[nodiscard]] int semantic_size(VertexSemantic s) noexcept;

struct VertexElement {
    VertexSemantic semantic{};
    int offset{0};          // byte offset inside the vertex
    int size{0};            // byte width
};

struct MeshVertex {
    float px{}, py{}, pz{};
    float nx{}, ny{}, nz{};
    float u{}, v{};
    float tx{}, ty{}, tz{};
    std::uint32_t color{0xFFFFFFFF};        // from semantic 14 when present
    std::array<float, 4> weights{{1, 0, 0, 0}};
    std::array<std::uint8_t, 4> bones{{0, 0, 0, 0}};
};

struct FaceSet {
    std::uint32_t material{0};
    std::uint32_t startTriangle{0};
    std::uint32_t triangleCount{0};
};

struct MaterialParam {
    std::string name;
    std::string text;                  // set when the value is a string
    std::vector<float> numbers;        // otherwise the raw floats
};

struct Material {
    std::string shaderPath;            // e.g. "Shaders/standardstatic.ssh"
    std::vector<MaterialParam> params;

    // Convenience lookups for the usual texture slots.
    [[nodiscard]] const std::string* texture(std::string_view name) const;
    [[nodiscard]] const std::string* baseTexture() const { return texture("baseTexture"); }
    [[nodiscard]] const std::string* bumpTexture() const { return texture("bumpTexture"); }
};

struct Bone {
    std::string name;
    std::array<float, 16> matrix{};
};

struct Mesh {
    bool valid{false};
    // A handful of shipped meshes (*_break, *_blocker, some support beams)
    // declare zero vertices on purpose: they are placeholders or bone-only
    // collision proxies, not corrupt files.
    bool empty{false};
    std::string error;

    int version{0};
    std::string sourceAsset;           // section 0, the .mif this was built from
    std::string attachScript;          // section 3, plain text

    std::vector<MeshVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<FaceSet> faceSets;
    std::vector<Material> materials;
    std::vector<Bone> bones;
    std::vector<std::string> nodeNames;   // section 6

    std::array<float, 3> bboxMin{{0, 0, 0}};
    std::array<float, 3> bboxMax{{0, 0, 0}};

    int stride{0};
    int rawVertexCount{0};
    bool hasColor{false};
    bool hasSkin{false};
    std::vector<VertexElement> layout;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sections;  // id, size

    [[nodiscard]] std::string summary() const;
};

[[nodiscard]] Mesh parse_msh(std::span<const std::uint8_t> data);

[[nodiscard]] const char* semantic_name(VertexSemantic s) noexcept;

}  // namespace gdarc
