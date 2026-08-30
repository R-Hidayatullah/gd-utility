// Raw TLV census over every .msh in every archive under a root. Answers, with
// data rather than guesswork: which section ids exist per MSH version, and
// which vertex element sizes make the declared stride add up.
//
//   mshscan <game root>

#include "arc.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {
using u8 = std::uint8_t;
using u32 = std::uint32_t;

u32 rd32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }

std::string lower(std::string s) { for (char& c : s) c = char(std::tolower((unsigned char)c)); return s; }

struct Stats {
    std::map<int, std::size_t> sectionIds;
    std::map<std::string, std::size_t> semSets;   // "0,4,1,6,5,2,3 stride=76" -> count
    std::map<int, std::set<int>> semSizes;        // solved per-semantic byte size
    std::size_t files = 0, tlvBroken = 0;
};
}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { std::puts("usage: mshscan <game root>"); return 2; }
    std::vector<fs::path> archives;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(argv[1], ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && lower(it->path().extension().string()) == ".arc")
            archives.push_back(it->path());
    }

    std::map<int, Stats> byVer;
    for (const auto& p : archives) {
        Archive a;
        if (!a.open(p.wstring().c_str())) continue;
        for (const auto& e : a.entries()) {
            if (!lower(e.name).ends_with(".msh")) continue;
            const auto d = a.extract(e);
            if (d.size() < 8 || std::memcmp(d.data(), "MSH", 3) != 0) continue;
            Stats& st = byVer[d[3]];
            ++st.files;

            std::size_t off = 4;
            bool clean = true;
            while (off + 8 <= d.size()) {
                const u32 id = rd32(d.data() + off);
                const u32 size = rd32(d.data() + off + 4);
                off += 8;
                if (size > d.size() - off) { clean = false; break; }
                st.sectionIds[int(id)]++;
                if (id == 4 && size >= 12) {
                    const u8* b = d.data() + off;
                    const u32 n = rd32(b), stride = rd32(b + 4), verts = rd32(b + 8);
                    if (n <= 16 && 12 + n * 4u <= size) {
                        std::string key;
                        for (u32 i = 0; i < n; ++i) {
                            key += std::to_string(rd32(b + 12 + i * 4));
                            key += ',';
                        }
                        char tail[64];
                        std::snprintf(tail, sizeof tail, " stride=%u exact=%u", stride, unsigned(12 + n * 4 + std::size_t(verts) * stride == size));
                        st.semSets[key + tail]++;
                    }
                }
                off += size;
            }
            if (!clean) ++st.tlvBroken;
            if (off != d.size()) ++st.tlvBroken;
        }
    }

    for (const auto& [ver, st] : byVer) {
        std::printf("\n===== MSH v%d : %zu files (%zu with a non-exact TLV walk) =====\n",
                    ver, st.files, st.tlvBroken);
        std::puts("section ids:");
        for (const auto& [id, n] : st.sectionIds) std::printf("   %3d  x%zu\n", id, n);
        std::puts("vertex declarations (semantic list, stride, body-size-exact flag):");
        std::vector<std::pair<std::size_t, std::string>> v;
        for (const auto& [k, n] : st.semSets) v.emplace_back(n, k);
        std::sort(v.rbegin(), v.rend());
        for (const auto& [n, k] : v) std::printf("   x%-6zu %s\n", n, k.c_str());
    }
    return 0;
}
