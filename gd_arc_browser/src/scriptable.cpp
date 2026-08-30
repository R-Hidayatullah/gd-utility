#include "scriptable.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

// The engine's BinaryReader rejects a string longer than this, so a length
// above it means the stream has desynchronised rather than that a quest holds
// a megabyte of text.
constexpr u32 kMaxString = 0x100000;

// ---------------------------------------------------------------------------
// per-type bodies
//
// Each letter is one field of the type's virtual Read, in order:
//   S  length prefixed string
//   I  u32
//   B  u8
//   i  u32, but only when subType == 1
//   b  u8,  but only when subType == 1
//   P  u32 count, that many strings, then a u32
//   L  the Lua form: string, u32 count, count x { u32, u8, u32, string },
//      then for a condition a fixed tail of u32, u32, u8, u32, string
// ---------------------------------------------------------------------------

struct TypeInfo { const char* body; const char* name; };

// 26 condition types, from the jump table in GAME::ScriptableCondition::Create.
// A null name is one the export table and the diagnostics do not identify.
constexpr TypeInfo kCond[]{
    /* 0*/ {"SB",    "ScriptableCondition_OnQuest"},
    /* 1*/ {"SIB",   "ScriptableCondition_QuestTaskComplete"},
    /* 2*/ {"I",     nullptr},
    /* 3*/ {"I",     nullptr},
    /* 4*/ {"I",     nullptr},
    /* 5*/ {"B",     nullptr},
    /* 6*/ {"SI",    "ScriptableCondition_HasFaction"},
    /* 7*/ {"SB",    nullptr},
    /* 8*/ {"I",     nullptr},
    /* 9*/ {"SIb",   "ScriptableCondition_HasItem"},
    /*10*/ {"P",     "ScriptableCondition_HasKilled"},
    /*11*/ {"SIiB",  "ScriptableCondition_HasQuestObjective"},
    /*12*/ {"L",     "ScriptableCondition (Lua)"},
    /*13*/ {"B",     nullptr},
    /*14*/ {"SIB",   "ScriptableCondition_OnQuestTask"},
    /*15*/ {"SI",    nullptr},
    /*16*/ {"P",     "ScriptableCondition_HasKilled (variant)"},
    /*17*/ {"",      nullptr},
    /*18*/ {"SB",    nullptr},
    /*19*/ {"SB",    "ScriptableCondition_QuestBlocked"},
    /*20*/ {"SB",    nullptr},
    /*21*/ {"SI",    "ScriptableCondition_CheckRandomValue"},
    /*22*/ {"I",     nullptr},
    /*23*/ {"I",     nullptr},
    /*24*/ {"I",     nullptr},
    /*25*/ {"IB",    nullptr},
};

// 27 action types, from GAME::ScriptableAction::Create. There is no type 0 and
// no type 16; the factory returns null for both, and no shipped file uses them.
constexpr TypeInfo kAction[]{
    /* 0*/ {nullptr, nullptr},
    /* 1*/ {"SI",    "ScriptableAction_BeginQuestTask"},
    /* 2*/ {"S",     nullptr},
    /* 3*/ {"SI",    nullptr},
    /* 4*/ {"I",     "ScriptableAction_GiveMoney"},
    /* 5*/ {"SI",    nullptr},
    /* 6*/ {"SI",    "ScriptableAction_GiveItem"},
    /* 7*/ {"I",     "ScriptableAction_GiveLevel"},
    /* 8*/ {"I",     "ScriptableAction_GiveExperience"},
    /* 9*/ {"S",     nullptr},
    /*10*/ {"S",     nullptr},
    /*11*/ {"L",     "ScriptableAction (Lua)"},
    /*12*/ {"S",     nullptr},
    /*13*/ {"S",     "ScriptableAction (sound; preloads a SoundPak)"},
    /*14*/ {"I",     nullptr},
    /*15*/ {"I",     "ScriptableAction_GiveSkillPoint"},
    /*16*/ {nullptr, nullptr},
    /*17*/ {"S",     nullptr},
    /*18*/ {"I",     "ScriptableAction_GiveAttribPoint"},
    /*19*/ {"S",     nullptr},
    /*20*/ {"SI",    "ScriptableAction_GiveRandomItem"},
    /*21*/ {"SII",   "ScriptableAction_GenerateRandomValue"},
    /*22*/ {"S",     "ScriptableAction_CastSkill"},
    /*23*/ {"S",     nullptr},
    /*24*/ {"SI",    nullptr},
    /*25*/ {"I",     "ScriptableAction_GiveDevotion"},
    /*26*/ {"I",     "ScriptableAction_GiveTribute"},
    /*27*/ {"I",     "ScriptableAction_UnlockTutorial"},
    /*28*/ {"SB",    "ScriptableAction_PlayVideo"},
};

constexpr std::size_t kCondCount = std::size(kCond);
constexpr std::size_t kActionCount = std::size(kAction);

