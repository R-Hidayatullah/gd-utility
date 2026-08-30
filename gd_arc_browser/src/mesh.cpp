#include "mesh.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

// A cursor that refuses to read past the end, so a corrupt size field yields a
// failed parse instead of a crash.
class Reader {
public:
    explicit Reader(std::span<const u8> d) : d_(d) {}

    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] std::size_t left() const noexcept { return ok_ ? d_.size() - p_ : 0; }
    [[nodiscard]] std::size_t pos() const noexcept { return p_; }

    u32 u32v()
    {
        if (!have(4)) return 0;
        const u8* q = d_.data() + p_;
        p_ += 4;
        return u32(q[0]) | (u32(q[1]) << 8) | (u32(q[2]) << 16) | (u32(q[3]) << 24);
    }

    float f32()
    {
        const u32 v = u32v();
        float f;
        std::memcpy(&f, &v, 4);
        return f;
    }

    std::string str()
    {
        const u32 n = u32v();
        if (n > (1u << 20) || !have(n)) { ok_ = false; return {}; }
        std::string s(reinterpret_cast<const char*>(d_.data() + p_), n);
        p_ += n;
        return s;
    }

    // Fixed-width, NUL-padded name field, as used by the bone and node sections.
    std::string fixed_str(std::size_t n)
    {
        const auto b = bytes(n);
        if (!ok_) return {};
        const auto* c = reinterpret_cast<const char*>(b.data());
        std::size_t len = 0;
        while (len < n && c[len] != 0) ++len;
        return std::string(c, len);
    }

    std::span<const u8> bytes(std::size_t n)
    {
        if (!have(n)) return {};
        auto s = d_.subspan(p_, n);
        p_ += n;
        return s;
    }

    void skip(std::size_t n) { if (have(n)) p_ += n; }

private:
    bool have(std::size_t n)
    {
        if (!ok_ || n > d_.size() - p_) { ok_ = false; return false; }
        return true;
    }

    std::span<const u8> d_;
    std::size_t p_{0};
    bool ok_{true};
};

