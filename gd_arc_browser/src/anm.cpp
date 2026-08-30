#include "anm.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

constexpr u32 kMaxString = 0x100000;
constexpr std::size_t kKeySize = 56;      // 14 floats

struct Cursor {
    std::span<const u8> d;
    std::size_t o{0};

    void need(std::size_t n) const
    {
        if (o + n > d.size())
            throw std::runtime_error(std::format("ran past the end of the file at 0x{:X}", o));
    }
    u32 u32v() { need(4); u32 v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
    float f32v() { need(4); float v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
    std::string str()
    {
        const std::size_t at = o;
        const u32 n = u32v();
        if (n > kMaxString)
            throw std::runtime_error(
                std::format("implausible name length {} at 0x{:X}", n, at));
        need(n);
        std::string s(reinterpret_cast<const char*>(d.data() + o), n);
        o += n;
        return s;
    }
};

// ---------------------------------------------------------------------------
// the trailing text script
//
// LoadANMData tokenises it itself, looking for three block kinds and reading
// `key = value` pairs inside braces. This does the same, and keeps every pair
// rather than only the ones the engine acts on.
// ---------------------------------------------------------------------------

struct Lexer {
    std::string_view s;
    std::size_t i{0};

    // Tokens are whitespace separated, with braces, equals and quoted strings
    // as their own tokens -- which is how the engine's own tokeniser behaves.
    bool next(std::string& out)
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' ||
                                s[i] == '\n' || s[i] == ','))
            ++i;
        if (i >= s.size()) return false;

        if (s[i] == '"') {
            const std::size_t start = ++i;
            while (i < s.size() && s[i] != '"') ++i;
            out.assign(s.substr(start, i - start));
            if (i < s.size()) ++i;
            return true;
        }
        if (s[i] == '{' || s[i] == '}' || s[i] == '=') {
            out.assign(1, s[i++]);
            return true;
        }
        const std::size_t start = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' &&
               s[i] != '\n' && s[i] != '{' && s[i] != '}' && s[i] != '=' && s[i] != ',')
            ++i;
        out.assign(s.substr(start, i - start));
        return !out.empty();
    }
};

std::vector<AnmEvent> parse_script(std::string_view text)
{
    std::vector<AnmEvent> out;
    Lexer lex{text, 0};
    std::string tok;

    while (lex.next(tok)) {
        if (tok != "CallbackPoint" && tok != "CreateEntity" && tok != "RagDollData")
            continue;

        AnmEvent ev;
        ev.kind = tok;
        if (!lex.next(tok) || tok != "{") continue;

        std::string key;
        while (lex.next(key) && key != "}") {
            std::string eq;
            if (!lex.next(eq) || eq != "=") break;
            std::string value;
            if (!lex.next(value)) break;
            if (key == "frame") {
                ev.frame = std::atoi(value.c_str());
            }
            ev.fields.emplace_back(std::move(key), std::move(value));
        }
        out.push_back(std::move(ev));
    }
    return out;
}

bool looks_textual(std::span<const u8> d)
{
    if (d.empty()) return true;
    std::size_t ok = 0;
    for (u8 b : d)
        if (b == '\t' || b == '\r' || b == '\n' || (b >= 0x20 && b < 0x7F)) ++ok;
    return ok * 100 / d.size() >= 95;
}

}  // namespace

std::array<float, 4> AnmKey::engine_rotation() const noexcept
{
    return {-rotation[0], -rotation[1], -rotation[2], rotation[3]};
}

std::array<float, 4> AnmKey::engine_stretch() const noexcept
{
    return {-stretch[0], -stretch[1], -stretch[2], stretch[3]};
}

bool AnmTrack::animated() const noexcept
{
    if (keys.size() < 2) return false;
    const AnmKey& a = keys.front();
    for (std::size_t i = 1; i < keys.size(); ++i) {
        const AnmKey& b = keys[i];
        for (int k = 0; k < 3; ++k) {
            if (std::abs(a.translation[k] - b.translation[k]) > 1e-5f) return true;
            if (std::abs(a.scale[k] - b.scale[k]) > 1e-5f) return true;
        }
        for (int k = 0; k < 4; ++k) {
            if (std::abs(a.rotation[k] - b.rotation[k]) > 1e-5f) return true;
            if (std::abs(a.stretch[k] - b.stretch[k]) > 1e-5f) return true;
        }
    }
    return false;
}