void read_body(BinReader& r, const char* spec, u8 sub, ScriptRecord& rec, bool condition)
{
    int index = 0;
    for (const char* p = spec; *p; ++p) {
        const std::size_t at = r.pos();
        switch (*p) {
            case 'S': {
                std::string s = r.str();
                rec.fields.push_back(ScriptField{std::format("field{}", index++),
                                                 std::format("\"{}\"", s), {}, at,
                                                 int(r.pos() - at)});
                rec.strings.push_back(std::move(s));
                break;
            }
            case 'I': {
                const u32 v = r.u32();
                rec.fields.push_back(ScriptField{std::format("field{}", index++),
                                                 std::format("{} (0x{:X})", v, v),
                                                 "meaning unknown", at, 4});
                break;
            }
            case 'B': {
                const u8 v = r.u8();
                rec.fields.push_back(ScriptField{std::format("field{}", index++),
                                                 std::format("{}", int(v)),
                                                 "meaning unknown", at, 1});
                break;
            }
            case 'i':
                if (sub == 1) {
                    const u32 v = r.u32();
                    rec.fields.push_back(ScriptField{std::format("field{}", index++),
                                                     std::format("{} (0x{:X})", v, v),
                                                     "present only when subType == 1",
                                                     at, 4});
                } else {
                    ++index;
                }
                break;
            case 'b':
                if (sub == 1) {
                    const u8 v = r.u8();
                    rec.fields.push_back(ScriptField{std::format("field{}", index++),
                                                     std::format("{}", int(v)),
                                                     "present only when subType == 1",
                                                     at, 1});
                } else {
                    ++index;
                }
                break;
            case 'P': {                       // count, strings, trailing u32
                const std::int32_t n = r.i32();
                rec.fields.push_back(ScriptField{"count", std::format("{}", n), {}, at, 4});
                for (std::int32_t i = 0; i < n; ++i) {
                    const std::size_t sat = r.pos();
                    std::string s = r.str();
                    rec.fields.push_back(ScriptField{std::format("path[{}]", i),
                                                     std::format("\"{}\"", s), {}, sat,
                                                     int(r.pos() - sat)});
                    rec.strings.push_back(std::move(s));
                }
                const std::size_t tat = r.pos();
                const u32 t = r.u32();
                rec.fields.push_back(ScriptField{"trailing", std::format("{}", t),
                                                 "meaning unknown", tat, 4});
                break;
            }
            case 'L': {                       // the Lua form
                const std::size_t cat = r.pos();
                std::string call = r.str();
                rec.fields.push_back(ScriptField{"luaCall", std::format("\"{}\"", call),
                                                 "Lua function, resolved through LuaManager",
                                                 cat, int(r.pos() - cat)});
                rec.strings.push_back(std::move(call));

                const std::size_t nat = r.pos();
                const std::int32_t n = r.i32();
                rec.fields.push_back(ScriptField{"paramCount", std::format("{}", n), {},
                                                 nat, 4});
                for (std::int32_t i = 0; i < n; ++i) {
                    const std::size_t pat = r.pos();
                    const u32 a = r.u32();
                    const u8 b = r.u8();
                    const u32 c = r.u32();
                    std::string s = r.str();
                    rec.fields.push_back(ScriptField{
                        std::format("param[{}]", i),
                        std::format("{}, {}, {}, \"{}\"", a, int(b), c, s),
                        "meaning of the three numeric fields unknown", pat,
                        int(r.pos() - pat)});
                    rec.strings.push_back(std::move(s));
                }
                if (condition) {              // the condition form has a fixed tail
                    const std::size_t tat = r.pos();
                    const u32 t0 = r.u32();
                    const u32 t1 = r.u32();
                    const u8 t2 = r.u8();
                    const u32 t3 = r.u32();
                    std::string s = r.str();
                    rec.fields.push_back(ScriptField{
                        "tail",
                        std::format("{}, {}, {}, {}, \"{}\"", t0, t1, int(t2), t3, s),
                        "meaning unknown", tat, int(r.pos() - tat)});
                    rec.strings.push_back(std::move(s));
                }
                break;
            }
            default:
                throw std::runtime_error("internal: bad body spec");
        }
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// BinReader
// ---------------------------------------------------------------------------

void BinReader::need(std::size_t n) const
{
    if (o_ + n > d_.size())
        throw std::runtime_error(std::format("ran past the end of the file at 0x{:X}", o_));
}

// The member is named u32(), which shadows the file-local alias, so these
// three spell the types out.
std::uint32_t BinReader::u32()
{
    need(4);
    std::uint32_t v;
    std::memcpy(&v, d_.data() + o_, 4);
    o_ += 4;
    return v;
}

std::uint8_t BinReader::u8()
{
    need(1);
    return d_[o_++];
}

std::string BinReader::str()
{
    const std::size_t at = o_;
    const std::uint32_t n = this->u32();
    if (n > kMaxString)
        throw std::runtime_error(std::format("implausible string length {} at 0x{:X}", n, at));
    need(n);
    std::string s(reinterpret_cast<const char*>(d_.data() + o_), n);
    o_ += n;
    return s;
}

// ---------------------------------------------------------------------------
// collections
// ---------------------------------------------------------------------------

ScriptList read_condition_list(BinReader& r, std::int32_t n)
{
    ScriptList list;
    list.offset = r.pos();
    // ScriptableConditionCollection::Read holds the collection's own leading
    // u32, and its callers only invoke it when the count is non-zero -- so an
    // empty list occupies its count and nothing else.
    if (n <= 0) return list;
    list.present = true;
    list.logic = r.u32();
    for (std::int32_t i = 0; i < n; ++i) {
        ScriptRecord rec;
        rec.isCondition = true;
        rec.offset = r.pos();
        rec.type = r.u32();
        rec.subType = r.u8();
        rec.uid = r.u32();
        if (rec.type >= kCondCount || !kCond[rec.type].body)
            throw std::runtime_error(
                std::format("unknown condition type {} at 0x{:X}", rec.type, rec.offset));
        if (kCond[rec.type].name) {
            rec.className = kCond[rec.type].name;
            rec.named = true;
        }
        read_body(r, kCond[rec.type].body, rec.subType, rec, /*condition=*/true);
        rec.length = r.pos() - rec.offset;
        list.records.push_back(std::move(rec));
    }
    return list;
}

ScriptList read_action_list(BinReader& r, std::int32_t n)
{
    ScriptList list;
    list.offset = r.pos();
    if (n <= 0) return list;
    list.present = true;
    for (std::int32_t i = 0; i < n; ++i) {
        ScriptRecord rec;
        rec.offset = r.pos();
        rec.type = r.u32();
        rec.subType = r.u8();
        if (rec.type >= kActionCount || !kAction[rec.type].body)
            throw std::runtime_error(
                std::format("unknown action type {} at 0x{:X}", rec.type, rec.offset));
        if (kAction[rec.type].name) {
            rec.className = kAction[rec.type].name;
            rec.named = true;
        }
        read_body(r, kAction[rec.type].body, rec.subType, rec, /*condition=*/false);
        rec.length = r.pos() - rec.offset;
        list.records.push_back(std::move(rec));
    }
    return list;
}

std::string_view condition_class_name(std::uint32_t type)
{
    if (type >= kCondCount || !kCond[type].name) return {};
    return kCond[type].name;
}

std::string_view action_class_name(std::uint32_t type)
{
    if (type >= kActionCount || !kAction[type].name) return {};
    return kAction[type].name;
}

// ---------------------------------------------------------------------------
// harvesting and rendering
// ---------------------------------------------------------------------------

bool looks_like_token(std::string_view s)
{
    if (s.size() < 3 || s.size() > 64) return false;
    bool upper = false;
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') { upper = true; continue; }
        if ((c >= '0' && c <= '9') || c == '_') continue;
        return false;
    }
    return upper;
}

bool looks_like_path(std::string_view s)
{
    return s.find('/') != std::string_view::npos && s.size() > 4 && s.size() < 260;
}

void push_unique(std::vector<std::string>& v, const std::string& s)
{
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

void harvest_strings(const ScriptList& l, std::vector<std::string>& tokens,
                     std::vector<std::string>& refs)
{
    for (const ScriptRecord& rec : l.records)
        for (const std::string& s : rec.strings) {
            if (looks_like_path(s)) push_unique(refs, s);
            else if (looks_like_token(s)) push_unique(tokens, s);
        }
}

void write_script_list(std::string& out, const char* label, const ScriptList& l, int indent)
{
    const std::string pad(std::size_t(indent), ' ');
    if (!l.present) {
        out += std::format("{}{}: none\n", pad, label);
        return;
    }
    out += std::format("{}{} ({}), logic = {}   @0x{:X}\n", pad, label, l.records.size(),
                       l.logic, l.offset);
    for (const ScriptRecord& rec : l.records) {
        out += std::format("{}  [{}] type {}{}  sub {}{}   @0x{:X} +{}\n", pad,
                           rec.isCondition ? "cond" : "act ", rec.type,
                           rec.named ? std::format(" {}", rec.className)
                                     : std::string("  (class not named)"),
                           int(rec.subType),
                           rec.isCondition ? std::format("  uid {}", rec.uid)
                                           : std::string{},
                           rec.offset, rec.length);
        for (const ScriptField& f : rec.fields)
            out += std::format("{}      +0x{:04X}  {:<12} {}{}\n", pad, f.offset, f.name,
                               f.value, f.note.empty() ? "" : "    <- " + f.note);
    }
}

}  // namespace gdarc
