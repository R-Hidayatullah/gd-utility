#include "fnt.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;

struct Cursor {
    std::span<const u8> d;
    std::size_t o{0};

    void need(std::size_t n) const
    {
        if (o + n > d.size())
            throw std::runtime_error(std::format("ran past the end of the file at 0x{:X}", o));
    }
    u32 u32v() { need(4); u32 v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
    u16 u16v() { need(2); u16 v; std::memcpy(&v, d.data() + o, 2); o += 2; return v; }
    std::int16_t i16v() { return static_cast<std::int16_t>(u16v()); }
    std::int32_t i32v() { return static_cast<std::int32_t>(u32v()); }
    float f32v() { need(4); float v; std::memcpy(&v, d.data() + o, 4); o += 4; return v; }
};

// The five texture format codes GraphicsFont2::Initialize dispatches on. Codes
// 2 and 3 share a branch in the engine; both create the same kind of surface.
struct FormatInfo { const char* name; bool block; BlockFormat block_format; };

constexpr FormatInfo kFormats[]{
    {"(invalid)",            false, BlockFormat::BC1},   // 0 -- the loader refuses
    {"uncompressed, code 2", false, BlockFormat::BC1},   // 1 -> CreateTexture fmt 2
    {"DXT1",                 true,  BlockFormat::BC1},   // 2
    {"DXT1",                 true,  BlockFormat::BC1},   // 3 -- same branch as 2
    {"DXT3",                 true,  BlockFormat::BC2},   // 4
    {"DXT5",                 true,  BlockFormat::BC3},   // 5
    {"uncompressed, code 3", false, BlockFormat::BC1},   // 6 -> CreateTexture fmt 3
};

}  // namespace

std::string_view fnt_format_name(u32 code)
{
    if (code < std::size(kFormats)) return kFormats[code].name;
    return "unknown";
}

std::size_t Font::glyph_count() const noexcept
{
    std::size_t n = 0;
    for (const FntStyle& s : styles) n += s.glyphs.size();
    return n;
}

std::size_t Font::kerning_count() const noexcept
{
    std::size_t n = 0;
    for (const FntStyle& s : styles) n += s.kerning.size();
    return n;
}