float rd_f32(const u8* p) noexcept
{
    u32 v;
    std::memcpy(&v, p, 4);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

u32 rd_u32(const u8* p) noexcept
{
    u32 v;
    std::memcpy(&v, p, 4);
    return v;
}

void parse_vertices(std::span<const u8> body, Mesh& m)
{
    Reader r(body);
    const u32 elemCount = r.u32v();
    const u32 stride = r.u32v();
    const u32 count = r.u32v();
    if (!r.ok() || elemCount == 0 || elemCount > 16 || stride < 12 || stride > 512) {
        m.error = "section 4: implausible vertex header";
        return;
    }

    std::vector<VertexSemantic> sems;
    sems.reserve(elemCount);
    for (u32 i = 0; i < elemCount; ++i) sems.push_back(VertexSemantic(r.u32v()));
    if (!r.ok()) { m.error = "section 4: truncated semantic list"; return; }

    int off = 0;
    for (VertexSemantic s : sems) {
        const int w = semantic_size(s);
        m.layout.push_back({s, off, w});
        off += w;
        if (s == VertexSemantic::Color) m.hasColor = true;
        if (s == VertexSemantic::BlendWeight || s == VertexSemantic::BlendIndex) m.hasSkin = true;
    }

    // The element widths are recovered rather than declared, so a stride that
    // does not add up means the layout would be misread. Say so, instead of
    // silently sampling the wrong bytes.
    if (off != int(stride)) {
        m.error = std::format("section 4: vertex elements total {} bytes but the stride is {}",
                              off, stride);
        return;
    }

    const auto data = r.bytes(std::size_t(count) * stride);
    if (!r.ok()) { m.error = "section 4: truncated vertex data"; return; }

    m.stride = int(stride);
    m.rawVertexCount = int(count);
    m.vertices.resize(count);

    auto grab = [](const u8* base, int byteOff, int n, float* dst) {
        for (int i = 0; i < n; ++i) dst[i] = rd_f32(base + byteOff + i * 4);
    };

    for (u32 i = 0; i < count; ++i) {
        const u8* base = data.data() + std::size_t(i) * stride;
        MeshVertex& out = m.vertices[i];
        for (const VertexElement& e : m.layout) {
            switch (e.semantic) {
                case VertexSemantic::Position: grab(base, e.offset, 3, &out.px); break;
                case VertexSemantic::Normal:   grab(base, e.offset, 3, &out.nx); break;
                case VertexSemantic::TexCoord: grab(base, e.offset, 2, &out.u);  break;
                case VertexSemantic::Tangent:  grab(base, e.offset, 3, &out.tx); break;
                case VertexSemantic::Color:    out.color = rd_u32(base + e.offset); break;
                case VertexSemantic::BlendWeight:
                    grab(base, e.offset, 4, out.weights.data());
                    break;
                case VertexSemantic::BlendIndex:
                    std::memcpy(out.bones.data(), base + e.offset, 4);
                    break;
                default: break;
            }
        }
    }
}

void parse_indices(std::span<const u8> body, Mesh& m)
{
    Reader r(body);
    const u32 triCount = r.u32v();
    const u32 setCount = r.u32v();
    if (!r.ok() || triCount > (1u << 24) || setCount > 4096) {
        m.error = "section 5: implausible index header";
        return;
    }

    const auto idx = r.bytes(std::size_t(triCount) * 3 * 2);
    if (!r.ok()) { m.error = "section 5: truncated index data"; return; }

    m.indices.resize(std::size_t(triCount) * 3);
    for (std::size_t i = 0; i < m.indices.size(); ++i)
        m.indices[i] = std::uint16_t(idx[i * 2] | (idx[i * 2 + 1] << 8));

    for (u32 i = 0; i < setCount && r.ok(); ++i) {
        FaceSet fs{};
        fs.material = r.u32v();
        fs.startTriangle = r.u32v();
        fs.triangleCount = r.u32v();
        for (int k = 0; k < 7; ++k) r.u32v();      // per-set bounds, unused here
        const u32 bones = r.u32v();
        if (bones > 4096) { m.error = "section 5: implausible bone count"; return; }
        for (u32 b = 0; b < bones; ++b) r.u32v();
        if (fs.triangleCount && fs.startTriangle + fs.triangleCount <= triCount)
            m.faceSets.push_back(fs);
    }

    // A mesh with no usable face sets still draws as a single batch.
    if (m.faceSets.empty() && triCount)
        m.faceSets.push_back(FaceSet{0, 0, triCount});
}

void parse_materials(std::span<const u8> body, Mesh& m)
{
    Reader r(body);
    const u32 count = r.u32v();
    if (!r.ok() || count > 256) return;

    for (u32 i = 0; i < count && r.ok(); ++i) {
        Material mat;
        mat.shaderPath = r.str();
        const u32 params = r.u32v();
        if (!r.ok() || params > 256) break;

        for (u32 p = 0; p < params && r.ok(); ++p) {
            MaterialParam mp;
            mp.name = r.str();

            // Each value carries an explicit type tag. Verified against every
            // shipped mesh of both versions, with no unknown codes.
            const u32 type = r.u32v();
            switch (type) {
                case 7:  mp.text = r.str(); break;                                   // string
                case 8:  for (int k = 0; k < 2; ++k) mp.numbers.push_back(r.f32());  // float2
                         break;
                case 9:  for (int k = 0; k < 3; ++k) mp.numbers.push_back(r.f32());  // float3
                         break;
                case 10: mp.numbers.push_back(r.f32()); break;                       // float
                default:
                    // An unknown tag means the stream position is no longer
                    // trustworthy, so stop rather than emit garbage.
                    m.error = std::format("section 7: unknown parameter type {}", type);
                    return;
            }
            mat.params.push_back(std::move(mp));
        }
        m.materials.push_back(std::move(mat));
    }
}

// Section 8: u32 count, then a 32 byte NUL-padded name and a 4x4 float matrix
// per bone. 4 + 96 * count accounts for the section exactly.
void parse_bones(std::span<const u8> body, Mesh& m)
{
    Reader r(body);
    const u32 count = r.u32v();
    if (!r.ok() || count > 4096 || r.left() < std::size_t(count) * 96) return;

    for (u32 i = 0; i < count && r.ok(); ++i) {
        Bone b;
        b.name = r.fixed_str(32);
        for (float& f : b.matrix) f = r.f32();
        if (r.ok()) m.bones.push_back(std::move(b));
    }
}

// Section 6: u32 count, then a 32 byte name and 56 bytes of per-node data.
// Only the names are decoded; the payload is a transform whose layout is not
// pinned down, and nothing in the viewer needs it yet.
void parse_nodes(std::span<const u8> body, Mesh& m)
{
    Reader r(body);
    const u32 count = r.u32v();
    if (!r.ok() || count > 4096 || r.left() < std::size_t(count) * 88) return;

    for (u32 i = 0; i < count && r.ok(); ++i) {
        std::string name = r.fixed_str(32);
        r.skip(56);
        if (r.ok()) m.nodeNames.push_back(std::move(name));
    }
}

}  // namespace

int semantic_size(VertexSemantic s) noexcept
{
    switch (s) {
        case VertexSemantic::TexCoord:    return 8;    // float2
        case VertexSemantic::BlendWeight: return 16;   // float4
        case VertexSemantic::BlendIndex:  return 4;    // ubyte4
        case VertexSemantic::Color:       return 4;    // packed BGRA
        default:                          return 12;   // float3
    }
}

