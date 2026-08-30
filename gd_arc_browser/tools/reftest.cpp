// Census of the references a database's records name, and of how many of them
// resolve -- the check behind the browser's References tab.
//
//   reftest <game root> [maxRecords]
//
// Every string field value that ends in a known asset extension is a
// reference. A ".dbr" one has to name a record in the database; anything else
// has to be findable in one of the mounted archives. Both are checked here
// against the whole install, so "this reference is dead" means it, rather than
// meaning the browser looked in the wrong archive.

#include "arz.hpp"
#include "gameres.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_set>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

bool reference_like(std::string_view v)
{
    static constexpr std::string_view kExt[]{".dbr", ".tex", ".msh", ".anm", ".wav", ".ogg",
                                             ".pfx", ".lua", ".qst", ".cnv", ".tpl", ".ssh",
                                             ".fnt", ".map", ".lvl", ".mif", ".txt"};
    if (v.size() < 5) return false;
    std::string low(v);
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    return std::ranges::any_of(kExt, [&](std::string_view e) { return low.ends_with(e); });
}

std::string extension_of(std::string_view v)
{
    const auto dot = v.rfind('.');
    if (dot == std::string_view::npos) return {};
    std::string e(v.substr(dot));
    for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { std::puts("usage: reftest <game root> [maxRecords]"); return 2; }
    const fs::path root{argv[1]};
    const std::size_t maxRecords = argc >= 3 ? std::wcstoul(argv[2], nullptr, 10) : 0;

    Database db;
    const fs::path dbPath = root / "database" / "database.arz";
    if (!db.open(dbPath)) {
        std::printf("could not open %s: %s\n", dbPath.string().c_str(), db.last_error().c_str());
        return 1;
    }
    std::printf("database : %zu records, %zu strings\n", db.records().size(), db.strings().size());

    const DWORD t0 = ::GetTickCount();
    GameResources game;
    game.mount_from(dbPath);
    std::printf("mounted  : %s  (%lu ms)\n", game.describe().c_str(),
                static_cast<unsigned long>(::GetTickCount() - t0));

    std::unordered_set<std::string> recordNames;
    recordNames.reserve(db.records().size() * 2);
    for (const DbRecord& r : db.records()) recordNames.insert(canonical_path(r.name));

    std::size_t records = 0, withRefs = 0, refs = 0, okRecord = 0, okAsset = 0, dead = 0;
    std::map<std::string, std::pair<std::size_t, std::size_t>> byExt;   // ext -> {total, ok}
    std::vector<std::string> deadSamples;

    const DWORD t1 = ::GetTickCount();
    for (const DbRecord& r : db.records()) {
        if (maxRecords && records >= maxRecords) break;
        ++records;

        std::vector<DbField> fields;
        std::string err;
        if (!db.read_fields(r, fields, err)) continue;

        bool any = false;
        for (const DbField& f : fields) {
            if (f.type != DbType::String) continue;
            for (std::uint32_t v : f.values) {
                const std::string_view s = db.string(v);
                if (!reference_like(s)) continue;
                ++refs;
                any = true;

                const std::string ext = extension_of(s);
                auto& slot = byExt[ext];
                ++slot.first;

                const bool isRecord = ext == ".dbr";
                const bool ok = isRecord ? recordNames.contains(canonical_path(s))
                                         : game.has(s);
                if (ok) {
                    ++slot.second;
                    if (isRecord) ++okRecord; else ++okAsset;
                } else {
                    ++dead;
                    if (deadSamples.size() < 10)
                        deadSamples.push_back(std::string(f.name) + " = " + std::string(s));
                }
            }
        }
        if (any) ++withRefs;
    }

    std::printf("\nscanned  : %zu records in %lu ms\n", records,
                static_cast<unsigned long>(::GetTickCount() - t1));
    std::printf("records naming at least one asset : %zu (%.1f%%)\n", withRefs,
                records ? 100.0 * double(withRefs) / double(records) : 0.0);
    std::printf("references                        : %zu\n", refs);
    std::printf("  resolved to a record            : %zu\n", okRecord);
    std::printf("  resolved to an archived file    : %zu\n", okAsset);
    std::printf("  unresolved                      : %zu (%.2f%%)\n", dead,
                refs ? 100.0 * double(dead) / double(refs) : 0.0);

    std::puts("\nby extension:");
    for (const auto& [ext, n] : byExt)
        std::printf("  %-6s %8zu   %6.2f%% resolved\n", ext.c_str(), n.first,
                    n.first ? 100.0 * double(n.second) / double(n.first) : 0.0);

    if (!deadSamples.empty()) {
        std::puts("\nunresolved samples:");
        for (const std::string& s : deadSamples) std::printf("  %s\n", s.c_str());
    }
    return 0;
}
