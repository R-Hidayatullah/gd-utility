// Decoder for Grim Dawn .qst quest files.
//
// QST2, version 9 on all 391 shipped files. The layout is not inferred: it is
// read out of `Game.dll`'s own loader -- GAME::Quest2::Load and the
// Quest2Task / Quest2Objective / Quest2Event readers it calls. The condition
// and action records it embeds are shared with .cnv and live in
// scriptable.hpp. See docs/QST.md for the disassembly this came from.
//
//   header      "QST2", version, localisation offset, id, unknown, taskCount
//   task        two unknown u32, then three record lists:
//                 incentive events, objectives, events
//               and, gated on the version, two trailing flag bytes
//   objective   two unknown u32, a condition list and an action list
//   event       one unknown u32, a condition list and an action list
//   localisation  u32 languageCount, then per language a four character tag,
//                 a string count and that many strings
//
// The check that this is right is the one that settled .msh and .map: every
// record must tile the file exactly. It does, on all 391 shipped quests, and
// the task records land exactly on the localisation offset the header declares
// -- a field the loader itself skips, so it is an independent witness.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "scriptable.hpp"

namespace gdarc {

// Kept as the names the quest code has always used; the definitions are shared
// with .cnv now that both formats read the same records.
using QstField = ScriptField;
using QstRecord = ScriptRecord;
using QstList = ScriptList;

struct QstEvent {
    std::uint32_t uid{0};             // assigned by the parse counter, not stored
    std::uint32_t unknown{0};
    std::size_t offset{0};
    QstList conditions, actions;
};

struct QstObjective {
    std::uint32_t uid{0};
    std::uint32_t unknown0{0}, unknown1{0};
    std::size_t offset{0};
    QstList conditions, actions;
};

struct QstTask {
    std::uint32_t uid{0}, uid2{0};
    std::uint32_t unknownA8{0}, unknownAC{0};
    bool flag8{false}, flag9{false};  // the version gated trailing bytes
    std::size_t offset{0}, length{0};
    std::vector<QstEvent> incentives;
    std::vector<QstObjective> objectives;
    std::vector<QstEvent> events;
};

struct QstLanguage {
    std::string tag;                  // "enUS", "deDE", ...
    std::size_t offset{0};
    std::vector<std::string> texts;
};

struct Quest {
    bool valid{false};
    std::string error;

    std::uint32_t version{0};
    std::uint32_t localizationOffset{0};   // header +0x08
    std::uint32_t id{0};                   // header +0x0C
    std::uint32_t unknown10{0};            // header +0x10

    std::vector<QstTask> tasks;
    std::vector<QstLanguage> languages;

    std::size_t tasksEnd{0};
    std::size_t size{0};
    bool tiled{false};               // records accounted for the file exactly
    bool locOffsetMatches{false};    // tasksEnd == localizationOffset

    // Everything path-shaped or token-shaped the body named, deduplicated.
    std::vector<std::string> tokens;       // BOUNTY_ACTIVE_BL, ROVER_RESCUED, ...
    std::vector<std::string> references;   // records/..., quests/..., ...

    [[nodiscard]] std::size_t objective_count() const noexcept;
    [[nodiscard]] std::size_t record_count() const noexcept;

    // A structured outline of the quest, for the preview pane.
    [[nodiscard]] std::string outline() const;
    // Header fields, counts and the tiling checks, for the structure pane.
    [[nodiscard]] std::string summary() const;
};

[[nodiscard]] Quest parse_qst(std::span<const std::uint8_t> data);

// Retained for tools that used them before the records moved into
// scriptable.hpp.
[[nodiscard]] inline std::string_view qst_condition_name(std::uint32_t t)
{
    return condition_class_name(t);
}
[[nodiscard]] inline std::string_view qst_action_name(std::uint32_t t)
{
    return action_class_name(t);
}

}  // namespace gdarc
