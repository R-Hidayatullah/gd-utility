#include "cnv.hpp"

#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u32 = std::uint32_t;

// Reads one step and, recursively, its children. Depth first, which is what
// makes the step's position its localisation index.
u32 read_step(BinReader& r, Conversation& c, u32 version, int depth, u32 parent)
{
    if (depth > 512) throw std::runtime_error("conversation nested past 512 deep");

    const u32 self = u32(c.steps.size());
    c.steps.emplace_back();
    {
        CnvStep& s = c.steps.back();
        s.index = self;
        s.offset = r.pos();
        s.depth = depth;
        s.parent = parent;
    }

    const std::int32_t childCount = r.i32();
    if (childCount < 0 || childCount > 100000)
        throw std::runtime_error(std::format("implausible child count {}", childCount));

    const u32 type = r.u32();
    const u32 unknown = r.u32();
    bool hasLink = false;
    u32 linkId = 0;
    if (type == kCnvLink) { hasLink = true; linkId = r.u32(); }

    // Version 6 added a voice-over path per step; SoundManager::Load takes it.
    std::string vo;
    if (version >= 6) vo = r.str();

    ScriptList conds = read_condition_list(r, r.i32());
    ScriptList acts = read_action_list(r, r.i32());

    {
        CnvStep& s = c.steps[self];
        s.type = type;
        s.unknown = unknown;
        s.hasLink = hasLink;
        s.linkId = linkId;
        s.voPath = std::move(vo);
        s.conditions = std::move(conds);
        s.actions = std::move(acts);
    }

    for (std::int32_t i = 0; i < childCount; ++i) {
        const u32 child = read_step(r, c, version, depth + 1, self);
        c.steps[self].children.push_back(child);
    }
    c.steps[self].length = r.pos() - c.steps[self].offset;
    return self;
}

}  // namespace

std::string_view cnv_step_tag(u32 type)
{
    switch (type) {
        case kCnvContinue: return "tagContinue";
        case kCnvAccept:   return "tagAccept";
        case kCnvDecline:  return "tagDecline";
        case kCnvEnd:      return "tagEndConversation";
        case kCnvLink:     return "tagContinue";   // unless the link target overrides
        default:           return {};
    }
}

std::string_view cnv_step_kind(u32 type)
{
    switch (type) {
        case kCnvRoot:     return "root";
        case kCnvSpeech:   return "speech";
        case kCnvContinue: return "choice: continue";
        case kCnvAccept:   return "choice: accept";
        case kCnvDecline:  return "choice: decline";
        case kCnvEnd:      return "end";
        case kCnvLink:     return "link";
        case kCnvSelector: return "selector";
        default:           return "unknown kind";
    }
}

std::string_view Conversation::text_for(const CnvStep& s, int lang) const
{
    if (languages.empty()) return {};
    const std::size_t li = lang < 0 ? 0 : std::size_t(lang);
    if (li >= languages.size()) return {};
    const std::vector<std::string>& texts = languages[li].texts;
    // Conversation::GetText indexes the language block by the step's
    // localisation index, which is its position in the depth first walk.
    if (s.index >= texts.size()) return {};
    if (!texts[s.index].empty()) return texts[s.index];
    // A link with no text of its own borrows its target's, which is what
    // GetText falls back to.
    if (s.type == kCnvLink && s.linkId < texts.size()) return texts[s.linkId];
    return {};
}

Conversation parse_cnv(std::span<const std::uint8_t> data)
{
    Conversation c;
    c.size = data.size();

    if (data.size() < 16 || std::memcmp(data.data(), "CNV ", 4) != 0) {
        c.error = "not a CNV file";
        return c;
    }

    BinReader r{data, 4};
    try {
        c.version = r.u32();
        if (c.version < 5) {
            // Build logs "Conversation file is old version!" and gives up.
            c.error = std::format("conversation version {} -- the loader requires 5 or above",
                                  c.version);
            return c;
        }
        c.localizationOffset = r.u32();
        c.id = r.u32();

        read_step(r, c, c.version, 0, 0xFFFFFFFFu);
        c.stepsEnd = r.pos();
        c.locOffsetMatches = (c.stepsEnd == c.localizationOffset);

        const std::int32_t langCount = r.i32();
        if (langCount < 0 || langCount > 64)
            throw std::runtime_error(std::format("implausible language count {}", langCount));
        for (std::int32_t i = 0; i < langCount; ++i) {
            CnvLanguage lang;
            lang.offset = r.pos();
            lang.tag = r.str();
            const std::int32_t n = r.i32();
            if (n < 0 || n > 200000)
                throw std::runtime_error(std::format("implausible text count {}", n));
            lang.texts.reserve(std::size_t(n));
            for (std::int32_t k = 0; k < n; ++k) lang.texts.push_back(r.str());
            c.languages.push_back(std::move(lang));
        }

        c.tiled = (r.pos() == data.size());
        c.valid = true;
    } catch (const std::exception& e) {
        c.error = e.what();
        return c;
    }

    for (const CnvStep& s : c.steps) {
        harvest_strings(s.conditions, c.tokens, c.references);
        harvest_strings(s.actions, c.tokens, c.references);
        if (!s.voPath.empty()) push_unique(c.sounds, s.voPath);
    }
    for (const std::string& ref : c.references) {
        std::string low = ref;
        for (char& ch : low) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (low.size() > 4 && low.compare(low.size() - 4, 4, ".qst") == 0)
            push_unique(c.questRefs, ref);
    }
    return c;
}

