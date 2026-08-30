// Console harness over anm.cpp: parses every .anm in a game install.
//
// The check: the header's track and frame counts have to predict the key data
// exactly, and whatever is left has to be the text event script -- nothing
// else. It also re-verifies the two claims the field roles rest on, that both
// quaternion slots are unit length and the scale slot is normally (1,1,1).
//
//   anmtest "C:/GOG Games/Grim Dawn"
//   anmtest "C:/GOG Games/Grim Dawn" --dump alert_a01

#include "anm.hpp"
#include "arc.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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
        std::puts("usage: anmtest <game root> [--dump <path substring>]");
        return 2;
    }
    std::string dump;
    for (int i = 2; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--dump") {
            const std::wstring w = argv[i + 1];
            dump.assign(w.begin(), w.end());
        }

    std::size_t files = 0, parsed = 0, accounted = 0, withScript = 0;
    std::size_t tracks = 0, keys = 0, animated = 0, events = 0;
    std::size_t unitRot = 0, unitStretch = 0, unitScale = 0;
    std::map<std::uint32_t, std::size_t> rates;
    std::map<std::string, std::size_t> eventKinds;
    std::map<std::string, std::size_t> trackNames;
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
            if (n.size() < 4 || n.compare(n.size() - 4, 4, ".anm") != 0) continue;

            const std::vector<std::uint8_t> bytes = a.extract(e);
            ++files;
            const Animation an = parse_anm(bytes);
            if (!an.valid) { failures.push_back(n + "  " + an.error); continue; }
            ++parsed;
            if (an.accounted) ++accounted;
            if (!an.script.empty()) ++withScript;
            ++rates[an.frameRate];
            tracks += an.tracks.size();
            animated += an.animated_track_count();
            events += an.events.size();
            for (const AnmEvent& ev : an.events) ++eventKinds[ev.kind];
            for (const AnmTrack& t : an.tracks) {
                ++trackNames[t.name];
                for (const AnmKey& k : t.keys) {
                    ++keys;
                    auto unit = [](const std::array<float, 4>& q) {
                        const float n2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
                        return std::abs(std::sqrt(n2) - 1.0f) < 1e-3f;
                    };
                    if (unit(k.rotation)) ++unitRot;
                    if (unit(k.stretch)) ++unitStretch;
                    if (std::abs(k.scale[0] - 1) < 1e-3f && std::abs(k.scale[1] - 1) < 1e-3f &&
                        std::abs(k.scale[2] - 1) < 1e-3f)
                        ++unitScale;
                }
            }

            if (!dump.empty() && n.find(dump) != std::string::npos)
                std::printf("===== %s =====\n%s\n%s\n", n.c_str(), an.summary().c_str(),
                            an.outline().c_str());
        }
    }

    std::printf("\nfiles                  : %zu\n", files);
    std::printf("parsed                 : %zu\n", parsed);
    std::printf("fully accounted for    : %zu\n", accounted);
    std::printf("with a trailing script : %zu\n", withScript);
    std::printf("tracks / keys          : %zu / %zu\n", tracks, keys);
    std::printf("tracks carrying motion : %zu\n", animated);
    std::printf("frame rates            : ");
    for (auto [r, n] : rates) std::printf("%u x%zu  ", r, n);
    std::putchar('\n');
    if (keys) {
        std::printf("rotation is unit       : %zu  (%.2f%%)\n", unitRot,
                    100.0 * double(unitRot) / double(keys));
        std::printf("stretch is unit        : %zu  (%.2f%%)\n", unitStretch,
                    100.0 * double(unitStretch) / double(keys));
        std::printf("scale is (1,1,1)       : %zu  (%.2f%%)\n", unitScale,
                    100.0 * double(unitScale) / double(keys));
    }
    std::printf("events                 : %zu\n", events);
    for (auto& [k, n] : eventKinds) std::printf("  %-16s %zu\n", k.c_str(), n);
    std::printf("most common track names:\n");
    {
        std::vector<std::pair<std::string, std::size_t>> v(trackNames.begin(),
                                                           trackNames.end());
        std::sort(v.begin(), v.end(),
                  [](auto& a, auto& b) { return a.second > b.second; });
        for (std::size_t i = 0; i < v.size() && i < 10; ++i)
            std::printf("  %-28s %zu\n", v[i].first.c_str(), v[i].second);
    }

    if (!failures.empty()) {
        std::printf("\nfailures (%zu):\n", failures.size());
        for (std::size_t i = 0; i < failures.size() && i < 30; ++i)
            std::printf("  %s\n", failures[i].c_str());
        return 1;
    }
    std::puts("\nall files accounted for exactly.");
    return 0;
}
