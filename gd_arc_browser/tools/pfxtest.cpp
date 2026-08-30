// Console harness over pfx.cpp: parses every .pfx in a game install.
//
// Two checks, both independent of the walk producing them: the emitters have
// to account for the file exactly (there is no emitter count -- BufferLoad
// reads until the buffer is used up), and every emitter's declared payloadSize
// has to match, which the loader itself never reads.
//
//   pfxtest "C:/GOG Games/Grim Dawn"
//   pfxtest "C:/GOG Games/Grim Dawn" --dump grounddust

#include "arc.hpp"
#include "pfx.hpp"

#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace gdarc;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: pfxtest <game root> [--dump <path substring>]");
        return 2;
    }
    std::string dump;
    for (int i = 2; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--dump") {
            const std::wstring w = argv[i + 1];
            dump.assign(w.begin(), w.end());
        }

    std::size_t files = 0, parsed = 0, tiled = 0, sizesOk = 0, sniffed = 0;
    std::size_t emitters = 0, curves = 0, points = 0;
    std::map<std::size_t, std::size_t> strCounts, boolCounts, intCounts, floatCounts,
        curveCounts;
    std::vector<std::string> failures;

    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(
             fs::path{argv[1]}, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = it->path().extension().wstring();
        for (wchar_t& ch : ext) ch = wchar_t(::towlower(ch));
        if (ext != L".arc") continue;

        Archive a;
        if (!a.open(it->path())) continue;
        for (const FileEntry& e : a.entries()) {
            std::string n = e.name;
            for (char& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (n.size() < 4 || n.compare(n.size() - 4, 4, ".pfx") != 0) continue;

            const std::vector<std::uint8_t> bytes = a.extract(e);
            ++files;
            if (is_pfx(bytes)) ++sniffed;
            else failures.push_back(n + "  is_pfx() did not recognise it");

            const ParticleEffect fx = parse_pfx(bytes);
            if (!fx.valid) { failures.push_back(n + "  " + fx.error); continue; }
            ++parsed;
            if (fx.tiled) ++tiled; else failures.push_back(n + "  does not tile");
            if (fx.sizesMatch) ++sizesOk;
            else failures.push_back(n + "  a declared payloadSize did not match");

            emitters += fx.emitters.size();
            for (const PfxEmitter& em : fx.emitters) {
                ++strCounts[em.strings.size()];
                ++boolCounts[em.bools.size()];
                ++intCounts[em.ints.size()];
                ++floatCounts[em.floats.size()];
                ++curveCounts[em.curves.size()];
                curves += em.curves.size();
                for (const PfxCurve& cv : em.curves) points += cv.points.size();
            }

            if (!dump.empty() && n.find(dump) != std::string::npos)
                std::printf("===== %s =====\n%s\n%s\n", n.c_str(), fx.summary().c_str(),
                            fx.outline().c_str());
        }
    }

    auto hist = [](const char* label, const std::map<std::size_t, std::size_t>& m) {
        std::printf("  %-10s", label);
        for (auto [k, v] : m) std::printf(" %zu x%zu ", k, v);
        std::putchar('\n');
    };

    std::printf("\nfiles                    : %zu\n", files);
    std::printf("recognised by is_pfx()   : %zu\n", sniffed);
    std::printf("parsed                   : %zu\n", parsed);
    std::printf("emitters account for file: %zu\n", tiled);
    std::printf("declared sizes matched   : %zu\n", sizesOk);
    std::printf("emitters / curves / points : %zu / %zu / %zu\n", emitters, curves, points);
    std::printf("per-emitter property counts:\n");
    hist("strings", strCounts);
    hist("booleans", boolCounts);
    hist("integers", intCounts);
    hist("floats", floatCounts);
    hist("curves", curveCounts);

    if (!failures.empty()) {
        std::printf("\nfailures (%zu):\n", failures.size());
        for (std::size_t i = 0; i < failures.size() && i < 30; ++i)
            std::printf("  %s\n", failures[i].c_str());
        return 1;
    }
    std::puts("\nall files accounted for exactly.");
    return 0;
}
