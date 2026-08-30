// Tests the vertex-element size table against every mesh the game ships.
//
// The sizes cannot be read off the file: section 4 stores a semantic id per
// element and nothing else, so the byte width of each semantic has to be
// recovered. Four distinct declarations appear across the 8,286 shipped meshes
// and they over-determine the three unknowns, so a table that makes every
// declared stride add up exactly is the right one.
//
// The value checks then confirm what the widths mean: semantic 5 holds blend
// weights (four floats summing to 1), 6 holds blend indices (four bytes into
// the face set's bone palette) and 14 holds a packed BGRA colour.
//
//   semscan <game root>

#include "arc.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

u32 rd32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
float rdf(const u8* p) { const u32 v = rd32(p); float f; std::memcpy(&f, &v, 4); return f; }
std::string lower(std::string s) { for (char& c : s) c = char(std::tolower((unsigned char)c)); return s; }

int size_of(u32 sem)
{
    switch (sem) {
        case 4:  return 8;    // TEXCOORD      float2
        case 5:  return 16;   // BLENDWEIGHT   float4
        case 6:  return 4;    // BLENDINDICES  ubyte4
        case 14: return 4;    // COLOR         packed BGRA
        default: return 12;   // POSITION / NORMAL / TANGENT / BINORMAL, float3
    }
}

struct Mesh4 {
    u32 stride = 0, verts = 0;
    const u8* data = nullptr;
    std::vector<std::pair<u32, int>> layout;   // semantic, byte offset
    u32 paletteMax = 0;
};

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { std::puts("usage: semscan <game root>"); return 2; }

    std::vector<fs::path> archives;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(argv[1], ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && lower(it->path().extension().string()) == ".arc")
            archives.push_back(it->path());
    }

    std::size_t strideOk = 0, strideBad = 0;
    std::size_t w5 = 0, w5SumOne = 0, w5OutOfRange = 0;
    std::size_t i6 = 0, i6InPalette = 0;
    std::map<int, std::size_t> i6Bytes;
    std::map<u32, std::size_t> s14Values;

    for (const auto& p : archives) {
        Archive a;
        if (!a.open(p.wstring().c_str())) continue;
        for (const auto& e : a.entries()) {
            if (!lower(e.name).ends_with(".msh")) continue;
            const auto d = a.extract(e);
            if (d.size() < 8 || std::memcmp(d.data(), "MSH", 3) != 0) continue;

            Mesh4 m;
            std::size_t off = 4;
            while (off + 8 <= d.size()) {
                const u32 id = rd32(d.data() + off), size = rd32(d.data() + off + 4);
                off += 8;
                if (size > d.size() - off) break;
                const u8* b = d.data() + off;

                if (id == 4 && size >= 12) {
                    const u32 n = rd32(b);
                    m.stride = rd32(b + 4);
                    m.verts = rd32(b + 8);
                    if (n <= 16 && 12 + n * 4u <= size) {
                        int cur = 0;
                        for (u32 i = 0; i < n; ++i) {
                            const u32 sem = rd32(b + 12 + i * 4);
                            m.layout.emplace_back(sem, cur);
                            cur += size_of(sem);
                        }
                        if (u32(cur) == m.stride) ++strideOk; else ++strideBad;
                        m.data = b + 12 + n * 4;
                    }
                } else if (id == 5 && size >= 8) {
                    // Largest per-face-set bone palette: a blend index addresses
                    // that list, not the mesh-wide bone array.
                    const u32 tri = rd32(b), sets = rd32(b + 4);
                    std::size_t q = 8 + std::size_t(tri) * 6;
                    for (u32 s = 0; s < sets && q + 44 <= size; ++s) {
                        const u32 bones = rd32(b + q + 40);
                        if (bones > 4096) break;
                        m.paletteMax = std::max(m.paletteMax, bones);
                        q += 44 + std::size_t(bones) * 4;
                    }
                }
                off += size;
            }
            if (!m.data || !m.stride) continue;

            for (auto [sem, o] : m.layout) {
                if (sem != 5 && sem != 6 && sem != 14) continue;
                for (u32 v = 0; v < m.verts; ++v) {
                    const u8* q = m.data + std::size_t(v) * m.stride + o;
                    if (sem == 5) {
                        ++w5;
                        float sum = 0;
                        bool inRange = true;
                        for (int k = 0; k < 4; ++k) {
                            const float f = rdf(q + k * 4);
                            sum += f;
                            if (!(f >= -0.001f && f <= 1.001f)) inRange = false;
                        }
                        if (std::fabs(sum - 1.0f) < 0.01f) ++w5SumOne;
                        if (!inRange) ++w5OutOfRange;
                    } else if (sem == 6) {
                        ++i6;
                        bool inPal = m.paletteMax != 0;
                        for (int k = 0; k < 4; ++k) {
                            i6Bytes[q[k]]++;
                            if (q[k] >= m.paletteMax) inPal = false;
                        }
                        if (inPal) ++i6InPalette;
                    } else if (s14Values.size() < 48) {
                        s14Values[rd32(q)]++;
                    }
                }
            }
        }
    }

    const auto pct = [](std::size_t a, std::size_t b) { return b ? 100.0 * double(a) / double(b) : 0.0; };

    std::printf("stride solved exactly : %zu   mismatched: %zu\n", strideOk, strideBad);
    std::printf("semantic 5  vertices  : %zu   four floats summing to 1: %zu (%.2f%%)   outside [0,1]: %zu\n",
                w5, w5SumOne, pct(w5SumOne, w5), w5OutOfRange);
    std::printf("semantic 6  vertices  : %zu   all four bytes inside the bone palette: %zu (%.2f%%)\n",
                i6, i6InPalette, pct(i6InPalette, i6));
    std::puts("semantic 6  highest byte values seen:");
    { std::size_t shown = 0;
      for (auto it = i6Bytes.rbegin(); it != i6Bytes.rend() && shown < 6; ++it, ++shown)
          std::printf("   0x%02X x%zu\n", it->first, it->second); }
    std::puts("semantic 14 distinct 32-bit values:");
    for (const auto& [v, n] : s14Values) std::printf("   0x%08X  x%zu\n", v, n);
    return 0;
}
