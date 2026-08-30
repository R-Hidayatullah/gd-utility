// Decoder for Grim Dawn .tex textures.
//
// TEX v2 is a 12 byte wrapper around a DDS:
//
//   +0  char[3] "TEX"   +3 u8 version (2)
//   +4  u32     mip bias / reduction level
//   +8  u32     payload size
//   +12 DDS     magic is "DDSR", not the usual "DDS " -- everything after the
//               magic is a stock 124 byte DDS header
//
// Across the 10,306 shipped textures the payload is one of:
//   RGB32 4420, DXT1 2412, DXT5 2387, DXT3 752, RGB24 335
//
// The DDS channel masks are all written as zero, so the uncompressed formats
// are identified by bit count alone and interpreted as D3D's BGRA/BGR order.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

// One decoded header field, kept so the viewer can show what was actually read
// rather than a prettified summary. `note` says what the value means, or says
// that it is not understood -- a field nobody has pinned down is labelled as
// such rather than given an invented meaning.
struct InfoRow {
    std::string label;
    std::string value;
    std::string note;
    std::size_t offset{static_cast<std::size_t>(-1)};   // -1 when not a file field
    int size{0};                                        // bytes, 0 when derived
};

struct Image {
    int width{0};
    int height{0};
    std::vector<std::uint32_t> pixels;   // 0xAARRGGBB, top-down
    std::string format;                  // "DXT5", "RGB32", ...
    int mipCount{0};
    bool hasAlpha{false};

    // --- container / DDS detail, for the information panel and the RE view ---
    int texVersion{0};                   // TEX wrapper version; 0 = bare DDS
    std::uint32_t mipBias{0};            // TEX +0x04
    std::uint32_t payloadSize{0};        // TEX +0x08
    std::size_t ddsOffset{0};            // where the DDS magic sits in the payload
    std::size_t dataOffset{0};           // where pixel data starts
    std::uint32_t fourcc{0};
    std::uint32_t pfFlags{0};
    std::uint32_t rgbBits{0};
    std::uint32_t maskR{0}, maskG{0}, maskB{0}, maskA{0};
    std::uint32_t ddsFlags{0}, pitchOrLinear{0}, caps{0}, caps2{0}, depth{0};
    bool compressed{false};              // block compressed rather than raw
    int blockBytes{0};                   // 8 for BC1, 16 for BC2/BC3, 0 raw
    std::size_t topMipBytes{0};          // bytes the top mip occupies

    std::vector<InfoRow> info;           // every field above, in file order

    [[nodiscard]] bool valid() const noexcept {
        return width > 0 && height > 0 && pixels.size() >= std::size_t(width) * height;
    }
};

// Decodes the top mip level of a .tex (or a bare .dds) payload.
// `error` receives a reason when decoding fails.
[[nodiscard]] Image decode_texture(std::span<const std::uint8_t> data, std::string& error);

// How a bare block-compressed surface is encoded. These are the three the
// engine's texture creation path takes, and the numbering is its own.
enum class BlockFormat { BC1 = 0, BC2 = 1, BC3 = 2 };

// Decodes a block-compressed surface that carries no DDS header of its own.
// A .fnt glyph atlas is exactly that: the bytes after the last style record
// are a raw DXT5 surface of the dimensions the font header declares.
[[nodiscard]] Image decode_block_surface(std::span<const std::uint8_t> data, int width,
                                         int height, BlockFormat format,
                                         std::string& error);

}  // namespace gdarc
