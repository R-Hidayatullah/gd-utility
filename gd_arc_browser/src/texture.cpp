#include "texture.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

constexpr u32 DDPF_ALPHAPIXELS = 0x00000001;
constexpr u32 DDPF_FOURCC      = 0x00000004;
constexpr u32 DDPF_RGB         = 0x00000040;
constexpr u32 DDPF_LUMINANCE   = 0x00020000;

u32 rd32(const u8* p) noexcept
{
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

constexpr u32 argb(u8 a, u8 r, u8 g, u8 b) noexcept
{
    return (u32(a) << 24) | (u32(r) << 16) | (u32(g) << 8) | u32(b);
}

// ---------------------------------------------------------------------------
// DXT / BC block decoding
// ---------------------------------------------------------------------------

// Expands a 5:6:5 colour and builds the 4 entry palette shared by BC1/2/3.
// BC1 switches to a 3 colour + transparent palette when c0 <= c1; BC2 and BC3
// carry alpha separately and always use the 4 colour form.
void build_palette(const u8* block, u32 out[4], bool allowPunchThrough) noexcept
{
    const u32 c0 = u32(block[0]) | (u32(block[1]) << 8);
    const u32 c1 = u32(block[2]) | (u32(block[3]) << 8);

    auto expand = [](u32 c, u8& r, u8& g, u8& b) {
        const u32 r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
        r = u8((r5 << 3) | (r5 >> 2));
        g = u8((g6 << 2) | (g6 >> 4));
        b = u8((b5 << 3) | (b5 >> 2));
    };

    u8 r0, g0, b0, r1, g1, b1;
    expand(c0, r0, g0, b0);
    expand(c1, r1, g1, b1);

    out[0] = argb(255, r0, g0, b0);
    out[1] = argb(255, r1, g1, b1);

    if (!allowPunchThrough || c0 > c1) {
        out[2] = argb(255, u8((2 * r0 + r1) / 3), u8((2 * g0 + g1) / 3), u8((2 * b0 + b1) / 3));
        out[3] = argb(255, u8((r0 + 2 * r1) / 3), u8((g0 + 2 * g1) / 3), u8((b0 + 2 * b1) / 3));
    } else {
        out[2] = argb(255, u8((r0 + r1) / 2), u8((g0 + g1) / 2), u8((b0 + b1) / 2));
        out[3] = 0;                       // transparent black
    }
}

// Writes one decoded 4x4 block into the image, clipping at the edges so
// non-multiple-of-4 dimensions work.
template <typename Fn>
void emit_block(std::vector<u32>& out, int w, int h, int bx, int by, Fn&& texel)
{
    for (int y = 0; y < 4; ++y) {
        const int py = by + y;
        if (py >= h) break;
        for (int x = 0; x < 4; ++x) {
            const int px = bx + x;
            if (px >= w) continue;
            out[std::size_t(py) * w + px] = texel(x, y);
        }
    }
}

void decode_bc1(std::span<const u8> src, int w, int h, std::vector<u32>& out)
{
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    std::size_t off = 0;
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx, off += 8) {
            if (off + 8 > src.size()) return;
            const u8* blk = src.data() + off;
            u32 pal[4];
            build_palette(blk, pal, /*allowPunchThrough=*/true);
            const u32 bits = rd32(blk + 4);
            emit_block(out, w, h, bx * 4, by * 4, [&](int x, int y) {
                return pal[(bits >> (2 * (y * 4 + x))) & 3];
            });
        }
    }
}

void decode_bc2(std::span<const u8> src, int w, int h, std::vector<u32>& out)
{
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    std::size_t off = 0;
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx, off += 16) {
            if (off + 16 > src.size()) return;
            const u8* alpha = src.data() + off;
            const u8* blk = src.data() + off + 8;
            u32 pal[4];
            build_palette(blk, pal, /*allowPunchThrough=*/false);
            const u32 bits = rd32(blk + 4);
            emit_block(out, w, h, bx * 4, by * 4, [&](int x, int y) {
                const int i = y * 4 + x;
                // 4 bits of explicit alpha per texel, low nibble first
                const u8 a4 = (alpha[i / 2] >> ((i & 1) ? 4 : 0)) & 0x0F;
                const u32 c = pal[(bits >> (2 * i)) & 3];
                return (c & 0x00FFFFFFu) | (u32(a4 * 17) << 24);
            });
        }
    }
}