Font parse_fnt(std::span<const u8> data)
{
    Font f;
    f.size = data.size();

    if (data.size() < 32) { f.error = "too short to be a font"; return f; }
    const bool isX = std::memcmp(data.data(), "FNTX", 4) == 0;
    const bool isD = std::memcmp(data.data(), "FNTD", 4) == 0;
    if (!isX && !isD) { f.error = "not an FNTX or FNTD file"; return f; }
    f.magic.assign(reinterpret_cast<const char*>(data.data()), 4);

    Cursor c{data, 4};
    try {
        f.version = c.u32v();

        if (isD) {
            // A 28 byte header, then a whole TrueType file. The engine hands
            // everything past +0x1C straight to the same loader it uses for a
            // font dropped on disk.
            if (f.version != 1)
                throw std::runtime_error(std::format("FNTD version {}, expected 1", f.version));
            f.kind = FontKind::TrueType;
            for (u32& v : f.fntdFields) v = c.u32v();
            f.payloadOffset = c.o;
            if (data.size() >= f.payloadOffset + 4) {
                const u8* p = data.data() + f.payloadOffset;
                if (std::memcmp(p, "ttcf", 4) == 0) f.payloadKind = "TrueType collection (ttcf)";
                else if (p[0] == 0 && p[1] == 1 && p[2] == 0 && p[3] == 0)
                    f.payloadKind = "TrueType (sfnt 1.0)";
                else if (std::memcmp(p, "OTTO", 4) == 0) f.payloadKind = "OpenType CFF (OTTO)";
                else if (std::memcmp(p, "true", 4) == 0) f.payloadKind = "TrueType (true)";
                else f.payloadKind = "unrecognised -- see the Hex tab";
            }
            f.tiled = f.payloadOffset <= data.size();
            f.valid = true;
            return f;
        }

        if (f.version != 2)
            throw std::runtime_error(std::format("FNTX version {}, expected 2", f.version));
        f.kind = FontKind::Atlas;
        f.atlasWidth = c.u32v();
        f.atlasHeight = c.u32v();
        f.textureFormat = c.u32v();
        f.texelCount = c.u32v();
        const u32 styleCount = c.u32v();
        f.unknown1C = c.u32v();

        if (styleCount > 4096)
            throw std::runtime_error(std::format("implausible style count {}", styleCount));

        for (u32 i = 0; i < styleCount; ++i) {
            FntStyle st;
            st.offset = c.o;
            st.size = c.u32v();
            st.flags = c.u32v();
            st.unknown08 = c.u32v();
            st.lineHeight = c.u32v();
            const u32 glyphCount = c.u32v();
            const u32 kernCount = c.u32v();
            // 28 bytes in total: Initialize reads this as a u32 and keeps
            // only the low half. Reading it as a u16 leaves the cursor two
            // bytes short and desynchronises every multi-style font.
            st.unknown18 = c.u32v();

            if (glyphCount > 200000 || kernCount > 2000000)
                throw std::runtime_error(
                    std::format("implausible glyph/kerning counts {} / {} at 0x{:X}",
                                glyphCount, kernCount, st.offset));

            st.glyphs.reserve(glyphCount);
            for (u32 g = 0; g < glyphCount; ++g) {
                FntGlyph gl;
                gl.code = c.u16v();
                gl.bearingX = c.i16v();
                gl.advanceRest = c.i16v();
                gl.width = c.u16v();
                gl.height = c.u16v();
                gl.offsetY = c.i16v();
                gl.u0 = c.f32v();
                gl.v0 = c.f32v();
                gl.u1 = c.f32v();
                gl.v1 = c.f32v();
                st.glyphs.push_back(gl);
            }
            st.kerning.reserve(kernCount);
            for (u32 k = 0; k < kernCount; ++k) {
                FntKerning kr;
                kr.offset = c.o;
                // GetKerningAmount looks the pair up by (first << 16) | second.
                const u32 key = c.u32v();
                kr.first = u16(key >> 16);
                kr.second = u16(key & 0xFFFF);
                kr.amount = c.i32v();
                st.kerning.push_back(kr);
            }
            f.styles.push_back(std::move(st));
        }

        f.atlasOffset = c.o;
        f.atlasBytes = data.size() - c.o;

        const FormatInfo* fi = f.textureFormat < std::size(kFormats)
                                   ? &kFormats[f.textureFormat] : nullptr;
        if (fi && fi->block) {
            const std::size_t blocks = std::size_t((f.atlasWidth + 3) / 4) *
                                       std::size_t((f.atlasHeight + 3) / 4);
            const std::size_t want = blocks * (fi->block_format == BlockFormat::BC1 ? 8 : 16);
            // This is the tiling check: the record walk has to leave exactly a
            // surface of the declared size behind, and nothing else.
            f.tiled = (f.atlasBytes == want);
            f.atlas = decode_block_surface(data.subspan(f.atlasOffset), int(f.atlasWidth),
                                           int(f.atlasHeight), fi->block_format,
                                           f.atlasError);
        } else {
            // An uncompressed atlas: the engine passes no size, so the bytes
            // per texel are implied. Report what the file actually holds rather
            // than assuming a depth.
            f.tiled = false;
            f.atlasError = std::format(
                "texture format {} is not block compressed; {} bytes over {} texels "
                "is {:.2f} bytes each, and the engine does not state the depth",
                f.textureFormat, f.atlasBytes, f.texelCount,
                f.texelCount ? double(f.atlasBytes) / f.texelCount : 0.0);
        }
        f.valid = true;
    } catch (const std::exception& e) {
        f.error = e.what();
        return f;
    }
    return f;
}

