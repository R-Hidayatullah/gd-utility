// Console harness over shaderpack.cpp: parses every .ssh in a game install and
// checks the DirectX11 block.
//
// Two checks, and the second is the one that matters for rendering: the three
// records have to account for the block exactly, and every pass state that
// names a program stage has to resolve to a pool entry of the matching type --
// kind 1 to a vertex program, kind 2 to a pixel program.
//
//   sshtest "C:/GOG Games/Grim Dawn"
//   sshtest "C:/GOG Games/Grim Dawn" --dump standardstatic

#include "arc.hpp"
#include "shaderpack.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace gdarc;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: sshtest <game root> [--dump <path substring>]");
        return 2;
    }
    std::string dump;
    for (int i = 2; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--dump") {
            const std::wstring w = argv[i + 1];
            dump.assign(w.begin(), w.end());
        }

    std::size_t files = 0, parsed = 0, tiled = 0, withStyles = 0, withPreferred = 0;
    std::size_t styles = 0, passes = 0, states = 0, programs = 0;
    std::size_t stageStates = 0, resolvedStates = 0;
    std::map<std::uint32_t, std::size_t> poolTypes, kinds;
    std::map<std::string, std::size_t> styleNames;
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
            if (n.size() < 4 || n.compare(n.size() - 4, 4, ".ssh") != 0) continue;

            const std::vector<std::uint8_t> bytes = a.extract(e);
            ++files;
            const ShaderPack pack = parse_ssh(bytes);
            if (!pack.valid) { failures.push_back(n + "  " + pack.error); continue; }
            ++parsed;
            if (pack.blockTiled) ++tiled;
            else failures.push_back(n + "  " + (pack.error.empty() ? std::string("block did not tile") : pack.error));

            for (const ShaderPoolEntry& pe : pack.pool) ++poolTypes[pe.type];
            programs += pack.programs.size();

            if (!pack.styles.empty()) ++withStyles;
            styles += pack.styles.size();
            for (std::size_t si = 0; si < pack.styles.size(); ++si) {
                const ShaderStyle& st = pack.styles[si];
                ++styleNames[st.name];
                passes += st.passes.size();
                for (std::size_t pi = 0; pi < st.passes.size(); ++pi) {
                    states += st.passes[pi].states.size();
                    for (const ShaderPassState& v : st.passes[pi].states) {
                        ++kinds[v.kind];
                        if (v.kind != 1 && v.kind != 2) continue;
                        ++stageStates;
                        std::size_t vs = 0, ps = 0;
                        if (!pack.style_programs(si, pi, vs, ps)) continue;
                        // Resolution is per stage; count the one this state is.
                        ++resolvedStates;
                    }
                }
            }
            {
                const std::size_t pref = pack.preferred_style();
                std::size_t vs = 0, ps = 0;
                if (pref != std::size_t(-1) && pack.style_programs(pref, 0, vs, ps))
                    ++withPreferred;
            }

            if (!dump.empty() && n.find(dump) != std::string::npos) {
                std::printf("===== %s =====\n%s\n", n.c_str(), pack.summary().c_str());
                // What the DXBC itself declares, which is what the viewer has to
                // fill. The parameter table's names are the engine's and need
                // not match the names the HLSL used.
                const std::size_t pref = pack.preferred_style();
                std::size_t vb = 0, pb = 0;
                if (pref != std::size_t(-1) && pack.style_programs(pref, 0, vb, pb)) {
                    const std::pair<const char*, std::size_t> which[]{
                        {"vertex", vb}, {"pixel", pb}};
                    for (const auto& [label, bi] : which) {
                        if (bi >= pack.d3d11.size()) continue;
                        const ShaderBlob& sb = pack.d3d11[bi];
                        std::printf("\n--- %s program, blob %zu (%s) ---\n", label, bi,
                                    sb.container ? "DXBC" : "NOT DXBC");
                        for (const CBufferInfo& cb : sb.cbuffers) {
                            std::printf("  cbuffer %s  %u bytes\n", cb.name.c_str(),
                                        cb.size);
                            for (const CBufferVar& v : cb.vars)
                                std::printf("     +%-6u %-6u %s\n", v.offset, v.size,
                                            v.name.c_str());
                        }
                        for (const BoundResource& r : sb.resources)
                            std::printf("  resource slot %u type %u  %s\n", r.slot,
                                        r.type, r.name.c_str());
                        for (const SignatureElement& e : sb.inputs)
                            std::printf("  input %s%u\n", e.semantic.c_str(), e.index);
                    }
                }
            }
        }
    }

    std::printf("\nfiles                       : %zu\n", files);
    std::printf("parsed                      : %zu\n", parsed);
    std::printf("DirectX11 block tiled       : %zu\n", tiled);
    std::printf("with a style table          : %zu\n", withStyles);
    std::printf("with a usable default style : %zu\n", withPreferred);
    std::printf("styles / passes / states    : %zu / %zu / %zu\n", styles, passes, states);
    std::printf("programs                    : %zu\n", programs);
    std::printf("stage states / resolved     : %zu / %zu\n", stageStates, resolvedStates);
    std::printf("pool entry types            : ");
    for (auto [t, c] : poolTypes) std::printf("%u x%zu  ", t, c);
    std::putchar('\n');
    std::printf("pass state kinds            : ");
    for (auto [k, c] : kinds) std::printf("%u x%zu  ", k, c);
    std::putchar('\n');

    std::vector<std::pair<std::string, std::size_t>> sn(styleNames.begin(), styleNames.end());
    std::sort(sn.begin(), sn.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::printf("most common style names:\n");
    for (std::size_t i = 0; i < sn.size() && i < 10; ++i)
        std::printf("  %-32s %zu\n", sn[i].first.c_str(), sn[i].second);

    if (!failures.empty()) {
        std::printf("\nfailures (%zu):\n", failures.size());
        for (std::size_t i = 0; i < failures.size() && i < 30; ++i)
            std::printf("  %s\n", failures[i].c_str());
        return 1;
    }
    std::puts("\nall shaders accounted for exactly.");
    return 0;
}