std::size_t Animation::animated_track_count() const noexcept
{
    std::size_t n = 0;
    for (const AnmTrack& t : tracks) if (t.animated()) ++n;
    return n;
}

Animation parse_anm(std::span<const u8> data)
{
    Animation a;
    a.size = data.size();

    if (data.size() < 16 || std::memcmp(data.data(), "ANM", 3) != 0) {
        a.error = "not an ANM file";
        return a;
    }

    Cursor c{data, 3};
    try {
        c.need(1);
        a.version = data[c.o++];
        if (a.version != 2) {
            // LoadANMData has a version 1 branch -- a 32 byte fixed name and
            // 28 byte keys with no scale or stretch -- but nothing ships in
            // that form, so there is no data to check a reading against.
            a.error = std::format("ANM version {}; only version 2 is understood "
                                  "(nothing shipped uses version 1)", a.version);
            return a;
        }
        a.trackCount = c.u32v();
        a.frameCount = c.u32v();
        a.frameRate = c.u32v();

        if (a.trackCount > 65536)
            throw std::runtime_error(std::format("implausible track count {}", a.trackCount));
        if (a.frameCount > 1000000)
            throw std::runtime_error(std::format("implausible frame count {}", a.frameCount));

        a.tracks.reserve(a.trackCount);
        for (u32 t = 0; t < a.trackCount; ++t) {
            AnmTrack track;
            track.offset = c.o;
            track.name = c.str();
            track.keyOffset = c.o;
            // Every track carries frameCount keys: the format is fully sampled,
            // and the count comes from the file header rather than per track.
            c.need(std::size_t(a.frameCount) * kKeySize);
            track.keys.reserve(a.frameCount);
            for (u32 f = 0; f < a.frameCount; ++f) {
                AnmKey k;
                for (int i = 0; i < 3; ++i) k.translation[std::size_t(i)] = c.f32v();
                for (int i = 0; i < 4; ++i) k.rotation[std::size_t(i)] = c.f32v();
                for (int i = 0; i < 3; ++i) k.scale[std::size_t(i)] = c.f32v();
                for (int i = 0; i < 4; ++i) k.stretch[std::size_t(i)] = c.f32v();
                track.keys.push_back(k);
            }
            a.tracks.push_back(std::move(track));
        }

        a.keysEnd = c.o;
        const std::span<const u8> tail = data.subspan(c.o);
        if (!tail.empty()) {
            if (!looks_textual(tail))
                throw std::runtime_error(
                    std::format("{} bytes after the last key, and they are not the "
                                "text event script", tail.size()));
            a.script.assign(reinterpret_cast<const char*>(tail.data()), tail.size());
            a.events = parse_script(a.script);
        }
        a.accounted = true;
        a.valid = true;
    } catch (const std::exception& e) {
        a.error = e.what();
        return a;
    }
    return a;
}