const char* semantic_name(VertexSemantic s) noexcept
{
    switch (s) {
        case VertexSemantic::Position:    return "POSITION";
        case VertexSemantic::Normal:      return "NORMAL";
        case VertexSemantic::Tangent:     return "TANGENT";
        case VertexSemantic::Binormal:    return "BINORMAL";
        case VertexSemantic::TexCoord:    return "TEXCOORD";
        case VertexSemantic::BlendWeight: return "BLENDWEIGHT";
        case VertexSemantic::BlendIndex:  return "BLENDINDICES";
        case VertexSemantic::Color:       return "COLOR";
        default:                          return "UNKNOWN";
    }
}

const std::string* Material::texture(std::string_view name) const
{
    for (const auto& p : params)
        if (p.name == name && !p.text.empty()) return &p.text;
    return nullptr;
}

std::string Mesh::summary() const
{
    std::string s = std::format(
        "MSH version : {}\nvertices    : {}\ntriangles   : {}\nface sets   : {}\n"
        "materials   : {}\nbones       : {}\nstride      : {} bytes\n"
        "bbox min    : {:.3f} {:.3f} {:.3f}\nbbox max    : {:.3f} {:.3f} {:.3f}\n",
        version, vertices.size(), indices.size() / 3, faceSets.size(), materials.size(),
        bones.size(), stride,
        bboxMin[0], bboxMin[1], bboxMin[2], bboxMax[0], bboxMax[1], bboxMax[2]);

    if (!sourceAsset.empty()) s += std::format("source      : {}\n", sourceAsset);

    s += "\nvertex layout:\n";
    for (const VertexElement& e : layout)
        s += std::format("   +{:<3} {:<13} {} bytes\n", e.offset,
                         semantic_name(e.semantic), e.size);

    if (!materials.empty()) {
        s += "\nmaterials:\n";
        for (std::size_t i = 0; i < materials.size(); ++i) {
            s += std::format("   [{}] {}\n", i, materials[i].shaderPath);
            for (const auto& p : materials[i].params) {
                if (!p.text.empty()) s += std::format("        {} = {}\n", p.name, p.text);
            }
        }
    }

    if (!bones.empty()) {
        s += "\nbones:\n";
        for (std::size_t i = 0; i < bones.size(); ++i)
            s += std::format("   [{}] {}\n", i, bones[i].name);
    }

    if (!nodeNames.empty()) {
        s += "\nnodes:\n";
        for (const auto& n : nodeNames) s += std::format("   {}\n", n);
    }

    s += "\nsections present:\n";
    for (auto [id, size] : sections) s += std::format("   id={:<3} {} bytes\n", id, size);

    if (!attachScript.empty()) s += std::format("\nattach points:\n{}\n", attachScript);
    return s;
}

Mesh parse_msh(std::span<const u8> data)
{
    Mesh m;
    if (data.size() < 8 || std::memcmp(data.data(), "MSH", 3) != 0) {
        m.error = "not a MSH file";
        return m;
    }
    // v2 and v3 are the same container with the same sections; only the stamp
    // differs. Anything else has not been seen, and is not guessed at.
    if (data[3] != 2 && data[3] != 3) {
        m.error = std::format("unsupported MSH version {}", int(data[3]));
        return m;
    }
    m.version = data[3];

    std::size_t off = 4;
    while (off + 8 <= data.size()) {
        u32 id, size;
        std::memcpy(&id, data.data() + off, 4);
        std::memcpy(&size, data.data() + off + 4, 4);
        off += 8;
        if (size > data.size() - off) break;
        const auto body = data.subspan(off, size);
        m.sections.emplace_back(id, size);

        switch (id) {
            case 0: {
                Reader r(body);
                m.sourceAsset = r.str();
                break;
            }
            case 3:
                m.attachScript.assign(reinterpret_cast<const char*>(body.data()), body.size());
                break;
            case 4:  parse_vertices(body, m); break;
            case 5:  parse_indices(body, m); break;
            case 6:  parse_nodes(body, m); break;
            case 7:  parse_materials(body, m); break;
            case 8:  parse_bones(body, m); break;
            case 10:
                if (size >= 24) {
                    Reader r(body);
                    for (int i = 0; i < 3; ++i) m.bboxMin[std::size_t(i)] = r.f32();
                    for (int i = 0; i < 3; ++i) m.bboxMax[std::size_t(i)] = r.f32();
                }
                break;
            default: break;
        }
        off += size;
    }

    if (m.vertices.empty() || m.indices.empty()) {
        // Distinguish a deliberately empty mesh from a broken one: a well formed
        // header that simply declares zero vertices is not an error.
        if (m.error.empty()) {
            m.empty = true;
            m.error = "mesh declares no geometry (placeholder or collision proxy)";
        }
        return m;
    }

    // Guard against an index pointing outside the vertex array.
    const std::uint16_t maxIndex = *std::max_element(m.indices.begin(), m.indices.end());
    if (maxIndex >= m.vertices.size()) {
        m.error = std::format("index {} exceeds vertex count {}", maxIndex, m.vertices.size());
        return m;
    }

    m.valid = true;
    return m;
}

}  // namespace gdarc