std::string Font::summary() const
{
    if (!valid) return std::format("*** font parse failed: {} ***\n", error);

    std::string out;
    if (kind == FontKind::TrueType) {
        out += std::format(
            "FNTD font, version {}\n\n"
            "  +0x00 char[4] magic      \"FNTD\"\n"
            "  +0x04 uint32  version    {}\n", version, version);
        for (int i = 0; i < 5; ++i)
            out += std::format("  +0x{:02X} uint32  unknown    {}\n", 8 + i * 4,
                               fntdFields[i]);
        out += std::format("  +0x1C           payload    {} bytes\n\n", size - payloadOffset);
        out += std::format(
            "This is a wrapper, not an atlas: everything past +0x1C is a whole\n"
            "font file, and the engine rasterises glyphs from it through GDI at\n"
            "runtime rather than reading a baked texture.\n\n"
            "payload      : {}\n"
            "payload size : {} bytes at 0x{:X}\n\n"
            "Extract the file and the payload opens in any font tool.\n",
            payloadKind.empty() ? "(unrecognised)" : payloadKind,
            size - payloadOffset, payloadOffset);
        return out;
    }

    out += std::format(
        "FNTX font, version {}\n\n"
        "  +0x00 char[4] magic          \"FNTX\"\n"
        "  +0x04 uint32  version        {}\n"
        "  +0x08 uint32  atlasWidth     {}\n"
        "  +0x0C uint32  atlasHeight    {}\n"
        "  +0x10 uint32  textureFormat  {}   {}\n"
        "  +0x14 uint32  texelCount     {}   {}\n"
        "  +0x18 uint32  styleCount     {}\n"
        "  +0x1C uint32  unknown        {}   {}\n\n",
        version, version, atlasWidth, atlasHeight, textureFormat,
        fnt_format_name(textureFormat), texelCount,
        texelCount == atlasWidth * atlasHeight ? "= width * height"
                                               : "*** does NOT equal width * height ***",
        styles.size(), unknown1C,
        unknown1C == 0 ? "zero on every shipped font" : "non-zero -- unexpected");

    out += std::format("styles       : {}\nglyphs       : {}\nkerning pairs: {}\n\n",
                       styles.size(), glyph_count(), kerning_count());

    out += std::format("atlas        : 0x{:X} .. 0x{:X}  ({} bytes)\n{}\n\n",
                       atlasOffset, size, atlasBytes,
                       tiled ? "               the records leave exactly a "
                               "surface of the declared size behind"
                             : "               *** the remaining bytes are not a "
                               "surface of the declared size ***");
    if (!atlasError.empty()) out += "atlas note   : " + atlasError + "\n\n";

    out += "Style records, 28 bytes each:\n"
           "  +0x00 uint32 size          the point size; GetLineHeight divides by it\n"
           "  +0x04 uint32 flags         FontStyleFlag; GetStyle keys on (size<<16)|flags\n"
           "  +0x08 uint32 unknown       13..26 across the shipped fonts, and it tracks\n"
           "                             the point size -- consistent with an ascent or a\n"
           "                             baseline, but nothing confirms which\n"
           "  +0x0C uint32 lineHeight    GetLineHeight scales this by size\n"
           "  +0x10 uint32 glyphCount\n"
           "  +0x14 uint32 kerningCount\n"
           "  +0x18 uint16 unknown       zero on every shipped style\n\n"
           "Glyph metrics, 28 bytes each:\n"
           "  +0x00 uint16 code          UTF-16 code unit; the metric map's key\n"
           "  +0x02 int16  bearingX      GDI ABC.abcA\n"
           "  +0x04 int16  advanceRest   GDI ABC.abcB + abcC\n"
           "  +0x06 uint16 width         glyph box in the atlas\n"
           "  +0x08 uint16 height\n"
           "  +0x0A int16  offsetY       top of the glyph within the line\n"
           "  +0x0C float  u0, v0, u1, v1  atlas texture coordinates\n\n"
           "Kerning pairs, 8 bytes each:\n"
           "  +0x00 uint32 key           (first << 16) | second\n"
           "  +0x04 int32  amount\n\n"
           "Layout recovered from Engine.dll: GAME::GraphicsFont2::Initialize and\n"
           "the GetMetric / GetKerningAmount / GetLineHeight accessors that read\n"
           "what it builds. See docs/FNT.md.\n";
    return out;
}