// ---------------------------------------------------------------------------
// rendering
// ---------------------------------------------------------------------------

std::string Conversation::outline() const
{
    if (!valid) return std::format("*** conversation parse failed: {} ***\n", error);

    std::string out;
    out += std::format("Conversation  id 0x{:08X}   version {}   {} steps\n", id, version,
                       steps.size());
    if (!languages.empty())
        out += std::format("Language \"{}\"  ({} strings)\n", languages.front().tag,
                           languages.front().texts.size());
    out += "\n";

    // Depth first, drawing the tree with the usual guides. A link is shown with
    // the index it jumps to and, where it has none of its own, the text it
    // borrows from the target.
    struct Frame { u32 step; std::string prefix; bool last; };
    std::vector<Frame> stack;
    if (!steps.empty()) stack.push_back(Frame{0, "", true});

    while (!stack.empty()) {
        const Frame f = stack.back();
        stack.pop_back();
        const CnvStep& s = steps[f.step];

        std::string branch;
        if (s.depth > 0) branch = f.prefix + (f.last ? "\\-- " : "+-- ");

        const std::string_view tag = cnv_step_tag(s.type);
        out += std::format("{}[{}] {}{}{}   @0x{:X} +{}\n", branch, s.index,
                           cnv_step_kind(s.type),
                           tag.empty() ? std::string{} : std::format("  \"{}\"", tag),
                           s.hasLink ? std::format("  -> [{}]", s.linkId) : std::string{},
                           s.offset, s.length);

        const std::string pad = f.prefix + (s.depth > 0 ? (f.last ? "    " : "|   ") : "");
        const std::string_view txt = text_for(s);
        if (!txt.empty()) out += std::format("{}    \"{}\"\n", pad, txt);
        if (!s.voPath.empty()) out += std::format("{}    vo: {}\n", pad, s.voPath);
        if (s.unknown) out += std::format("{}    field @0x50: {}   <- meaning unknown\n",
                                          pad, s.unknown);
        if (s.conditions.present)
            write_script_list(out, "Conditions", s.conditions, int(pad.size()) + 4);
        if (s.actions.present)
            write_script_list(out, "Actions", s.actions, int(pad.size()) + 4);

        // Push in reverse so the first child comes off the stack first.
        for (std::size_t i = s.children.size(); i-- > 0;)
            stack.push_back(Frame{s.children[i], pad, i + 1 == s.children.size()});
    }
    return out;
}

std::string Conversation::summary() const
{
    if (!valid) return std::format("*** conversation parse failed: {} ***\n", error);

    std::size_t kinds[16]{};
    std::size_t records = 0;
    for (const CnvStep& s : steps) {
        if (s.type < 16) ++kinds[s.type];
        records += s.conditions.records.size() + s.actions.records.size();
    }

    std::string out;
    out += std::format(
        "CNV conversation, version {}\n\n"
        "  +0x00 char[4] magic          \"CNV \"\n"
        "  +0x04 uint32  version        {}     the loader refuses below 5\n"
        "  +0x08 uint32  localisation   0x{:X}   offset of the language block;\n"
        "                               the loader skips this field, which makes it\n"
        "                               an independent check on the step walk\n"
        "  +0x0C uint32  id             0x{:08X}\n"
        "  +0x10           the root step\n\n",
        version, version, localizationOffset, id);

    out += std::format("steps        : {}\nconditions and actions : {}\n"
                       "languages    : {}\n\nstep kinds:\n",
                       steps.size(), records, languages.size());
    for (u32 t = 0; t < 16; ++t)
        if (kinds[t])
            out += std::format("  {:>2}  {:<20} {}\n", t, cnv_step_kind(t), kinds[t]);

    out += std::format("\nsteps end    : 0x{:X}\ndeclared     : 0x{:X}   {}\n"
                       "file size    : 0x{:X}   {}\n\n",
                       stepsEnd, localizationOffset,
                       locOffsetMatches ? "MATCHES" : "*** does not match ***",
                       size, tiled ? "records tile the file exactly"
                                   : "*** records do not account for the file ***");

    auto list = [&](const char* label, const std::vector<std::string>& v) {
        if (v.empty()) return;
        out += std::format("{} ({}):\n", label, v.size());
        for (const std::string& s : v) out += "  " + s + "\n";
        out += "\n";
    };
    list("quest references", questRefs);
    list("quest tokens", tokens);
    list("other references", references);
    list("voice-over", sounds);

    out += "A step's position in the depth first walk is its localisation index:\n"
           "Conversation::GetText looks the dialogue up by exactly that index, and\n"
           "EstablishLinks resolves a type 7 step's linkId against the same list.\n"
           "Layout recovered from Game.dll: GAME::Conversation::Build and\n"
           "GAME::ConversationStep::Read. See docs/CNV.md.\n";
    return out;
}

}  // namespace gdarc