void decode_bc3(std::span<const u8> src, int w, int h, std::vector<u32>& out)
{
    const int bw = (w + 3) / 4, bh = (h + 3) / 4;
    std::size_t off = 0;
    for (int by = 0; by < bh; ++by) {
        for (int bx = 0; bx < bw; ++bx, off += 16) {
            if (off + 16 > src.size()) return;
            const u8* a = src.data() + off;
            const u8* blk = src.data() + off + 8;

            // 8 entry interpolated alpha palette
            u8 apal[8];
            apal[0] = a[0];
            apal[1] = a[1];
            if (a[0] > a[1]) {
                for (int i = 0; i < 6; ++i)
                    apal[2 + i] = u8(((6 - i) * a[0] + (1 + i) * a[1]) / 7);
            } else {
                for (int i = 0; i < 4; ++i)
                    apal[2 + i] = u8(((4 - i) * a[0] + (1 + i) * a[1]) / 5);
                apal[6] = 0;
                apal[7] = 255;
            }
            // 16 x 3-bit indices packed into 6 bytes
            std::uint64_t abits = 0;
            for (int i = 0; i < 6; ++i) abits |= std::uint64_t(a[2 + i]) << (8 * i);

            u32 pal[4];
            build_palette(blk, pal, /*allowPunchThrough=*/false);
            const u32 bits = rd32(blk + 4);

            emit_block(out, w, h, bx * 4, by * 4, [&](int x, int y) {
                const int i = y * 4 + x;
                const u32 c = pal[(bits >> (2 * i)) & 3];
                const u8 av = apal[(abits >> (3 * i)) & 7];
                return (c & 0x00FFFFFFu) | (u32(av) << 24);
            });
        }
    }
}

// ---------------------------------------------------------------------------
// uncompressed formats
// ---------------------------------------------------------------------------

void decode_raw(std::span<const u8> src, int w, int h, int bits, bool alpha,
                std::vector<u32>& out)
{
    const int bpp = bits / 8;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::size_t i = (std::size_t(y) * w + x) * bpp;
            if (i + bpp > src.size()) return;
            const u8* p = src.data() + i;
            u32 px;
            switch (bits) {
                case 32: px = argb(alpha ? p[3] : 255, p[2], p[1], p[0]); break;  // BGRA
                case 24: px = argb(255, p[2], p[1], p[0]); break;                 // BGR
                case 16: {
                    const u32 v = u32(p[0]) | (u32(p[1]) << 8);
                    const u32 r5 = (v >> 11) & 0x1F, g6 = (v >> 5) & 0x3F, b5 = v & 0x1F;
                    px = argb(255, u8((r5 << 3) | (r5 >> 2)),
                              u8((g6 << 2) | (g6 >> 4)), u8((b5 << 3) | (b5 >> 2)));
                    break;
                }
                case 8:  px = argb(255, p[0], p[0], p[0]); break;
                default: return;
            }
            out[std::size_t(y) * w + x] = px;
        }
    }
}

}  // namespace