std::string Font::outline() const
{
    if (!valid) return std::format("*** font parse failed: {} ***\n", error);

    if (kind == FontKind::TrueType) {
        return std::format(
            "FNTD font  version {}\n\n"
            "A 28 byte header wrapping a complete font file.\n\n"
            "  payload      {}\n"
            "  offset       0x{:X}\n"
            "  size         {} bytes\n\n"
            "There are no glyph metrics or atlas to show: the engine hands this\n"
            "payload to GDI and rasterises glyphs on demand. File > Extract\n"
            "selected writes the .fnt; the bytes from 0x{:X} are the font itself.\n",
            version, payloadKind.empty() ? "(unrecognised)" : payloadKind,
            payloadOffset, size - payloadOffset, payloadOffset);
    }

    std::string out;
    out += std::format("FNTX font  version {}   atlas {}x{} {}   {} styles\n", version,
                       atlasWidth, atlasHeight, fnt_format_name(textureFormat),
                       styles.size());
    out += std::format("{} glyphs, {} kerning pairs\n", glyph_count(), kerning_count());

    for (std::size_t i = 0; i < styles.size(); ++i) {
        const FntStyle& s = styles[i];
        out += std::format("\nStyle {}   size {}  flags {}  lineHeight {}  "
                           "unknown@0x08 {}   @0x{:X}\n", i, s.size, s.flags,
                           s.lineHeight, s.unknown08, s.offset);
        out += std::format("   {} glyphs, {} kerning pairs\n", s.glyphs.size(),
                           s.kerning.size());

        // The character coverage, as ranges rather than 300 individual codes.
        std::vector<u32> codes;
        codes.reserve(s.glyphs.size());
        for (const FntGlyph& g : s.glyphs) codes.push_back(g.code);
        std::sort(codes.begin(), codes.end());
        codes.erase(std::unique(codes.begin(), codes.end()), codes.end());
        out += "   coverage: ";
        std::size_t shown = 0;
        for (std::size_t k = 0; k < codes.size() && shown < 24;) {
            std::size_t j = k;
            while (j + 1 < codes.size() && codes[j + 1] == codes[j] + 1) ++j;
            if (j > k) out += std::format("U+{:04X}-U+{:04X} ", codes[k], codes[j]);
            else out += std::format("U+{:04X} ", codes[k]);
            ++shown;
            k = j + 1;
        }
        if (shown >= 24) out += "...";
        out += "\n";

        // A sample of the metrics, printable ASCII first so it reads.
        out += "   code   char  bearing  advRest  w x h   offY   u0,v0 .. u1,v1\n";
        std::size_t printed = 0;
        for (const FntGlyph& g : s.glyphs) {
            if (printed >= 20) break;
            if (g.code < 0x20 || g.code > 0x7E) continue;
            out += std::format("   U+{:04X}  '{}'   {:>6}   {:>6}   {}x{}   {:>4}   "
                               "{:.4f},{:.4f} .. {:.4f},{:.4f}\n",
                               g.code, char(g.code), g.bearingX, g.advanceRest, g.width,
                               g.height, g.offsetY, g.u0, g.v0, g.u1, g.v1);
            ++printed;
        }
        if (s.glyphs.size() > printed)
            out += std::format("   ... {} more glyphs\n", s.glyphs.size() - printed);

        if (!s.kerning.empty()) {
            out += "   kerning sample:\n";
            for (std::size_t k = 0; k < s.kerning.size() && k < 8; ++k) {
                const FntKerning& kr = s.kerning[k];
                out += std::format("      U+{:04X} U+{:04X}  {:>4}   @0x{:X}\n", kr.first,
                                   kr.second, kr.amount, kr.offset);
            }
            if (s.kerning.size() > 8)
                out += std::format("      ... {} more pairs\n", s.kerning.size() - 8);
        }
    }
    return out;
}

}  // namespace gdarc
