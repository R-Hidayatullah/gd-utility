// Census harness over the .arz databases.
//
//   arztest <game root>              every .arz found, every record decoded
//   arztest --dump <file.arz> <n>    print record n as text
//   arztest --find <file.arz> <sub>  print the first record whose path matches
//
// The sweep is the regression test: it decompresses every record, splits it
// into fields, and checks that the fields tile the payload exactly. A field
// framing that is wrong does not usually crash -- it produces plausible
// nonsense -- so the tiling check is what catches it.

#include "arc.hpp"
#include "arz.hpp"
#include "tpl.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Opens templates.arc under `root` and caches parsed templates by path, so the
// sweep can check how much of each record the schema actually declares.
struct TemplateCache {
    Archive arc;
    bool ready = false;
    std::map<std::string, Template> cache;

    void init(const fs::path& root)
    {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(root, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (it->is_regular_file(ec) &&
                lower(it->path().filename().string()) == "templates.arc") {
                ready = arc.open(it->path());
                return;
            }
        }
    }

    const Template* get(const std::string& ref)
    {
        if (!ready) return nullptr;
        const std::string key = normalise_template_path(ref);
        auto it = cache.find(key);
        if (it != cache.end()) return &it->second;
        Template t = load_template(ref, [this](const std::string& want) -> std::vector<std::uint8_t> {
            for (const auto& e : arc.entries())
                if (lower(e.name) == want) return arc.extract(e);
            return {};
        });
        return &cache.emplace(key, std::move(t)).first->second;
    }
};

int sweep(const fs::path& root)
{
    std::vector<fs::path> files;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && lower(it->path().extension().string()) == ".arz")
            files.push_back(it->path());
    }

    std::size_t totalRecords = 0, totalFields = 0, failed = 0, totalStrings = 0;
    std::map<int, std::size_t> types;
    std::map<std::string, std::size_t> classes;
    std::map<int, std::size_t> arities;
    std::string firstError;
    std::size_t recordsWithTemplate = 0, recordsNoTemplate = 0, recordsBadTemplate = 0;
    std::size_t fieldsDeclared = 0, fieldsUndeclared = 0;

    TemplateCache tpls;
    tpls.init(root);

    for (const auto& p : files) {
        Database db;
        if (!db.open(p)) {
            std::printf("  %-28s OPEN FAILED: %s\n", p.filename().string().c_str(),
                        db.last_error().c_str());
            ++failed;
            continue;
        }
        std::size_t bad = 0, fields = 0;
        std::vector<DbField> fs2;
        std::string err;
        for (const DbRecord& r : db.records()) {
            if (!db.read_fields(r, fs2, err)) {
                ++bad;
                if (firstError.empty()) firstError = r.name + ": " + err;
                continue;
            }
            fields += fs2.size();
            for (const DbField& f : fs2) {
                types[int(f.type)]++;
                arities[f.values.size() > 8 ? 99 : int(f.values.size())]++;
            }
            classes[r.className.empty() ? "(none)" : r.className]++;

            // How much of the record does its own template account for?
            const Template* t = nullptr;
            for (const DbField& f : fs2) {
                if (f.name == "templateName" && !f.values.empty()) {
                    t = tpls.get(std::string(db.string(f.values[0])));
                    break;
                }
            }
            if (!t) { ++recordsNoTemplate; continue; }
            if (!t->valid) { ++recordsBadTemplate; continue; }
            ++recordsWithTemplate;
            for (const DbField& f : fs2) {
                if (t->find(f.name)) ++fieldsDeclared;
                else ++fieldsUndeclared;
            }
        }
        std::printf("  %-28s v%d  %7zu records  %9zu fields  %7zu strings  %s\n",
                    p.filename().string().c_str(), db.header().version, db.records().size(),
                    fields, db.strings().size(), bad ? "FAILURES" : "ok");
        totalRecords += db.records().size();
        totalStrings += db.strings().size();
        totalFields += fields;
        failed += bad;
    }

    std::printf("\ndatabases   : %zu\n", files.size());
    std::printf("records     : %zu decoded, %zu failed\n", totalRecords, failed);
    std::printf("fields      : %zu\n", totalFields);
    std::printf("strings     : %zu\n", totalStrings);
    std::printf("classes     : %zu distinct\n", classes.size());

    std::puts("field types:");
    for (const auto& [t, n] : types)
        std::printf("   %d %-8s %10zu\n", t, std::string(db_type_name(DbType(t))).c_str(), n);

    std::puts("values per field:");
    for (const auto& [a, n] : arities)
        std::printf("   %s%-3d %10zu\n", a == 99 ? ">" : " ", a == 99 ? 8 : a, n);

    std::printf("templates   : %s\n", tpls.ready ? "templates.arc found" : "templates.arc NOT found");
    std::printf("   records with a usable template : %zu   without: %zu   unparsable: %zu\n",
                recordsWithTemplate, recordsNoTemplate, recordsBadTemplate);
    const std::size_t seen = fieldsDeclared + fieldsUndeclared;
    std::printf("   fields the template declares   : %zu of %zu (%.2f%%)\n",
                fieldsDeclared, seen, seen ? 100.0 * double(fieldsDeclared) / double(seen) : 0.0);

    if (!firstError.empty()) std::printf("first failure: %s\n", firstError.c_str());
    return failed ? 1 : 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: arztest <game root> | --dump <file.arz> <n> | --find <file.arz> <substring>");
        return 2;
    }

    if (std::wcscmp(argv[1], L"--dump") == 0 && argc >= 4) {
        Database db;
        if (!db.open(fs::path(argv[2]))) { std::printf("%s\n", db.last_error().c_str()); return 1; }
        const std::size_t n = std::size_t(std::wcstoul(argv[3], nullptr, 10));
        if (n >= db.records().size()) { std::puts("index out of range"); return 1; }
        std::printf("%s\n%s", db.summary().c_str(), db.dump(db.records()[n]).c_str());
        return 0;
    }

    if (std::wcscmp(argv[1], L"--find") == 0 && argc >= 4) {
        Database db;
        if (!db.open(fs::path(argv[2]))) { std::printf("%s\n", db.last_error().c_str()); return 1; }
        char needle[512]{};
        ::WideCharToMultiByte(CP_UTF8, 0, argv[3], -1, needle, sizeof needle - 1, nullptr, nullptr);

        // The schema lives in templates.arc, a sibling of the database.
        Archive templates;
        const bool haveTpl = templates.open(fs::path(argv[2]).parent_path() / "templates.arc");
        const TemplateResolver resolve = [&](const std::string& p) -> std::vector<std::uint8_t> {
            if (!haveTpl) return {};
            for (const auto& e : templates.entries())
                if (lower(e.name) == p) return templates.extract(e);
            return {};
        };

        for (const DbRecord& r : db.records()) {
            if (r.name.find(needle) == std::string::npos) continue;
            Template t;
            std::vector<DbField> fields;
            std::string err;
            if (haveTpl && db.read_fields(r, fields, err)) {
                for (const DbField& f : fields) {
                    if (f.name != "templateName" || f.values.empty()) continue;
                    t = load_template(std::string(db.string(f.values[0])), resolve);
                    break;
                }
            }
            std::printf("%s", db.dump(r, haveTpl ? &t : nullptr).c_str());
            return 0;
        }
        std::puts("no match");
        return 1;
    }

    return sweep(fs::path(argv[1]));
}