Image decode_texture(std::span<const u8> data, std::string& error)
{
    Image img;
    error.clear();

    std::span<const u8> dds = data;

    auto row = [&](std::string label, std::string value, std::string note,
                   std::size_t off, int size) {
        img.info.push_back(InfoRow{std::move(label), std::move(value), std::move(note),
                                   off, size});
    };

    // Unwrap the TEX container if present.
    if (data.size() >= 12 && std::memcmp(data.data(), "TEX", 3) == 0) {
        img.texVersion = int(data[3]);
        img.mipBias = rd32(data.data() + 4);
        img.payloadSize = rd32(data.data() + 8);
        img.format = std::format("TEXv{} / ", img.texVersion);
        img.ddsOffset = 12;
        dds = data.subspan(12);

        row("magic", "\"TEX\"", "container tag", 0x00, 3);
        row("version", std::format("{}", img.texVersion), "TEX wrapper version", 0x03, 1);
        row("mipBias", std::format("{}", img.mipBias),
            "reduction level the engine may skip to", 0x04, 4);
        row("payloadSize", std::format("{} (0x{:X})", img.payloadSize, img.payloadSize),
            img.payloadSize + 12 == data.size()
                ? "bytes of DDS that follow -- accounts for the file"
                : "bytes of DDS that follow -- does NOT match the file size",
            0x08, 4);
    }

    // Crate writes "DDSR"; accept both that and a stock "DDS ".
    if (dds.size() < 128 || std::memcmp(dds.data(), "DDS", 3) != 0) {
        error = "payload is not a DDS image";
        return img;
    }

    const u8* h = dds.data() + 4;                 // 124 byte DDS_HEADER
    const u32 hdrSize = rd32(h + 0);
    if (hdrSize != 124) {
        error = std::format("unexpected DDS header size {}", hdrSize);
        return img;
    }

    const std::size_t base = img.ddsOffset;       // file offset of the DDS magic
    const int height = int(rd32(h + 8));
    const int width = int(rd32(h + 12));
    const u32 mips = rd32(h + 24);

    const u8* pf = h + 72;                        // DDS_PIXELFORMAT
    const u32 pfFlags = rd32(pf + 4);
    const u32 fourcc = rd32(pf + 8);
    const u32 rgbBits = rd32(pf + 12);

    img.ddsFlags = rd32(h + 4);
    img.pitchOrLinear = rd32(h + 16);
    img.depth = rd32(h + 20);
    img.pfFlags = pfFlags;
    img.fourcc = fourcc;
    img.rgbBits = rgbBits;
    img.maskR = rd32(pf + 16);
    img.maskG = rd32(pf + 20);
    img.maskB = rd32(pf + 24);
    img.maskA = rd32(pf + 28);
    img.caps = rd32(h + 104);
    img.caps2 = rd32(h + 108);
    img.dataOffset = base + 4 + hdrSize;

    {
        char cc[5]{};
        std::memcpy(cc, &fourcc, 4);
        for (char& c : cc) if (c && (c < 0x20 || c > 0x7E)) c = '.';
        row("DDS magic", std::string(reinterpret_cast<const char*>(dds.data()), 4),
            "Crate writes \"DDSR\"; a stock DDS writes \"DDS \"", base + 0, 4);
        row("dwSize", std::format("{}", hdrSize), "must be 124", base + 4, 4);
        row("dwFlags", std::format("0x{:08X}", img.ddsFlags), "DDSD_* validity bits",
            base + 8, 4);
        row("dwHeight", std::format("{}", height), "", base + 12, 4);
        row("dwWidth", std::format("{}", width), "", base + 16, 4);
        row("dwPitchOrLinearSize", std::format("{}", img.pitchOrLinear),
            "bytes per row, or total bytes of the top mip when compressed", base + 20, 4);
        row("dwDepth", std::format("{}", img.depth), "volume textures only", base + 24, 4);
        row("dwMipMapCount", std::format("{}", mips),
            mips == 0 ? "0 -- no mip chain declared, treated as 1" : "", base + 28, 4);
        row("ddspf.dwFlags", std::format("0x{:08X}", pfFlags),
            "DDPF_FOURCC 0x4, DDPF_RGB 0x40, DDPF_ALPHAPIXELS 0x1", base + 80, 4);
        row("ddspf.dwFourCC", (pfFlags & DDPF_FOURCC)
                ? std::format("'{}' (0x{:08X})", cc, fourcc)
                : std::format("0x{:08X}", fourcc),
            (pfFlags & DDPF_FOURCC) ? "block compression tag" : "unused for raw formats",
            base + 84, 4);
        row("ddspf.dwRGBBitCount", std::format("{}", rgbBits), "", base + 88, 4);
        row("ddspf.dwRBitMask", std::format("0x{:08X}", img.maskR),
            "every channel mask is written as zero, so the raw formats are "
            "identified by bit count alone and read in D3D's BGRA order",
            base + 92, 4);
        row("ddspf.dwGBitMask", std::format("0x{:08X}", img.maskG), "", base + 96, 4);
        row("ddspf.dwBBitMask", std::format("0x{:08X}", img.maskB), "", base + 100, 4);
        row("ddspf.dwABitMask", std::format("0x{:08X}", img.maskA), "", base + 104, 4);
        row("dwCaps", std::format("0x{:08X}", img.caps), "", base + 108, 4);
        row("dwCaps2", std::format("0x{:08X}", img.caps2), "", base + 112, 4);
        row("pixel data", std::format("@0x{:X}", img.dataOffset),
            "first byte of the top mip level", img.dataOffset, 0);
    }

    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        error = std::format("implausible dimensions {}x{}", width, height);
        return img;
    }

    img.width = width;
    img.height = height;
    img.mipCount = int(mips ? mips : 1);
    img.pixels.assign(std::size_t(width) * height, 0);

    const std::span<const u8> body = dds.subspan(4 + hdrSize);

    auto tag = [&](std::string_view s) { img.format += s; };

    if (pfFlags & DDPF_FOURCC) {
        char cc[5]{};
        std::memcpy(cc, &fourcc, 4);
        if (std::memcmp(cc, "DXT1", 4) == 0) {
            tag("DXT1");
            img.compressed = true;
            img.blockBytes = 8;
            decode_bc1(body, width, height, img.pixels);
        } else if (std::memcmp(cc, "DXT2", 4) == 0 || std::memcmp(cc, "DXT3", 4) == 0) {
            tag("DXT3");
            img.hasAlpha = true;
            img.compressed = true;
            img.blockBytes = 16;
            decode_bc2(body, width, height, img.pixels);
        } else if (std::memcmp(cc, "DXT4", 4) == 0 || std::memcmp(cc, "DXT5", 4) == 0) {
            tag("DXT5");
            img.hasAlpha = true;
            img.compressed = true;
            img.blockBytes = 16;
            decode_bc3(body, width, height, img.pixels);
        } else {
            error = std::format("unsupported FourCC '{}'", cc);
            img.pixels.clear();
            return img;
        }
    } else if (pfFlags & (DDPF_RGB | DDPF_LUMINANCE)) {
        img.hasAlpha = (pfFlags & DDPF_ALPHAPIXELS) != 0 || rgbBits == 32;
        tag(std::format("{}{}", (pfFlags & DDPF_LUMINANCE) ? "L" : "RGB", rgbBits));
        decode_raw(body, width, height, int(rgbBits), img.hasAlpha, img.pixels);
    } else {
        error = std::format("unsupported pixel format flags 0x{:X}", pfFlags);
        img.pixels.clear();
        return img;
    }

    // How many bytes the top mip occupies. That is what says whether the
    // declared payload accounts for a whole mip chain or only one level.
    img.topMipBytes = img.compressed
        ? std::size_t((width + 3) / 4) * std::size_t((height + 3) / 4)
              * std::size_t(img.blockBytes)
        : std::size_t(width) * std::size_t(height) * std::size_t(img.rgbBits / 8);

    return img;
}

