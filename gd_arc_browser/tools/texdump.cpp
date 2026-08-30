// Decodes a .tex (or .dds) to a 32-bit BMP so the decoder can be checked
// against a real image viewer.
//
//   texdump <in.tex> <out.bmp>

#include "texture.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace gdarc;

namespace {

bool write_bmp(const char* path, const Image& img)
{
    // BITMAPV4HEADER so the alpha channel is actually honoured by viewers.
    const std::uint32_t pixBytes = std::uint32_t(img.width) * img.height * 4;
    const std::uint32_t dibSize = 108;
    const std::uint32_t offBits = 14 + dibSize;

    std::vector<std::uint8_t> out;
    auto put16 = [&](std::uint16_t v) { out.push_back(v & 0xFF); out.push_back(v >> 8); };
    auto put32 = [&](std::uint32_t v) {
        out.push_back(v & 0xFF); out.push_back((v >> 8) & 0xFF);
        out.push_back((v >> 16) & 0xFF); out.push_back((v >> 24) & 0xFF);
    };

    out.push_back('B'); out.push_back('M');
    put32(offBits + pixBytes);
    put16(0); put16(0);
    put32(offBits);

    put32(dibSize);
    put32(std::uint32_t(img.width));
    put32(std::uint32_t(-img.height));      // negative = top-down
    put16(1); put16(32);
    put32(3);                               // BI_BITFIELDS
    put32(pixBytes);
    put32(2835); put32(2835);
    put32(0); put32(0);
    put32(0x00FF0000); put32(0x0000FF00); put32(0x000000FF); put32(0xFF000000);
    put32(0x57696E20);                      // "Win " colour space
    for (int i = 0; i < 12; ++i) put32(0);  // endpoints
    put32(0); put32(0); put32(0);           // gamma

    std::FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fwrite(out.data(), 1, out.size(), f);
    std::fwrite(img.pixels.data(), 1, pixBytes, f);
    std::fclose(f);
    return true;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 3) { std::puts("usage: texdump <in.tex> <out.bmp>"); return 2; }

    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) { std::puts("cannot open input"); return 1; }
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<std::uint8_t> data(std::size_t(n < 0 ? 0 : n));
    if (!data.empty()) {
        if (std::fread(data.data(), 1, data.size(), f) != data.size()) {
            std::fclose(f);
            std::puts("short read");
            return 1;
        }
    }
    std::fclose(f);

    std::string err;
    const Image img = decode_texture(data, err);
    if (!img.valid()) {
        std::printf("decode failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("%s  %dx%d  format=%s  mips=%d  alpha=%s\n", argv[1], img.width, img.height,
                img.format.c_str(), img.mipCount, img.hasAlpha ? "yes" : "no");

    // Quick sanity signal: a wrong channel order or stride usually shows up as
    // a degenerate histogram, so report the mean of each channel.
    unsigned long long sa = 0, sr = 0, sg = 0, sb = 0;
    for (std::uint32_t p : img.pixels) {
        sa += (p >> 24) & 0xFF; sr += (p >> 16) & 0xFF;
        sg += (p >> 8) & 0xFF;  sb += p & 0xFF;
    }
    const std::size_t c = img.pixels.size();
    std::printf("  mean A=%llu R=%llu G=%llu B=%llu\n", sa / c, sr / c, sg / c, sb / c);

    if (!write_bmp(argv[2], img)) { std::puts("cannot write output"); return 1; }
    std::printf("  wrote %s\n", argv[2]);
    return 0;
}
