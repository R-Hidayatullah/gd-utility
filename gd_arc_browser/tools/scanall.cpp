// Census harness: walks every archive under a root and tallies, per asset kind,
// the format version byte and every parse failure. This is how the unsupported
// formats get found rather than guessed at.
//
//   scanall <game root>

#include "arc.hpp"
#include "mesh.hpp"
#include "shaderpack.hpp"
#include "texture.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string ext_of(const std::string& name)
{
    const auto p = name.find_last_of('.');
    return p == std::string::npos ? std::string() : lower(name.substr(p));
}

struct Census {
    std::map<std::string, std::size_t> extCount;
    std::map<std::string, std::size_t> magicVer;      // "MSH v2" -> count
    std::map<std::string, std::size_t> errors;        // message -> count
    std::map<std::string, std::string> firstFile;     // message -> example
    std::size_t msh = 0, mshBad = 0, mshEmpty = 0;
    std::size_t tex = 0, texBad = 0;
    std::size_t ssh = 0, sshBad = 0;
    std::size_t entries = 0, unpackFail = 0;
    std::size_t triangles = 0;
};

void note(Census& c, const std::string& msg, const std::string& file)
{
    if (++c.errors[msg] == 1) c.firstFile[msg] = file;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { std::puts("usage: scanall <game root>"); return 2; }

    std::vector<fs::path> archives;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(argv[1], ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && lower(it->path().extension().string()) == ".arc")
            archives.push_back(it->path());
    }
    std::sort(archives.begin(), archives.end());
    std::printf("archives: %zu\n\n", archives.size());

    Census c;
    for (const auto& p : archives) {
        Archive a;
        if (!a.open(p.wstring().c_str())) {
            std::printf("OPEN FAIL %s: %s\n", p.string().c_str(), a.last_error().c_str());
            continue;
        }
        for (const auto& e : a.entries()) {
            ++c.entries;
            const std::string ext = ext_of(e.name);
            c.extCount[ext]++;
            const auto data = a.extract(e);
            if (data.size() != e.decompressedSize) {
                ++c.unpackFail;
                note(c, "unpack size mismatch", e.name);
                continue;
            }
            if (data.empty()) continue;

            // Record the leading magic + version byte for the container formats,
            // so an unsupported version shows up as a number rather than a guess.
            if (data.size() >= 4) {
                const char* m = reinterpret_cast<const char*>(data.data());
                for (const char* tag : {"MSH", "TEX", "SSH", "ANM", "PSB", "MDL"}) {
                    if (std::memcmp(m, tag, 3) == 0 && data[3] < 32) {
                        char key[32];
                        std::snprintf(key, sizeof key, "%s v%d", tag, int(data[3]));
                        c.magicVer[key]++;
                        break;
                    }
                }
            }

            if (ext == ".msh") {
                ++c.msh;
                const Mesh m = parse_msh(data);
                if (!m.valid) {
                    if (m.empty) ++c.mshEmpty;
                    else { ++c.mshBad; note(c, "msh: " + m.error, e.name); }
                } else {
                    c.triangles += m.indices.size() / 3;
                }
            } else if (ext == ".tex") {
                ++c.tex;
                std::string err;
                if (!decode_texture(data, err).valid()) {
                    ++c.texBad;
                    note(c, "tex: " + err, e.name);
                }
            } else if (ext == ".ssh") {
                ++c.ssh;
                const ShaderPack s = parse_ssh(data);
                if (!s.valid || s.d3d11.empty()) { ++c.sshBad; note(c, "ssh: no DirectX11 profile", e.name); }
            }
        }
        std::printf("  %-60s %6zu entries\n", p.filename().string().c_str(), a.entries().size());
        std::fflush(stdout);
    }

    std::printf("\nentries        : %zu  (unpack failures %zu)\n", c.entries, c.unpackFail);
    std::printf("meshes         : %zu  failed %zu  empty %zu\n", c.msh, c.mshBad, c.mshEmpty);
    std::printf("textures       : %zu  failed %zu\n", c.tex, c.texBad);
    std::printf("shaders        : %zu  failed %zu\n", c.ssh, c.sshBad);

    std::puts("\nextensions:");
    for (const auto& [k, v] : c.extCount)
        std::printf("  %-10s %7zu\n", k.empty() ? "(none)" : k.c_str(), v);

    std::puts("\ncontainer magic/version:");
    for (const auto& [k, v] : c.magicVer) std::printf("  %-10s %7zu\n", k.c_str(), v);

    std::puts("\nfailures:");
    for (const auto& [k, v] : c.errors)
        std::printf("  %7zu  %s\n           e.g. %s\n", v, k.c_str(), c.firstFile[k].c_str());
    return 0;
}
