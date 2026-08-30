// Console harness over the .map parser.
//
//   maptest <file.map> [--names]
//   maptest <archive.arc> --all          parse every .map in an archive
//
// Prints the head, what the scan recognised, and a per-kind census of the
// placements, which is the check that the instance-group signature is finding
// real data rather than coincidence: real groups place recognisable records.

#include "arc.hpp"
#include "map.hpp"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

void report(const std::string& label, std::span<const std::uint8_t> data, bool listNames)
{
    const DWORD t0 = ::GetTickCount();
    const MapFile m = parse_map(data);
    const DWORD ms = ::GetTickCount() - t0;

    std::printf("\n===== %s  (%zu bytes, parsed in %lu ms)\n", label.c_str(), data.size(),
                static_cast<unsigned long>(ms));
    if (!m.valid) {
        std::printf("  FAILED: %s\n", m.error.c_str());
        return;
    }
    std::printf("%s", m.summary().c_str());

    std::map<std::string, std::size_t> census;
    for (const MapGroup& g : m.groups)
        for (const MapInstance& i : g.instances)
            if (i.nameIndex < g.names.size())
                census[std::string(placement_kind_name(
                    classify_placement(g.names[i.nameIndex])))]++;

    if (!census.empty()) {
        std::printf("\n---- placements by kind ----\n");
        for (const auto& [k, n] : census) std::printf("  %-12s %zu\n", k.c_str(), n);
    }

    if (listNames) {
        for (std::size_t gi = 0; gi < m.groups.size() && gi < 4; ++gi) {
            const MapGroup& g = m.groups[gi];
            std::printf("\n---- group %zu @0x%zX  %zu names, %zu instances ----\n", gi,
                        g.offset, g.names.size(), g.instances.size());
            for (std::size_t i = 0; i < g.names.size() && i < 10; ++i)
                std::printf("  [%2zu] %s\n", i, g.names[i].c_str());
            for (std::size_t i = 0; i < g.instances.size() && i < 5; ++i) {
                const MapInstance& m2 = g.instances[i];
                std::printf("   inst %zu  name=%u  pos=(%.2f, %.2f, %.2f) flags=%u\n", i,
                            m2.nameIndex, m2.pos[0], m2.pos[1], m2.pos[2], m2.flags);
            }
        }
    }
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: maptest <file.map | archive.arc --all> [--names]");
        return 2;
    }
    bool listNames = false, all = false;
    for (int i = 2; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--names") listNames = true;
        if (std::wstring(argv[i]) == L"--all") all = true;
    }

    const fs::path path{argv[1]};

    if (all) {
        Archive a;
        if (!a.open(path)) {
            std::printf("open failed: %s\n", a.last_error().c_str());
            return 1;
        }
        std::size_t n = 0;
        for (const auto& e : a.entries()) {
            if (e.name.size() < 4 || e.name.compare(e.name.size() - 4, 4, ".map") != 0) continue;
            const auto data = a.extract(e);
            report(e.name, data, listNames);
            ++n;
        }
        std::printf("\n%zu maps\n", n);
        return 0;
    }

    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) { std::puts("could not read that file"); return 1; }
    const std::streamoff size = f.tellg();
    f.seekg(0);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(size));
    f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));

    report(path.filename().string(), buf, listNames);
    return 0;
}
