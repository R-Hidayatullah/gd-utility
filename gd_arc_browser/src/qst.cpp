#include "qst.hpp"

#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u32 = std::uint32_t;

QstEvent read_event(BinReader& r, u32& uid)
{
    QstEvent e;
    e.offset = r.pos();
    e.uid = ++uid;                    // assigned by the counter, not stored
    e.unknown = r.u32();
    e.conditions = read_condition_list(r, r.i32());
    e.actions = read_action_list(r, r.i32());
    return e;
}

QstObjective read_objective(BinReader& r, u32& uid)
{
    QstObjective o;
    o.offset = r.pos();
    o.uid = ++uid;
    o.unknown0 = r.u32();
    o.unknown1 = r.u32();
    o.conditions = read_condition_list(r, r.i32());
    o.actions = read_action_list(r, r.i32());
    return o;
}

}  // namespace

std::size_t Quest::objective_count() const noexcept
{
    std::size_t n = 0;
    for (const QstTask& t : tasks) n += t.objectives.size();
    return n;
}

std::size_t Quest::record_count() const noexcept
{
    std::size_t n = 0;
    auto count = [&](const QstList& l) { n += l.records.size(); };
    for (const QstTask& t : tasks) {
        for (const QstEvent& e : t.incentives) { count(e.conditions); count(e.actions); }
        for (const QstObjective& o : t.objectives) { count(o.conditions); count(o.actions); }
        for (const QstEvent& e : t.events) { count(e.conditions); count(e.actions); }
    }
    return n;
}

Quest parse_qst(std::span<const std::uint8_t> data)
{
    Quest q;
    q.size = data.size();

    if (data.size() < 24 || std::memcmp(data.data(), "QST2", 4) != 0) {
        q.error = "not a QST2 file";
        return q;
    }

    BinReader r{data, 4};
    try {
        q.version = r.u32();
        if (q.version < 7) {
            // The loader logs and refuses below 7, so refuse here too rather
            // than parsing a layout it would never have accepted.
            q.error = std::format("quest version {} -- the loader requires 7 or above",
                                  q.version);
            return q;
        }
        q.localizationOffset = r.u32();
        q.id = r.u32();
        q.unknown10 = r.u32();
        const std::int32_t taskCount = r.i32();
        if (taskCount < 0 || taskCount > 4096)
            throw std::runtime_error(std::format("implausible task count {}", taskCount));

        u32 uid = 1;                  // Quest2::Load seeds the counter at 1
        for (std::int32_t i = 0; i < taskCount; ++i) {
            QstTask t;
            t.offset = r.pos();
            t.uid = ++uid;
            t.uid2 = ++uid;
            t.unknownA8 = r.u32();
            t.unknownAC = r.u32();
            for (std::int32_t n = r.i32(); n > 0; --n) t.incentives.push_back(read_event(r, uid));
            for (std::int32_t n = r.i32(); n > 0; --n) t.objectives.push_back(read_objective(r, uid));
            for (std::int32_t n = r.i32(); n > 0; --n) t.events.push_back(read_event(r, uid));
            // Version gated trailing flags. This is what the version argument
            // threaded into Quest2Task::Read is for, and skipping them is what
            // desynchronises every multi-task quest -- two bytes at a time, so
            // the first task still looks right.
            if (q.version >= 8) t.flag8 = r.u8() != 0;
            if (q.version >= 9) t.flag9 = r.u8() != 0;
            t.length = r.pos() - t.offset;
            q.tasks.push_back(std::move(t));
        }

        q.tasksEnd = r.pos();
        q.locOffsetMatches = (q.tasksEnd == q.localizationOffset);

        const std::int32_t langCount = r.i32();
        if (langCount < 0 || langCount > 64)
            throw std::runtime_error(std::format("implausible language count {}", langCount));
        for (std::int32_t i = 0; i < langCount; ++i) {
            QstLanguage lang;
            lang.offset = r.pos();
            lang.tag = r.str();
            const std::int32_t n = r.i32();
            if (n < 0 || n > 100000)
                throw std::runtime_error(std::format("implausible text count {}", n));
            lang.texts.reserve(std::size_t(n));
            for (std::int32_t k = 0; k < n; ++k) lang.texts.push_back(r.str());
            q.languages.push_back(std::move(lang));
        }

        q.tiled = (r.pos() == data.size());
        q.valid = true;
    } catch (const std::exception& e) {
        q.error = e.what();
        return q;
    }

    for (const QstTask& t : q.tasks) {
        for (const QstEvent& e : t.incentives) {
            harvest_strings(e.conditions, q.tokens, q.references);
            harvest_strings(e.actions, q.tokens, q.references);
        }
        for (const QstObjective& o : t.objectives) {
            harvest_strings(o.conditions, q.tokens, q.references);
            harvest_strings(o.actions, q.tokens, q.references);
        }
        for (const QstEvent& e : t.events) {
            harvest_strings(e.conditions, q.tokens, q.references);
            harvest_strings(e.actions, q.tokens, q.references);
        }
    }
    return q;
}

