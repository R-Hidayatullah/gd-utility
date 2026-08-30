#include "pfx.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

constexpr u32 kVersion = 101;
constexpr u32 kMaxString = 0x100000;

struct Cursor {
    std::span<const u8> d;
    std::size_t o{0};

    void need(std::size_t n) const
    {
        if (o + n > d.size())
            throw std::runtime_error(std::format("ran past the end of the file at 0x{:X}", o));
    }
    u32 u32v() { need(4); u32 v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
    std::int32_t i32v() { return static_cast<std::int32_t>(u32v()); }
    float f32v() { need(4); float v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
    std::string str()
    {
        const std::size_t at = o;
        const u32 n = u32v();
        if (n > kMaxString)
            throw std::runtime_error(
                std::format("implausible string length {} at 0x{:X}", n, at));
        need(n);
        std::string s(reinterpret_cast<const char*>(d.data() + o), n);
        o += n;
        return s;
    }
};

const std::string kEmpty;

PfxCurve read_curve(Cursor& c)
{
    PfxCurve cv;
    cv.offset = c.o;
    cv.domain = c.f32v();
    cv.range = c.f32v();
    const std::int32_t n = c.i32v();
    if (n < 0 || n > 100000)
        throw std::runtime_error(std::format("implausible curve point count {}", n));
    cv.points.reserve(std::size_t(n));
    for (std::int32_t i = 0; i < n; ++i) {
        PfxCurvePoint p;
        p.x = c.f32v();
        p.y = c.f32v();
        cv.points.push_back(p);
    }
    return cv;
}

// A one-line sparkline of a curve, so a page of 26 of them can be read at a
// glance rather than as 26 tables of numbers.
std::string sparkline(const PfxCurve& cv, int width = 40)
{
    if (cv.points.size() < 2) return {};
    static const char* kRamp = " .:-=+*#%@";
    float lo = 0, hi = 0;
    cv.bounds(lo, hi);
    if (!(hi > lo)) return {};

    const float x0 = cv.points.front().x;
    const float x1 = cv.points.back().x;
    if (!(x1 > x0)) return {};

    std::string out;
    out.reserve(std::size_t(width));
    for (int i = 0; i < width; ++i) {
        const float x = x0 + (x1 - x0) * (float(i) / float(width - 1));
        // Linear interpolation between the two points bracketing x, which is
        // what the curve is: a polyline the engine samples.
        float y = cv.points.front().y;
        for (std::size_t k = 1; k < cv.points.size(); ++k) {
            const PfxCurvePoint& a = cv.points[k - 1];
            const PfxCurvePoint& b = cv.points[k];
            if (x <= b.x || k + 1 == cv.points.size()) {
                const float t = (b.x > a.x) ? (x - a.x) / (b.x - a.x) : 0.0f;
                y = a.y + (b.y - a.y) * std::clamp(t, 0.0f, 1.0f);
                break;
            }
        }
        const float u = (y - lo) / (hi - lo);
        const int idx = std::clamp(int(u * 9.0f + 0.5f), 0, 9);
        out += kRamp[idx];
    }
    return out;
}

bool reference_like(const std::string& s)
{
    if (s.size() < 5 || s.size() > 260) return false;
    return s.find('/') != std::string::npos || s.find('\\') != std::string::npos;
}

std::string normalise(std::string s)
{
    for (char& c : s) if (c == '\\') c = '/';
    return s;
}

}  // namespace

void PfxCurve::bounds(float& minY, float& maxY) const
{
    minY = maxY = 0;
    if (points.empty()) return;
    minY = maxY = points.front().y;
    for (const PfxCurvePoint& p : points) {
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
}

const std::string& PfxEmitter::texture() const noexcept
{
    return strings.size() > 0 ? strings[0] : kEmpty;
}

const std::string& PfxEmitter::shader() const noexcept
{
    return strings.size() > 1 ? strings[1] : kEmpty;
}

std::size_t ParticleEffect::curve_count() const noexcept
{
    std::size_t n = 0;
    for (const PfxEmitter& e : emitters) n += e.curves.size();
    return n;
}

bool is_pfx(std::span<const u8> data)
{
    if (data.size() < 16) return false;
    u32 version;
    std::memcpy(&version, data.data(), 4);
    if (version != kVersion) return false;
    u32 nameLen;
    std::memcpy(&nameLen, data.data() + 4, 4);
    // The tag follows the name, so a plausible name length lands it exactly.
    if (nameLen > 256 || data.size() < 8 + nameLen + 4) return false;
    for (u32 i = 0; i < nameLen; ++i) {
        const u8 ch = data[8 + i];
        if (ch < 0x20 || ch > 0x7E) return false;
    }
    return std::memcmp(data.data() + 8 + nameLen, "PFX1", 4) == 0;
}

ParticleEffect parse_pfx(std::span<const u8> data)
{
    ParticleEffect fx;
    fx.size = data.size();

    Cursor c{data, 0};
    try {
        fx.version = c.u32v();
        if (fx.version != kVersion) {
            // BufferLoad logs "LOAD_EFFECT:Wrong Version or Incompatible File."
            fx.error = std::format("effect version {}, expected {}", fx.version, kVersion);
            return fx;
        }

        fx.sizesMatch = true;
        // There is no emitter count: BufferLoad reads emitters until the buffer
        // is used up, which is why a stray byte at the end would show as a
        // parse failure rather than as silent truncation.
        while (c.o < data.size()) {
            PfxEmitter e;
            e.offset = c.o;
            e.name = c.str();

            c.need(4);
            if (std::memcmp(data.data() + c.o, "PFX1", 4) != 0)
                throw std::runtime_error(
                    std::format("expected \"PFX1\" at 0x{:X} for emitter \"{}\"", c.o,
                                e.name));
            c.o += 4;
            e.unknown0 = c.u32v();
            e.payloadSize = c.u32v();
            const std::size_t payloadStart = c.o;

            for (std::int32_t n = c.i32v(); n > 0; --n) e.strings.push_back(c.str());
            for (std::int32_t n = c.i32v(); n > 0; --n) e.bools.push_back(c.u32v() != 0);
            for (std::int32_t n = c.i32v(); n > 0; --n) e.ints.push_back(c.i32v());
            for (std::int32_t n = c.i32v(); n > 0; --n) e.floats.push_back(c.f32v());
            for (std::int32_t n = c.i32v(); n > 0; --n) e.curves.push_back(read_curve(c));

            e.payloadSizeMatches = (c.o - payloadStart) == e.payloadSize;
            if (!e.payloadSizeMatches) fx.sizesMatch = false;
            e.length = c.o - e.offset;
            fx.emitters.push_back(std::move(e));

            if (fx.emitters.size() > 4096)
                throw std::runtime_error("more than 4096 emitters -- refusing to continue");
        }

        fx.tiled = (c.o == data.size());
        fx.valid = true;
    } catch (const std::exception& e) {
        fx.error = e.what();
        return fx;
    }

    for (const PfxEmitter& e : fx.emitters)
        for (const std::string& s : e.strings)
            if (reference_like(s)) {
                const std::string n = normalise(s);
                if (std::find(fx.references.begin(), fx.references.end(), n) ==
                    fx.references.end())
                    fx.references.push_back(n);
            }
    return fx;
}

std::string ParticleEffect::summary() const
{
    if (!valid) return std::format("*** particle effect parse failed: {} ***\n", error);

    std::string out;
    out += std::format(
        "Particle effect, version {}\n\n"
        "  +0x00 uint32  version   {}\n"
        "  +0x04           the first emitter\n\n"
        "There is no file magic: the version is the first field, and each\n"
        "emitter's \"PFX1\" tag sits after its name rather than at the start of\n"
        "the file. BufferLoad reads emitters until the buffer is used up, so\n"
        "there is no emitter count either.\n\n",
        version, version);

    out += std::format("emitters     : {}\ncurves       : {}\n\n", emitters.size(),
                       curve_count());

    out += std::format("file size    : 0x{:X}   {}\n", size,
                       tiled ? "emitters account for the file exactly"
                             : "*** emitters do not account for the file ***");
    out += std::format("payload sizes: {}\n\n",
                       sizesMatch
                           ? "every emitter's declared size matched the walk"
                           : "*** at least one declared size did not match ***");

    out += "Emitter record:\n"
           "  string  name\n"
           "  char[4] \"PFX1\"\n"
           "  uint32  unknown        zero on every shipped emitter\n"
           "  uint32  payloadSize    bytes from here to the end of this emitter.\n"
           "                         InternalBinaryRead steps over it without\n"
           "                         reading it, so it is written by the toolchain\n"
           "                         and consulted by nobody -- which makes it an\n"
           "                         independent check on the record walk.\n"
           "  int32 n ; n x string   property bag, read back by EmitterData::GetString\n"
           "  int32 n ; n x uint32   ... GetBoolean\n"
           "  int32 n ; n x int32    ... GetInteger\n"
           "  int32 n ; n x float    ... GetFloat\n"
           "  int32 n ; n x curve    ... GetCurve\n\n"
           "  curve: float domain, float range, int32 pointCount,\n"
           "         pointCount x { float x, float y }\n\n";

    if (!references.empty()) {
        out += std::format("references ({}):\n", references.size());
        for (const std::string& r : references) out += "  " + r + "\n";
        out += "\n";
    }

    out += "Property indices: string 0 is the texture and string 1 the shader,\n"
           "both pinned by EmitterData::SetTextureName and GetShaderName. The\n"
           "remaining indices are reported by number: the engine reads them\n"
           "positionally and nothing in the file names them.\n\n"
           "Layout recovered from Engine.dll: GAME::EffectData::BufferLoad,\n"
           "GAME::EmitterData::InternalBinaryRead and GAME::CurveData::BinaryRead.\n"
           "See docs/PFX.md.\n";
    return out;
}

std::string ParticleEffect::outline() const
{
    if (!valid) return std::format("*** particle effect parse failed: {} ***\n", error);

    std::string out;
    out += std::format("Particle effect  version {}   {} emitter{}, {} curves\n", version,
                       emitters.size(), emitters.size() == 1 ? "" : "s", curve_count());

    for (std::size_t i = 0; i < emitters.size(); ++i) {
        const PfxEmitter& e = emitters[i];
        out += std::format("\nEmitter {}  \"{}\"   @0x{:X} +{} bytes\n", i, e.name,
                           e.offset, e.length);
        out += std::format("   payloadSize   {}   {}\n", e.payloadSize,
                           e.payloadSizeMatches ? "matches the walk"
                                                : "*** does NOT match the walk ***");
        if (e.unknown0) out += std::format("   unknown       {}   <- normally zero\n",
                                           e.unknown0);

        for (std::size_t k = 0; k < e.strings.size(); ++k) {
            const char* role = k == 0 ? "texture" : k == 1 ? "shader" : "unknown";
            out += std::format("   string[{}]  {:<8} \"{}\"\n", k, role, e.strings[k]);
        }

        if (!e.bools.empty()) {
            out += "   booleans   ";
            for (std::size_t k = 0; k < e.bools.size(); ++k)
                out += std::format("{}{}", k ? " " : "", e.bools[k] ? 1 : 0);
            out += "   <- indices, meanings unknown\n";
        }
        if (!e.ints.empty()) {
            out += "   integers   ";
            for (std::size_t k = 0; k < e.ints.size(); ++k)
                out += std::format("{}{}", k ? ", " : "", e.ints[k]);
            out += "   <- indices, meanings unknown\n";
        }
        if (!e.floats.empty()) {
            out += "   floats     ";
            for (std::size_t k = 0; k < e.floats.size(); ++k)
                out += std::format("{}{:g}", k ? ", " : "", e.floats[k]);
            out += "   <- indices, meanings unknown\n";
        }

        if (!e.curves.empty()) {
            out += std::format("   curves ({})   index, domain, range, points, shape\n",
                               e.curves.size());
            for (std::size_t k = 0; k < e.curves.size(); ++k) {
                const PfxCurve& cv = e.curves[k];
                float lo = 0, hi = 0;
                cv.bounds(lo, hi);
                out += std::format("      [{:2}] dom {:>10g}  rng {:>10g}  {:>3} pts  "
                                   "y {:g}..{:g}  @0x{:X}\n", k, cv.domain, cv.range,
                                   cv.points.size(), lo, hi, cv.offset);
                const std::string spark = sparkline(cv);
                if (!spark.empty()) out += std::format("           |{}|\n", spark);
                if (cv.points.size() <= 6) {
                    out += "           ";
                    for (const PfxCurvePoint& p : cv.points)
                        out += std::format("({:g}, {:g}) ", p.x, p.y);
                    out += "\n";
                }
            }
        }
    }
    return out;
}

}  // namespace gdarc
