// The scriptable condition and action records, shared by .qst and .cnv.
//
// Both formats embed the same two collections, read by the same code:
// GAME::ScriptableConditionCollection::Read and
// GAME::ScriptableActionCollection::Read in Game.dll. A quest hangs them off
// its objectives and events; a conversation hangs them off every dialogue
// step. Decoding them once is why adding .cnv after .qst cost a parser for the
// step tree and nothing else.
//
//   condition   u32 type, u8 subType, u32 uid, then a per-type body
//   action      u32 type, u8 subType,          then a per-type body
//
// Two asymmetries, both easy to get wrong and both load-bearing:
//
//   * actions carry no uid and no leading field; conditions carry both,
//   * the condition collection's leading u32 lives inside its own Read, which
//     the callers only invoke when the count is non-zero -- so an empty list
//     occupies its count and nothing else.
//
// See docs/QST.md for the disassembly and for how the per-type bodies were
// recovered.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gdarc {

// One decoded field, kept with the offset it was read from so a viewer can
// show what the file actually holds rather than a prettified summary.
struct ScriptField {
    std::string name;
    std::string value;
    std::string note;                 // "" when the meaning is established
    std::size_t offset{0};
    int size{0};
};

// A condition or an action.
struct ScriptRecord {
    bool isCondition{false};
    std::uint32_t type{0};
    std::uint8_t subType{0};
    std::uint32_t uid{0};             // conditions only; actions carry none
    std::size_t offset{0};
    std::size_t length{0};
    std::string className;            // "" when the class could not be named
    bool named{false};
    std::vector<ScriptField> fields;
    std::vector<std::string> strings; // every string the body held, in order
};

struct ScriptList {
    bool present{false};              // an empty list occupies only its count
    std::uint32_t logic{0};           // the collection's leading u32; conditions only
    std::size_t offset{0};
    std::vector<ScriptRecord> records;
};

// A cursor over a payload. Every read throws std::runtime_error rather than
// returning a sentinel, because a desynchronised parse produces plausible
// looking garbage and the point is to stop at the first impossible value.
class BinReader {
public:
    explicit BinReader(std::span<const std::uint8_t> d, std::size_t at = 0)
        : d_(d), o_(at) {}

    [[nodiscard]] std::size_t pos() const noexcept { return o_; }
    void seek(std::size_t o) noexcept { o_ = o; }
    [[nodiscard]] std::size_t size() const noexcept { return d_.size(); }
    [[nodiscard]] bool at_end() const noexcept { return o_ >= d_.size(); }

    std::uint32_t u32();
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    std::uint8_t u8();
    std::string str();

private:
    void need(std::size_t n) const;

    std::span<const std::uint8_t> d_;
    std::size_t o_{0};
};

// `count` is the value already read from the stream. Both handle count <= 0 by
// consuming nothing, which is the behaviour the callers in Game.dll have.
[[nodiscard]] ScriptList read_condition_list(BinReader& r, std::int32_t count);
[[nodiscard]] ScriptList read_action_list(BinReader& r, std::int32_t count);

// Names recovered from the game's own diagnostics and export table. Empty when
// the class behind that id could not be named, which viewers report as unknown
// rather than filling in.
[[nodiscard]] std::string_view condition_class_name(std::uint32_t type);
[[nodiscard]] std::string_view action_class_name(std::uint32_t type);

// Splits the strings a record named into quest tokens and asset/record paths.
void harvest_strings(const ScriptList& list, std::vector<std::string>& tokens,
                     std::vector<std::string>& references);

[[nodiscard]] bool looks_like_token(std::string_view s);
[[nodiscard]] bool looks_like_path(std::string_view s);
void push_unique(std::vector<std::string>& v, const std::string& s);

// Renders a list into an outline, indented by `indent` spaces.
void write_script_list(std::string& out, const char* label, const ScriptList& list,
                       int indent);

}  // namespace gdarc
