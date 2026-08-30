// Census of mesh materials, face sets and texture references.
//
//   mattest <game root> [--paths]
//
// What the viewer needs to get a submesh right is three things: a face set's
// material index has to land in the material list, the material has to name a
// texture, and that name has to resolve. This counts all three over every mesh
// the game ships, plus the parameter names materials actually use -- the
// viewer binds "baseTexture" and nothing else, and this is the check on whether
// that is the right slot to bind.

#include "arc.hpp"
#include "gameres.hpp"
#include "mesh.hpp"

#include <windows.h>

#include <algorithm>

#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

struct Stats {
    std::size_t meshes{}, parsed{}, empty{};
    std::size_t faceSets{}, faceSetsNoMaterial{}, faceSetsOutOfRange{};
    std::size_t materials{}, materialsNoBase{};
    std::size_t texRefs{}, texResolved{};
    std::size_t meshesWithSection2{}, section2Bytes{};
    std::size_t multiMaterial{}, overlappingSets{};
    std::map<std::string, std::size_t> paramNames;      // name -> times seen
    std::map<std::string, std::size_t> stringParams;    // name -> times holding a path
    std::map<std::string, std::size_t> shaders;
    std::map<std::size_t, std::size_t> setsPerMesh;
    std::vector<std::string> unresolved;
};

void walk_archive(const fs::path& p, const GameResources& game, Stats& s)
{
    Archive a;
    if (!a.open(p)) return;

    for (const auto& e : a.entries()) {
        if (classify(e.name) != Category::Mesh) continue;
        if (!e.name.ends_with(".msh")) continue;
        ++s.meshes;

        const auto bytes = a.extract(e);
        const Mesh m = parse_msh(bytes);
        if (!m.valid) continue;
        ++s.parsed;
        if (m.empty) ++s.empty;

        for (const auto& [id, size] : m.sections)
            if (id == 2) { ++s.meshesWithSection2; s.section2Bytes += size; }

        s.materials += m.materials.size();
        if (m.materials.size() > 1) ++s.multiMaterial;
        s.setsPerMesh[m.faceSets.size()]++;

        for (const Material& mat : m.materials) {
            if (!mat.shaderPath.empty()) s.shaders[mat.shaderPath]++;
            bool base = false;
            for (const MaterialParam& mp : mat.params) {
                s.paramNames[mp.name]++;
                if (!mp.text.empty()) {
                    s.stringParams[mp.name]++;
                    if (mp.name == "baseTexture") base = true;
                }
            }
            if (!base) ++s.materialsNoBase;

            if (const std::string* t = mat.baseTexture()) {
                ++s.texRefs;
                if (game.has(*t)) ++s.texResolved;
                else if (s.unresolved.size() < 20) s.unresolved.push_back(e.name + " -> " + *t);
            }
        }

        // Do the face sets tile the triangle list, or do they overlap? Overlap
        // is what several LODs stored in one mesh would look like.
        std::vector<std::uint8_t> covered(m.indices.size() / 3, 0);
        bool overlap = false;
        for (const FaceSet& f : m.faceSets) {
            ++s.faceSets;
            if (f.material >= m.materials.size()) ++s.faceSetsOutOfRange;
            else if (!m.materials[f.material].baseTexture()) ++s.faceSetsNoMaterial;
            for (std::uint32_t t = f.startTriangle;
                 t < f.startTriangle + f.triangleCount && t < covered.size(); ++t) {
                if (covered[t]) overlap = true;
                covered[t] = 1;
            }
        }
        if (overlap) ++s.overlappingSets;
    }
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { std::puts("usage: mattest <game root> [--paths]"); return 2; }
    const fs::path root{argv[1]};
    bool showPaths = false;
    for (int i = 2; i < argc; ++i)
        if (std::wstring(argv[i]) == L"--paths") showPaths = true;

    GameResources game;
    game.mount_from(root / "resources");
    std::printf("%s\n\n", game.describe().c_str());

    Stats s;
    const DWORD t0 = ::GetTickCount();
    for (const char* sub : {"resources", "gdx1/resources", "gdx2/resources",
                            "survivalmode1/resources", "survivalmode2/resources"}) {
        std::error_code ec;
        const fs::path dir = root / sub;
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& de : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            std::string ext = de.path().extension().string();
            for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".arc") walk_archive(de.path(), game, s);
        }
    }

    std::printf("meshes seen        : %zu  (parsed %zu, %zu declare no geometry)  %lu ms\n",
                s.meshes, s.parsed, s.empty,
                static_cast<unsigned long>(::GetTickCount() - t0));
    std::printf("materials          : %zu  (%zu with no baseTexture)\n", s.materials,
                s.materialsNoBase);
    std::printf("meshes >1 material : %zu\n", s.multiMaterial);
    std::printf("face sets          : %zu\n", s.faceSets);
    std::printf("  material index out of range : %zu\n", s.faceSetsOutOfRange);
    std::printf("  material has no baseTexture : %zu\n", s.faceSetsNoMaterial);
    std::printf("meshes whose face sets overlap : %zu\n", s.overlappingSets);
    std::printf("section 2 present  : %zu meshes, %zu bytes total\n", s.meshesWithSection2,
                s.section2Bytes);
    std::printf("baseTexture refs   : %zu, resolved %zu (%.2f%%)\n", s.texRefs, s.texResolved,
                s.texRefs ? 100.0 * double(s.texResolved) / double(s.texRefs) : 0.0);

    std::puts("\nface sets per mesh:");
    for (const auto& [n, count] : s.setsPerMesh)
        if (count > 20 || n > 8) std::printf("  %2zu sets : %zu meshes\n", n, count);

    std::puts("\nmaterial parameters that hold a string (candidate texture slots):");
    for (const auto& [name, n] : s.stringParams) std::printf("  %-24s %zu\n", name.c_str(), n);

    std::puts("\nshaders named by materials:");
    std::vector<std::pair<std::string, std::size_t>> sh(s.shaders.begin(), s.shaders.end());
    std::sort(sh.begin(), sh.end(), [](auto& a, auto& b) { return a.second > b.second; });
    for (std::size_t i = 0; i < sh.size() && i < 20; ++i)
        std::printf("  %-52s %zu\n", sh[i].first.c_str(), sh[i].second);
    std::printf("  (%zu distinct shaders)\n", sh.size());

    if (showPaths && !s.unresolved.empty()) {
        std::puts("\nunresolved baseTexture samples:");
        for (const std::string& u : s.unresolved) std::printf("  %s\n", u.c_str());
    }
    return 0;
}
