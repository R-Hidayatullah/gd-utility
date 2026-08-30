// Decoder for Grim Dawn .fnt compiled fonts.
//
// Two magics, and the census was right that they are two different formats --
// but they are two different *kinds of font*, which is what the header layout
// alone could not say:
//
//   FNTX v2   285 files. A prebaked atlas font: per-style glyph metrics and
//             kerning tables, followed by a DXT5 texture atlas holding the
//             rendered glyphs.
//   FNTD v1   135 files. A 28 byte wrapper around an **embedded TrueType
//             file** -- 75 are a bare `sfnt` and 60 are a `ttcf` collection.
//             The engine rasterises these through GDI at runtime rather than
//             from an atlas, which is what GraphicsFont2's TextOutW /
//             GetCharABCWidthsW path is for.
//
// Read out of Engine.dll's GAME::GraphicsFont2::Initialize (RVA 000B16B0) and
// the accessors that consume what it builds: GetMetric, GetKerningAmount and
// GetLineHeight. See docs/FNT.md.
//
// The check: the style, metric and kerning records must leave exactly enough
// bytes for a DXT5 surface of the dimensions the header declares. They do, on
// all 285 FNTX files -- 348,956 glyph metrics and 811,783 kerning pairs.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "texture.hpp"

namespace gdarc {

// One glyph. 28 bytes on disk; the field roles come from the runtime glyph
// builder, which constructs the same record from GDI's ABC widths and the
// rasterised bitmap's bounding box.
struct FntGlyph {
    std::uint16_t code{0};        // UTF-16 code unit; the metric map's key
    std::int16_t bearingX{0};     // ABC.abcA -- left side bearing
    std::int16_t advanceRest{0};  // ABC.abcB + ABC.abcC -- the rest of the advance
    std::uint16_t width{0};       // glyph box in the atlas, pixels
    std::uint16_t height{0};
    std::int16_t offsetY{0};      // top of the glyph within the line
    float u0{0}, v0{0}, u1{0}, v1{0};   // atlas texture coordinates

    // What the renderer advances the pen by. The builder splits a GDI advance
    // as abcA + (abcB + abcC) with the glyph box between them.
    [[nodiscard]] int advance() const noexcept
    {
        return int(bearingX) + int(width) + int(advanceRest);
    }
};

struct FntKerning {
    std::uint16_t first{0}, second{0};
    std::int32_t amount{0};
    std::size_t offset{0};
};

// One (size, style flag) pair. GraphicsFont2::GetStyle looks these up by a key
// of (size << 16) | flag.
struct FntStyle {
    std::uint32_t size{0};        // point size; GetLineHeight divides by this
    std::uint32_t flags{0};       // FontStyleFlag: 0, 1 and 2 appear
    std::uint32_t unknown08{0};   // 13..26, tracks the size -- not confirmed
    std::uint32_t lineHeight{0};  // GetLineHeight scales this by size
    std::uint32_t unknown18{0};   // read as a u32; the engine keeps only its low
                                  // half, and it is zero on every shipped style
    std::size_t offset{0};
    std::vector<FntGlyph> glyphs;
    std::vector<FntKerning> kerning;
};

enum class FontKind { Unknown, Atlas, TrueType };

struct Font {
    bool valid{false};
    std::string error;

    FontKind kind{FontKind::Unknown};
    std::string magic;
    std::uint32_t version{0};

    // --- FNTX ---
    std::uint32_t atlasWidth{0}, atlasHeight{0};
    std::uint32_t textureFormat{0};   // the engine's own code; 5 is DXT5
    std::uint32_t texelCount{0};      // header +0x14; equals width * height
    std::uint32_t unknown1C{0};       // zero on every shipped file
    std::vector<FntStyle> styles;
    std::size_t atlasOffset{0};
    std::size_t atlasBytes{0};
    Image atlas;                      // decoded, when the format is understood
    std::string atlasError;

    // --- FNTD ---
    std::uint32_t fntdFields[5]{};    // header +0x08 .. +0x1B; small, meaning unknown
    std::size_t payloadOffset{0};     // where the embedded TrueType starts
    std::string payloadKind;          // "TrueType (sfnt)", "TrueType collection", ...

    std::size_t size{0};
    bool tiled{false};                // records left exactly the atlas behind

    [[nodiscard]] std::size_t glyph_count() const noexcept;
    [[nodiscard]] std::size_t kerning_count() const noexcept;

    [[nodiscard]] std::string outline() const;   // styles and the glyph tables
    [[nodiscard]] std::string summary() const;   // header fields and the checks
};

[[nodiscard]] Font parse_fnt(std::span<const std::uint8_t> data);

// The engine's texture format code -> a readable name.
[[nodiscard]] std::string_view fnt_format_name(std::uint32_t code);

}  // namespace gdarc
