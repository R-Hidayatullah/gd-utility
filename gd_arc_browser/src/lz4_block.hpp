// LZ4 raw block decompressor.
//
// Grim Dawn stores each archive chunk as a bare LZ4 block -- no frame header,
// no magic, no checksum -- so the framed reference implementation cannot be
// used directly and this is the whole format:
//
//   token       : high nibble = literal length, low nibble = match length - 4
//   [ext lit]   : if literal nibble is 15, add 255-terminated bytes
//   literals    : copied verbatim
//   offset      : uint16 little endian, distance back into the output
//   [ext match] : if match nibble is 15, add 255-terminated bytes
//
// Matches may overlap the write cursor (offset < length), which is how LZ4
// encodes runs, so the copy has to be byte-at-a-time rather than memcpy.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace gdarc {

// Decompresses `src` into `dst`. Returns the number of bytes produced, or 0 if
// the stream is malformed. Every read and write is bounds-checked: archives are
// untrusted input and a corrupt length field must not run off either buffer.
inline std::size_t lz4_decompress_block(std::span<const std::uint8_t> src,
                                        std::span<std::uint8_t> dst) noexcept
{
    std::size_t s = 0;
    std::size_t d = 0;
    const std::size_t n = src.size();
    const std::size_t cap = dst.size();

    while (s < n) {
        const unsigned token = src[s++];

        // ---- literals ----
        std::size_t lit = token >> 4;
        if (lit == 15) {
            for (;;) {
                if (s >= n) return 0;
                const unsigned b = src[s++];
                lit += b;
                if (b != 255) break;
                if (lit > cap) return 0;          // runaway length
            }
        }
        if (lit > n - s || lit > cap - d) return 0;
        for (std::size_t i = 0; i < lit; ++i) dst[d + i] = src[s + i];
        s += lit;
        d += lit;

        // A block ends on a literal run: no match follows the last token.
        if (s >= n) break;

        // ---- match ----
        if (s + 2 > n) return 0;
        const std::size_t offset =
            static_cast<std::size_t>(src[s]) | (static_cast<std::size_t>(src[s + 1]) << 8);
        s += 2;
        if (offset == 0 || offset > d) return 0;  // would read before the output

        std::size_t match = token & 0x0F;
        if (match == 15) {
            for (;;) {
                if (s >= n) return 0;
                const unsigned b = src[s++];
                match += b;
                if (b != 255) break;
                if (match > cap) return 0;
            }
        }
        match += 4;                               // minimum match length
        if (match > cap - d) return 0;

        std::size_t p = d - offset;
        for (std::size_t i = 0; i < match; ++i) dst[d++] = dst[p++];
    }
    return d;
}

}  // namespace gdarc
