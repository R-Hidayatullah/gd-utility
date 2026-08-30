// Parses a .msh and/or .ssh and prints what the viewer would see.
//
//   meshdump <file.msh|file.ssh> [more files...]

#include "mesh.hpp"
#include "shaderpack.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace gdarc;

namespace {

std::vector<std::uint8_t> slurp(const char* path)
{
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> d(std::size_t(n < 0 ? 0 : n));
    if (!d.empty() && std::fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    std::fclose(f);
    return d;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2) { std::puts("usage: meshdump <file.msh|file.ssh> ..."); return 2; }

    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        const auto d = slurp(argv[i]);
        std::printf("\n=== %s  (%zu bytes) ===\n", argv[i], d.size());
        if (d.size() < 4) { std::puts("  unreadable"); ++failures; continue; }

        if (std::memcmp(d.data(), "MSH", 3) == 0) {
            const Mesh m = parse_msh(d);
            if (!m.valid) {
                std::printf("  PARSE FAILED: %s\n", m.error.c_str());
                ++failures;
                continue;
            }
            std::fputs(m.summary().c_str(), stdout);
            std::printf("  first 3 verts:\n");
            for (std::size_t v = 0; v < 3 && v < m.vertices.size(); ++v) {
                const MeshVertex& x = m.vertices[v];
                std::printf("    p(%7.3f %7.3f %7.3f) n(%6.3f %6.3f %6.3f) uv(%6.3f %6.3f)\n",
                            x.px, x.py, x.pz, x.nx, x.ny, x.nz, x.u, x.v);
            }
        } else if (std::memcmp(d.data(), "SSH", 3) == 0) {
            const ShaderPack p = parse_ssh(d);
            if (!p.valid) {
                std::printf("  PARSE FAILED: %s\n", p.error.c_str());
                ++failures;
                continue;
            }
            std::fputs(p.summary().c_str(), stdout);
        } else {
            std::puts("  unrecognised container");
            ++failures;
        }
    }
    std::printf("\n%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