Image decode_block_surface(std::span<const u8> data, int width, int height,
                           BlockFormat format, std::string& error)
{
    Image img;
    error.clear();
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        error = std::format("implausible dimensions {}x{}", width, height);
        return img;
    }

    const std::size_t blocks = std::size_t((width + 3) / 4) * std::size_t((height + 3) / 4);
    const int blockBytes = (format == BlockFormat::BC1) ? 8 : 16;
    const std::size_t need = blocks * std::size_t(blockBytes);
    if (data.size() < need) {
        error = std::format("surface is {} bytes, {}x{} needs {}", data.size(), width,
                            height, need);
        return img;
    }

    img.width = width;
    img.height = height;
    img.mipCount = 1;
    img.compressed = true;
    img.blockBytes = blockBytes;
    img.topMipBytes = need;
    img.pixels.assign(std::size_t(width) * height, 0);

    switch (format) {
        case BlockFormat::BC1:
            img.format = "DXT1";
            decode_bc1(data, width, height, img.pixels);
            break;
        case BlockFormat::BC2:
            img.format = "DXT3";
            img.hasAlpha = true;
            decode_bc2(data, width, height, img.pixels);
            break;
        case BlockFormat::BC3:
            img.format = "DXT5";
            img.hasAlpha = true;
            decode_bc3(data, width, height, img.pixels);
            break;
    }
    return img;
}

}  // namespace gdarc
