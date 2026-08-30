// Console harness over qst.cpp and cnv.cpp: parses every .qst and .cnv in a
// game install and checks that the records tile each file exactly and land on
// the localisation offset the header declares -- a field neither loader reads,
// so it is an independent witness rather than a restatement of the parse.
//
//   qsttest "C:/GOG Games/Grim Dawn"
//   qsttest "C:/GOG Games/Grim Dawn" --dump sq_roverrescue

#include "arc.hpp"
#include "cnv.hpp"
#include "qst.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace gdarc;

namespace {

struct Tally {
    std::size_t files{0}, parsed{0}, tiled{0}, locOk{0};
    std::map<std::uint32_t, std::size_t> versions;
};

bool ends_with(const std::string& s, const char* ext)
{
    const std::size_t n = std::strlen(ext);
    return s.size() > n && s.compare(s.size() - n, n, ext) == 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: qsttest <game root> [--dump <path substring>]");
        return 2;
    }
    std::string dump;
    for (int i = 2; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--dump") {
            const std::wstring w = argv[i + 1];
            dump.assign(w.begin(), w.end());
        }

    Tally q{}, c{};
    std::size_t tasks = 0, objectives = 0, qRecords = 0;
    std::size_t steps = 0, cRecords = 0;
    std::map<std::uint32_t, std::size_t> condTypes, actTypes, stepTypes;
    std::size_t unnamedCond = 0, unnamedAct = 0;
    std::vector<std::string> failures;

    auto tally = [&](const ScriptList& l) {
        for (const ScriptRecord& rec : l.records) {
            if (rec.isCondition) {
                ++condTypes[rec.type];
                if (!rec.named) ++unnamedCond;
            } else {
                ++actTypes[rec.type];
                if (!rec.named) ++unnamedAct;
            }
        }
    };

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
            const bool isQst = ends_with(n, ".qst");
            const bool isCnv = ends_with(n, ".cnv");
            if (!isQst && !isCnv) continue;

            const std::vector<std::uint8_t> bytes = a.extract(e);
            if (isQst) {
                ++q.files;
                const Quest v = parse_qst(bytes);
                if (!v.valid) { failures.push_back(n + "  " + v.error); continue; }
                ++q.parsed;
                ++q.versions[v.version];
                if (v.tiled) ++q.tiled; else failures.push_back(n + "  does not tile");
                if (v.locOffsetMatches) ++q.locOk;
                else failures.push_back(n + "  localisation offset mismatch");
                tasks += v.tasks.size();
                objectives += v.objective_count();
                qRecords += v.record_count();
                for (const QstTask& t : v.tasks) {
                    for (const QstEvent& x : t.incentives) { tally(x.conditions); tally(x.actions); }
                    for (const QstObjective& o : t.objectives) { tally(o.conditions); tally(o.actions); }
                    for (const QstEvent& x : t.events) { tally(x.conditions); tally(x.actions); }
                }
                if (!dump.empty() && n.find(dump) != std::string::npos)
                    std::printf("===== %s =====\n%s\n%s\n", n.c_str(), v.summary().c_str(),
                                v.outline().c_str());
            } else {
                ++c.files;
                const Conversation v = parse_cnv(bytes);
                if (!v.valid) { failures.push_back(n + "  " + v.error); continue; }
                ++c.parsed;
                ++c.versions[v.version];
                if (v.tiled) ++c.tiled; else failures.push_back(n + "  does not tile");
                if (v.locOffsetMatches) ++c.locOk;
                else failures.push_back(n + "  localisation offset mismatch");
                steps += v.steps.size();
                for (const CnvStep& s : v.steps) {
                    ++stepTypes[s.type];
                    cRecords += s.conditions.records.size() + s.actions.records.size();
                    tally(s.conditions);
                    tally(s.actions);
                }
                if (!dump.empty() && n.find(dump) != std::string::npos)
                    std::printf("===== %s =====\n%s\n%s\n", n.c_str(), v.summary().c_str(),
                                v.outline().c_str());
            }
        }
    }

    auto report = [](const char* what, const Tally& t) {
        std::printf("\n%s\n  files              : %zu\n  parsed             : %zu\n"
                    "  tiled exactly      : %zu\n  loc offset matched : %zu\n  versions           : ",
                    what, t.files, t.parsed, t.tiled, t.locOk);
        for (auto [v, n] : t.versions) std::printf("v%u x%zu  ", v, n);
        std::putchar('\n');
    };
    report(".qst quests", q);
    std::printf("  tasks / objectives / records : %zu / %zu / %zu\n", tasks, objectives,
                qRecords);
    report(".cnv conversations", c);
    std::printf("  steps / records              : %zu / %zu\n", steps, cRecords);

    std::printf("\nstep kinds:\n");
    for (auto [t, n] : stepTypes)
        std::printf("  %2u  %-20s %zu\n", t, std::string(cnv_step_kind(t)).c_str(), n);

    std::printf("\ncondition types seen (both formats):\n");
    for (auto [t, n] : condTypes) {
        const std::string_view nm = condition_class_name(t);
        std::printf("  %2u  %6zu  %s\n", t, n,
                    nm.empty() ? "(class not named)" : std::string(nm).c_str());
    }
    std::printf("action types seen (both formats):\n");
    for (auto [t, n] : actTypes) {
        const std::string_view nm = action_class_name(t);
        std::printf("  %2u  %6zu  %s\n", t, n,
                    nm.empty() ? "(class not named)" : std::string(nm).c_str());
    }
    std::printf("\nrecords whose class could not be named: %zu conditions, %zu actions\n",
                unnamedCond, unnamedAct);

    if (!failures.empty()) {
        std::printf("\nfailures (%zu):\n", failures.size());
        for (std::size_t i = 0; i < failures.size() && i < 30; ++i)
            std::printf("  %s\n", failures[i].c_str());
        return 1;
    }
    std::puts("\nall files accounted for exactly.");
    return 0;
}