std::string Animation::summary() const
{
    if (!valid) return std::format("*** animation parse failed: {} ***\n", error);

    std::string out;
    out += std::format(
        "ANM animation, version {}\n\n"
        "  +0x00 char[3] magic        \"ANM\"\n"
        "  +0x03 uint8   version      {}\n"
        "  +0x04 uint32  trackCount   {}\n"
        "  +0x08 uint32  frameCount   {}\n"
        "  +0x0C uint32  frameRate    {}\n"
        "  +0x10          the first track\n\n",
        version, version, trackCount, frameCount, frameRate);

    out += std::format("duration     : {:.3f} s  ({} frames at {} fps)\n",
                       duration(), frameCount, frameRate);
    out += std::format("tracks       : {}   ({} carry motion, {} are a constant pose)\n",
                       tracks.size(), animated_track_count(),
                       tracks.size() - animated_track_count());
    out += std::format("keys         : {} ({} per track x {} tracks)\n",
                       std::size_t(frameCount) * tracks.size(), frameCount, tracks.size());
    out += std::format("key data ends: 0x{:X}\nfile size    : 0x{:X}\n",
                       keysEnd, size);
    out += std::format("script       : {}\n\n",
                       script.empty() ? std::string("none")
                                      : std::format("{} bytes of text, {} events",
                                                    script.size(), events.size()));

    out += "Track record:\n"
           "  uint32 nameLength\n"
           "  char   name[nameLength]        a bone name\n"
           "  key    keys[frameCount]        every track is fully sampled --\n"
           "                                 no sparse keyframes, no per-track count\n\n"
           "Key, 56 bytes:\n"
           "  float3  translation\n"
           "  float4  rotation      quaternion, unit on 100% of shipped keys\n"
           "  float3  scale         (1,1,1) on 99% of shipped keys\n"
           "  float4  stretch       quaternion, unit on 100% of shipped keys\n\n"
           "That is Shoemake's affine decomposition, M = T * R * Sq * S * Sq^-1,\n"
           "which is what a 3ds Max exporter emits. The loader negates the vector\n"
           "part of both quaternions as it reads them -- a handedness flip. The\n"
           "values shown in the outline are what the file holds.\n\n"
           "Layout recovered from Engine.dll: GAME::GraphicsAnim::LoadANMData and\n"
           "the per-track reader at RVA 00097C20. See docs/ANM.md.\n";
    return out;
}

std::string Animation::outline() const
{
    if (!valid) return std::format("*** animation parse failed: {} ***\n", error);

    std::string out;
    out += std::format("Animation   {} tracks   {} frames at {} fps   {:.3f} s\n",
                       tracks.size(), frameCount, frameRate, duration());
    out += std::format("{} tracks carry motion; the rest hold a constant pose.\n\n",
                       animated_track_count());

    // The track names are the skeleton. The file stores no parent links, so
    // this is a listing rather than a tree -- but the names are 3ds Max Biped
    // names, and they are the same names a .msh carries in section 8, which is
    // how a clip binds to a model.
    out += "Skeleton (track order; the file stores no parent links)\n";
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const AnmTrack& t = tracks[i];
        out += std::format("  [{:3}] {:<28} {}   @0x{:X}\n", i, t.name,
                           t.animated() ? "animated" : "static  ", t.offset);
    }

    if (!events.empty()) {
        out += std::format("\nEvents ({})\n", events.size());
        for (const AnmEvent& e : events) {
            out += std::format("  {}", e.kind);
            if (e.frame >= 0) {
                out += std::format("  frame {}", e.frame);
                if (frameRate) out += std::format("  ({:.3f} s)", double(e.frame) / frameRate);
            }
            out += "\n";
            for (const auto& [k, v] : e.fields)
                out += std::format("      {:<12} {}\n", k, v);
        }
    }

    // A sample of the actual curve data, so the numbers are visible rather than
    // only described.
    out += "\nKey data (first animated track, first 8 frames)\n";
    const AnmTrack* sample = nullptr;
    for (const AnmTrack& t : tracks)
        if (t.animated()) { sample = &t; break; }
    if (!sample && !tracks.empty()) sample = &tracks.front();

    if (sample) {
        out += std::format("  track \"{}\"   keys at 0x{:X}, {} bytes each\n", sample->name,
                           sample->keyOffset, 56);
        out += "  frame  translation                rotation (x y z w)\n";
        for (std::size_t f = 0; f < sample->keys.size() && f < 8; ++f) {
            const AnmKey& k = sample->keys[f];
            out += std::format("  {:>5}  {:>8.3f} {:>8.3f} {:>8.3f}   "
                               "{:>7.4f} {:>7.4f} {:>7.4f} {:>7.4f}\n",
                               f, k.translation[0], k.translation[1], k.translation[2],
                               k.rotation[0], k.rotation[1], k.rotation[2], k.rotation[3]);
        }
        if (sample->keys.size() > 8)
            out += std::format("  ... {} more frames\n", sample->keys.size() - 8);
    }

    if (!script.empty()) {
        out += "\nEvent script, verbatim\n";
        constexpr std::size_t kMax = 4096;
        out += script.substr(0, kMax);
        if (script.size() > kMax)
            out += std::format("\n... truncated, {} more bytes (the Hex tab has all of it)\n",
                               script.size() - kMax);
        out += "\n";
    }
    return out;
}

}  // namespace gdarc
