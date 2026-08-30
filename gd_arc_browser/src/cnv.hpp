// Decoder for Grim Dawn .cnv conversation files.
//
// "CNV ", versions 5 and 6. Read out of `Game.dll`'s own loader --
// GAME::Conversation::Build and GAME::ConversationStep::Read -- not inferred.
// See docs/CNV.md.
//
//   header   "CNV ", version, localisation offset, id
//   step     recursive, depth first:
//              i32 childCount
//              u32 type
//              u32 unknown
//              u32 linkId          only when type == 7
//              string voPath       only when version >= 6
//              i32 conditionCount, then that collection
//              i32 actionCount,    then that collection
//              childCount x step
//   localisation  the same block .qst uses
//
// A conversation is a tree of steps with jumps: a step's position in the depth
// first walk is its **localisation index**, and Conversation::GetText looks the
// dialogue up by exactly that index, so the graph and the text are joined by
// the traversal order rather than by anything stored. A type 7 step is a jump,
// and Conversation::EstablishLinks resolves its linkId as an index into that
// same flattened list.
//
// Records tile all 480 shipped conversations exactly and land on the
// localisation offset the header declares, which the loader itself never reads.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "scriptable.hpp"

namespace gdarc {

// Step kinds, from GAME::ConversationStep::GetTypeTag and GetSortOrder. The
// tags are the game's own UI strings; a kind with no tag is reported by number.
enum : std::uint32_t {
    kCnvRoot      = 0,   // exactly one per file, the tree root
    kCnvSpeech    = 1,   // an NPC line; the availability check hangs off this
    kCnvContinue  = 2,   // "tagContinue" -- a player choice
    kCnvAccept    = 3,   // "tagAccept"
    kCnvDecline   = 4,   // "tagDecline"
    kCnvEnd       = 6,   // "tagEndConversation"
    kCnvLink      = 7,   // a jump; carries a linkId
    kCnvSelector  = 8,   // resolves its text through an available type 1 child
};

struct CnvStep {
    std::uint32_t index{0};        // depth first position == localisation index
    std::uint32_t type{0};
    std::uint32_t unknown{0};      // ConversationStep+0x50; meaning unknown
    bool hasLink{false};
    std::uint32_t linkId{0};       // index into the flattened step list
    std::string voPath;            // sound the step plays; version >= 6 only
    std::size_t offset{0};
    std::size_t length{0};
    int depth{0};
    ScriptList conditions, actions;
    std::vector<std::uint32_t> children;   // indices into Conversation::steps
    std::uint32_t parent{0xFFFFFFFFu};
};

struct CnvLanguage {
    std::string tag;
    std::size_t offset{0};
    std::vector<std::string> texts;
};

struct Conversation {
    bool valid{false};
    std::string error;

    std::uint32_t version{0};
    std::uint32_t localizationOffset{0};   // header +0x08, skipped by the loader
    std::uint32_t id{0};                   // header +0x0C

    // Flat, in depth first order, so a step's subscript is its localisation
    // index and a linkId indexes this directly -- exactly what
    // Conversation::EstablishLinks does.
    std::vector<CnvStep> steps;
    std::vector<CnvLanguage> languages;

    std::size_t stepsEnd{0};
    std::size_t size{0};
    bool tiled{false};
    bool locOffsetMatches{false};

    std::vector<std::string> tokens;       // quest tokens the conditions test
    std::vector<std::string> references;   // record and asset paths named
    std::vector<std::string> questRefs;    // quests/... specifically
    std::vector<std::string> sounds;       // voice-over paths

    // The text for a step in the chosen language, or "" when there is none.
    // `lang` is an index into `languages`; -1 picks the first.
    [[nodiscard]] std::string_view text_for(const CnvStep& s, int lang = -1) const;

    [[nodiscard]] std::string outline() const;   // the dialogue tree
    [[nodiscard]] std::string summary() const;   // header, counts and the checks
};

[[nodiscard]] Conversation parse_cnv(std::span<const std::uint8_t> data);

// "tagContinue", "tagAccept", ... or "" when the kind carries no tag.
[[nodiscard]] std::string_view cnv_step_tag(std::uint32_t type);
// A short human label for the kind, always non-empty.
[[nodiscard]] std::string_view cnv_step_kind(std::uint32_t type);

}  // namespace gdarc
