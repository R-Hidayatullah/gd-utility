// Console harness over fnt.cpp: parses every .fnt in a game install.
//
// The check for an FNTX is that the style, glyph and kerning records leave
// exactly a block compressed surface of the declared dimensions behind -- the
// records and the atlas together have to account for the file.
//
//   fnttest "C:/GOG Games/Grim Dawn"
//   fnttest "C:/GOG Games/Grim Dawn" --dump ui_

#include "arc.hpp"
#include "fnt.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace gdarc;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: fnttest <game root> [--dump <path substring>]");
        return 2;
    }
    std::string dump;
    for (int i = 2; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--dump") {
            const std::wstring w = argv[i + 1];
            dump.assign(w.begin(), w.end());
        }

    std::size_t files = 0, parsed = 0, atlasFonts = 0, ttfFonts = 0, tiled = 0, decoded = 0;
    std::size_t styles = 0, glyphs = 0, kerns = 0;
    std::map<std::uint32_t, std::size_t> formats, payloads2;
    std::map<std::string, std::size_t> payloads;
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
            if (n.size() < 4 || n.compare(n.size() - 4, 4, ".fnt") != 0) continue;

            const std::vector<std::uint8_t> bytes = a.extract(e);
            ++files;
            const Font f = parse_fnt(bytes);
            if (!f.valid) { failures.push_back(n + "  " + f.error); continue; }
            ++parsed;

            if (f.kind == FontKind::Atlas) {
                ++atlasFonts;
                ++formats[f.textureFormat];
                styles += f.styles.size();
                glyphs += f.glyph_count();
                kerns += f.kerning_count();
                if (f.tiled) ++tiled;
                else failures.push_back(n + "  atlas size mismatch: " + f.atlasError);
                if (f.atlas.valid()) ++decoded;
                else if (!f.atlasError.empty() && f.tiled)
                    failures.push_back(n + "  atlas decode: " + f.atlasError);
            } else {
                ++ttfFonts;
                ++payloads[f.payloadKind];
            }

            if (!dump.empty() && n.find(dump) != std::string::npos)
                std::printf("===== %s =====\n%s\n%s\n", n.c_str(), f.summary().c_str(),
                            f.outline().c_str());
        }
    }
    (void)payloads2;

    std::printf("\nfiles                : %zu\n", files);
    std::printf("parsed               : %zu\n", parsed);
    std::printf("FNTX atlas fonts     : %zu\n", atlasFonts);
    std::printf("  records leave exactly the declared surface : %zu\n", tiled);
    std::printf("  atlases decoded    : %zu\n", decoded);
    std::printf("  styles / glyphs / kerning pairs : %zu / %zu / %zu\n", styles, glyphs,
                kerns);
    std::printf("  texture formats    : ");
    for (auto [k, v] : formats)
        std::printf("%u (%s) x%zu  ", k, std::string(fnt_format_name(k)).c_str(), v);
    std::putchar('\n');
    std::printf("FNTD wrapper fonts   : %zu\n", ttfFonts);
    for (auto& [k, v] : payloads) std::printf("  %-28s %zu\n", k.c_str(), v);

    if (!failures.empty()) {
        std::printf("\nfailures (%zu):\n", failures.size());
        for (std::size_t i = 0; i < failures.size() && i < 30; ++i)
            std::printf("  %s\n", failures[i].c_str());
        return 1;
    }
    std::puts("\nall files accounted for exactly.");
    return 0;
}