std::string Quest::outline() const
{
    if (!valid) return std::format("*** quest parse failed: {} ***\n", error);

    std::string out;
    out += std::format("Quest  id 0x{:08X}   version {}   {} task{}\n", id, version,
                       tasks.size(), tasks.size() == 1 ? "" : "s");

    // The localised strings the UI shows, in the order the engine reads them:
    // group, quest name, then the task and objective text. The framing is a
    // flat list, so the roles below the first two are positional and are
    // labelled as such rather than asserted.
    for (const QstLanguage& lang : languages) {
        out += std::format("\nLanguage \"{}\"  ({} strings)  @0x{:X}\n", lang.tag,
                           lang.texts.size(), lang.offset);
        for (std::size_t i = 0; i < lang.texts.size(); ++i) {
            if (lang.texts[i].empty()) continue;
            const char* role = i == 0 ? "group" : i == 1 ? "name" : "text";
            out += std::format("   [{:2}] {:<6} \"{}\"\n", i, role, lang.texts[i]);
        }
    }

    for (std::size_t ti = 0; ti < tasks.size(); ++ti) {
        const QstTask& t = tasks[ti];
        out += std::format("\nTask {}   @0x{:X} +{} bytes\n", ti, t.offset, t.length);
        out += std::format("   uid            {}, {}   (assigned by the parse counter,\n"
                           "                  not stored in the file)\n", t.uid, t.uid2);
        out += std::format("   field @0xA8    {} (0x{:X})    <- meaning unknown\n",
                           t.unknownA8, t.unknownA8);
        out += std::format("   field @0xAC    {} (0x{:X})    <- meaning unknown\n",
                           t.unknownAC, t.unknownAC);
        out += std::format("   flags          v8:{}  v9:{}    <- meaning unknown\n",
                           t.flag8 ? 1 : 0, t.flag9 ? 1 : 0);

        auto events = [&](const char* label, const std::vector<QstEvent>& v) {
            out += std::format("   {} ({})\n", label, v.size());
            for (std::size_t i = 0; i < v.size(); ++i) {
                out += std::format("      Event {}  uid {}  field {}   @0x{:X}\n", i,
                                   v[i].uid, v[i].unknown, v[i].offset);
                write_script_list(out, "Conditions", v[i].conditions, 9);
                write_script_list(out, "Actions", v[i].actions, 9);
            }
        };
        events("Incentives", t.incentives);

        out += std::format("   Objectives ({})\n", t.objectives.size());
        for (std::size_t i = 0; i < t.objectives.size(); ++i) {
            const QstObjective& o = t.objectives[i];
            out += std::format("      Objective {}  uid {}  fields {}, {}   @0x{:X}\n", i,
                               o.uid, o.unknown0, o.unknown1, o.offset);
            write_script_list(out, "Conditions", o.conditions, 9);
            write_script_list(out, "Actions", o.actions, 9);
        }

        events("Events", t.events);
    }
    return out;
}

std::string Quest::summary() const
{
    if (!valid) return std::format("*** quest parse failed: {} ***\n", error);

    std::string out;
    out += std::format(
        "QST2 quest, version {}\n\n"
        "  +0x00 char[4] magic          \"QST2\"\n"
        "  +0x04 uint32  version        {}\n"
        "  +0x08 uint32  localisation   0x{:X}   offset of the language block;\n"
        "                               the loader skips this field, which makes it\n"
        "                               an independent check on the record walk\n"
        "  +0x0C uint32  id             0x{:08X}\n"
        "  +0x10 uint32  unknown        {}       <- meaning unknown\n"
        "  +0x14 uint32  taskCount      {}\n\n",
        version, version, localizationOffset, id, unknown10, tasks.size());

    out += std::format("tasks        : {}\nobjectives   : {}\n"
                       "conditions and actions : {}\nlanguages    : {}\n\n",
                       tasks.size(), objective_count(), record_count(), languages.size());

    out += std::format("records end  : 0x{:X}\ndeclared     : 0x{:X}   {}\n"
                       "file size    : 0x{:X}   {}\n\n",
                       tasksEnd, localizationOffset,
                       locOffsetMatches ? "MATCHES" : "*** does not match ***",
                       size, tiled ? "records tile the file exactly"
                                   : "*** records do not account for the file ***");

    if (!tokens.empty()) {
        out += std::format("quest tokens ({}):\n", tokens.size());
        for (const std::string& t : tokens) out += "  " + t + "\n";
        out += "\n";
    }
    if (!references.empty()) {
        out += std::format("references ({}):\n", references.size());
        for (const std::string& t : references) out += "  " + t + "\n";
        out += "\n";
    }

    out += "Layout recovered from Game.dll: GAME::Quest2::Load and the\n"
           "Quest2Task / Quest2Objective / Quest2Event readers it calls.\n"
           "See docs/QST.md.\n";
    return out;
}

}  // namespace gdarc
