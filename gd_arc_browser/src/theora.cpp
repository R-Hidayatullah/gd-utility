// Theora (VP3.2) decoding.
//
// Written against the Theora I specification, Xiph.Org; the section numbers in
// the comments below refer to it. Only 4:2:0 chroma is handled, which is the
// only format VP3 produced and the one the game's video uses.
//
// Two conventions from the spec are kept literally, because departing from them
// makes every formula in here need a mental translation:
//
//   * Planes are stored bottom-up. Row 0 is the bottom row of the picture, and
//     a block's BX/BY name its lower-left corner. The flip to top-down happens
//     once, at the end, when the visible picture is cropped out.
//   * Blocks ("fragments") are numbered in coded order, which runs plane by
//     plane, super block by super block in raster order, and then along a
//     Hilbert curve inside each super block.
//
// The decode of one frame runs: frame header, coded block flags, macro block
// modes, motion vectors, block-level qi, DCT tokens, undo DC prediction,
// reconstruct, loop filter.

#include "video.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i16 = std::int16_t;

// Theora packs bits most-significant first within each byte (spec 2.2).
class BitReader {
public:
    explicit BitReader(std::span<const u8> d) : d_(d) {}

    [[nodiscard]] bool ok() const noexcept { return ok_; }

    u32 bit()
    {
        if (!ok_ || pos_ >= d_.size() * 8) { ok_ = false; return 0; }
        const u32 b = (d_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1u;
        ++pos_;
        return b;
    }

    // Reads `n` bits (n <= 32) as an unsigned integer.
    u32 bits(int n)
    {
        u32 v = 0;
        for (int i = 0; i < n; ++i) v = (v << 1) | bit();
        return v;
    }

    [[nodiscard]] std::size_t bits_left() const noexcept
    {
        return ok_ && pos_ < d_.size() * 8 ? d_.size() * 8 - pos_ : 0;
    }

private:
    std::span<const u8> d_;
    std::size_t pos_{0};
    bool ok_{true};
};

// ilog(n): one more than the index of the highest set bit. Gives the field
// widths used by the quant range tables (spec 1.1.4).
int ilog(int n)
{
    int r = 0;
    while (n > 0) { ++r; n >>= 1; }
    return r;
}

// Truncation to a signed 16-bit representation, which the spec calls for at
// several points in the transform and the DC prediction. Wrapping is the
// specified behaviour, not an overflow bug.
constexpr int trunc16(int v) noexcept { return int(i16(std::uint16_t(unsigned(v)))); }

// A DCT token Huffman table, stored as the binary tree the header codes it as.
struct HuffTree {
    struct Node {
        int child[2]{-1, -1};
        int token{-1};
    };
    std::vector<Node> nodes{1};

    // Reads the tree written at the current bit position (spec 6.4.4).
    bool read(BitReader& r, int node, int depth, int& leaves)
    {
        if (depth > 32 || leaves > 32 || !r.ok()) return false;
        if (r.bit()) {
            nodes[std::size_t(node)].token = int(r.bits(5));
            ++leaves;
            return r.ok();
        }
        for (int b = 0; b < 2; ++b) {
            nodes.push_back(Node{});
            const int child = int(nodes.size()) - 1;
            nodes[std::size_t(node)].child[b] = child;
            if (!read(r, child, depth + 1, leaves)) return false;
        }
        return true;
    }

    // Walks the tree one bit at a time; -1 means the stream went bad.
    [[nodiscard]] int decode(BitReader& r) const
    {
        int node = 0;
        for (int depth = 0; depth <= 32; ++depth) {
            const Node& n = nodes[std::size_t(node)];
            if (n.token >= 0) return n.token;
            const int next = n.child[r.bit()];
            if (next < 0 || !r.ok()) return -1;
            node = next;
        }
        return -1;
    }
};

// Minimum quantisation values, spec Table 6.18.
int qmin_for(int qti, int ci) noexcept
{
    if (qti == 0) return ci == 0 ? 16 : 8;
    return ci == 0 ? 32 : 16;
}

// Natural (row-major) coefficient index -> zig-zag index, spec Figure 2.8.
constexpr std::array<int, 64> kZigzag = {
     0,  1,  5,  6, 14, 15, 27, 28,
     2,  4,  7, 13, 16, 26, 29, 42,
     3,  8, 12, 17, 25, 30, 41, 43,
     9, 11, 18, 24, 31, 40, 44, 53,
    10, 19, 23, 32, 39, 45, 52, 54,
    20, 22, 33, 38, 46, 51, 55, 60,
    21, 34, 37, 47, 50, 56, 59, 61,
    35, 36, 48, 49, 57, 58, 62, 63,
};

// Hilbert order of the 16 blocks inside a super block, spec Figure 2.4, as
// (column, row) pairs with row 0 at the bottom.
constexpr int kBlockHilbert[16][2] = {
    {0, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 2}, {0, 3}, {1, 3}, {1, 2},
    {2, 2}, {2, 3}, {3, 3}, {3, 2}, {3, 1}, {2, 1}, {2, 0}, {3, 0},
};

// Hilbert order of the four macro blocks inside a super block, spec Figure 2.6.
constexpr int kMacroHilbert[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};

// Long-run Huffman codes, spec Table 7.7: {code length, start, extra bits}.
constexpr int kLongRun[7][3] = {
    {1, 1, 0}, {2, 2, 1}, {3, 4, 1}, {4, 6, 2}, {5, 10, 3}, {6, 18, 4}, {6, 34, 12},
};

// Short-run Huffman codes, spec Table 7.11.
constexpr int kShortRun[6][3] = {
    {1, 1, 1}, {2, 3, 1}, {3, 5, 1}, {4, 7, 2}, {5, 11, 2}, {5, 15, 4},
};

// Macro block mode alphabets for schemes 1..6, spec Table 7.19. Row mi, column
// (scheme - 1).
constexpr int kModeSchemes[8][6] = {
    {3, 3, 3, 3, 0, 0}, {4, 4, 2, 2, 3, 5}, {2, 0, 4, 0, 4, 3}, {0, 2, 0, 4, 2, 4},
    {1, 1, 1, 1, 1, 2}, {5, 5, 5, 5, 5, 1}, {6, 6, 6, 6, 6, 6}, {7, 7, 7, 7, 7, 7},
};

// Reference frame per coding mode, spec Table 7.46: 0 none, 1 previous, 2 golden.
constexpr int kModeRef[8] = {1, 0, 1, 1, 1, 2, 2, 1};

// DC predictor weights and divisor per availability mask (bit 0 left, 1 lower
// left, 2 lower, 3 lower right), spec Table 7.47.
constexpr int kPredWeights[16][5] = {
    {0, 0, 0, 0, 1},       {1, 0, 0, 0, 1},      {0, 1, 0, 0, 1},      {1, 0, 0, 0, 1},
    {0, 0, 1, 0, 1},       {1, 0, 1, 0, 2},      {0, 0, 1, 0, 1},      {29, -26, 29, 0, 32},
    {0, 0, 0, 1, 1},       {75, 0, 0, 53, 128},  {0, 1, 0, 1, 2},      {75, 0, 0, 53, 128},
    {0, 0, 1, 0, 1},       {75, 0, 0, 53, 128},  {0, 3, 10, 3, 16},    {29, -26, 29, 0, 32},
};

// 16-bit approximations of the sines and cosines used by the inverse DCT, spec
// Table 7.65. Each row of that table gives one value to a Ci and an Sj, which
// is why S3, S6 and S7 alias C5, C2 and C1.
constexpr int C1 = 64277, C2 = 60547, C3 = 54491, C4 = 46341;
constexpr int C5 = 36410, C6 = 25080, C7 = 12785;
constexpr int S3 = C5, S6 = C2, S7 = C1;

// Huffman table group per token index, spec Table 7.42.
int huff_group(int ti) noexcept
{
    if (ti == 0) return 0;
    if (ti < 6) return 1;
    if (ti < 15) return 2;
    if (ti < 28) return 3;
    return 4;
}

// The 1D inverse DCT, spec 7.9.3.1. The truncations are normative: a decoder
// that skips them drifts away from the encoder inside the prediction loop.
void idct_1d(const int* Y, int* X)
{
    int T[8];
    T[0] = (C4 * trunc16(Y[0] + Y[4])) >> 16;
    T[1] = (C4 * trunc16(Y[0] - Y[4])) >> 16;
    T[2] = ((C6 * Y[2]) >> 16) - ((S6 * Y[6]) >> 16);
    T[3] = ((S6 * Y[2]) >> 16) + ((C6 * Y[6]) >> 16);
    T[4] = ((C7 * Y[1]) >> 16) - ((S7 * Y[7]) >> 16);
    T[5] = ((C3 * Y[5]) >> 16) - ((S3 * Y[3]) >> 16);
    T[6] = ((S3 * Y[5]) >> 16) + ((C3 * Y[3]) >> 16);
    T[7] = ((S7 * Y[1]) >> 16) + ((C7 * Y[7]) >> 16);

    int R = T[4] + T[5];
    T[5] = (C4 * trunc16(T[4] - T[5])) >> 16;
    T[4] = R;

    R = T[7] + T[6];
    T[6] = (C4 * trunc16(T[7] - T[6])) >> 16;
    T[7] = R;

    R = T[0] + T[3];  T[3] = T[0] - T[3];  T[0] = R;
    R = T[1] + T[2];  T[2] = T[1] - T[2];  T[1] = R;
    R = T[6] + T[5];  T[5] = T[6] - T[5];  T[6] = R;

    X[0] = trunc16(T[0] + T[7]);
    X[1] = trunc16(T[1] + T[6]);
    X[2] = trunc16(T[2] + T[5]);
    X[3] = trunc16(T[3] + T[4]);
    X[4] = trunc16(T[3] - T[4]);
    X[5] = trunc16(T[2] - T[5]);
    X[6] = trunc16(T[1] - T[6]);
    X[7] = trunc16(T[0] - T[7]);
}

// The 2D inverse DCT, spec 7.9.3.2: rows first, then columns, then a divide by
// sixteen with ties going up.
void idct_2d(const int* dqc, int* res)
{
    int Y[8], X[8];
    for (int ri = 0; ri < 8; ++ri) {
        for (int ci = 0; ci < 8; ++ci) Y[ci] = dqc[ri * 8 + ci];
        idct_1d(Y, X);
        for (int ci = 0; ci < 8; ++ci) res[ri * 8 + ci] = X[ci];
    }
    for (int ci = 0; ci < 8; ++ci) {
        for (int ri = 0; ri < 8; ++ri) Y[ri] = res[ri * 8 + ci];
        idct_1d(Y, X);
        for (int ri = 0; ri < 8; ++ri) res[ri * 8 + ci] = (X[ri] + 8) >> 4;
    }
}

// The loop filter response, spec 7.10.
int lflim(int r, int l) noexcept
{
    if (r <= -2 * l) return 0;
    if (r <= -l) return -r - 2 * l;
    if (r < l) return r;
    if (r < 2 * l) return -r + 2 * l;
    return 0;
}

inline int clamp255(int v) noexcept { return v < 0 ? 0 : (v > 255 ? 255 : v); }

constexpr int kNumHuffTables = 80;
constexpr int kMaxBaseMatrices = 384;

// One colour plane: pixels stored bottom-up, plus its block geometry.
struct Plane {
    int width{0}, height{0};
    int hfrags{0}, vfrags{0};
    int hsbs{0}, vsbs{0};
    int fragStart{0};                    // first coded-order block index
    std::vector<u8> pixels;
};

}  // namespace

// ---------------------------------------------------------------------------

struct TheoraDecoder::Impl {
    TheoraInfo info{};
    YuvFrame frame{};

    // ---- setup header ----
    std::array<int, 64> lflims{};
    std::array<int, 64> acScale{};
    std::array<int, 64> dcScale{};
    int baseMatrixCount{0};
    std::vector<std::array<u8, 64>> baseMatrices;
    int qrCount[2][3]{};
    int qrSizes[2][3][64]{};
    int qrBmis[2][3][65]{};
    std::array<HuffTree, kNumHuffTables> huff{};
    // qmat[qti][pli][qi][ci], in natural order. Precomputed because the
    // reconstruction would otherwise rebuild one per block.
    std::vector<i16> qmat;

    // ---- geometry ----
    int mbCols{0}, mbRows{0}, mbCount{0};
    int fragCount{0}, lumaFragCount{0}, sbCount{0};
    Plane planes[3];
    std::vector<int> fragPlane, fragX, fragY, fragSb, fragMb;
    std::vector<int> fragOfRaster[3];       // raster index -> coded-order index
    std::vector<int> mbOfRaster;            // mby * mbCols + mbx -> coded order
    std::vector<int> mbRaster;              // coded order -> mby * mbCols + mbx
    std::vector<int> sbFragCount;

    // ---- per-frame ----
    std::vector<u8> bcoded;
    std::vector<i16> coeffs;                // fragCount * 64, zig-zag order
    std::vector<u8> ncoeffs, tis, qiis;
    std::vector<int> mvx, mvy;
    std::vector<u8> mbModes;
    int qis[3]{};
    int nqis{1};
    int ftype{0};

    // Reference frames, same layout as `planes`.
    std::vector<u8> prevRef[3], goldRef[3];

    bool ready{false};
    bool keyframe{false};
    bool started{false};

    bool read_ident(std::span<const u8> p, std::string& error);
    bool read_setup(std::span<const u8> p, std::string& error);
    bool read_quant_params(BitReader& r, std::string& error);
    void build_geometry();
    void build_quant_matrices();

    bool decode_frame(std::span<const u8> packet, std::string& error);
    bool read_frame_header(BitReader& r, std::string& error);
    bool read_coded_flags(BitReader& r, std::string& error);
    bool read_modes(BitReader& r, std::string& error);
    bool read_motion_vectors(BitReader& r, std::string& error);
    bool read_block_qis(BitReader& r, std::string& error);
    bool read_coefficients(BitReader& r, std::string& error);
    void undo_dc_prediction();
    void reconstruct();
    void loop_filter();
    void publish();

    // Run-length coded bit strings, spec 7.2.
    bool read_long_runs(BitReader& r, int n, std::vector<u8>& out);
    bool read_short_runs(BitReader& r, int n, std::vector<u8>& out);

    [[nodiscard]] const i16* quant(int qti, int pli, int qi) const
    {
        return qmat.data() + ((std::size_t(qti) * 3 + std::size_t(pli)) * 64 + std::size_t(qi)) * 64;
    }
};

// ------------------------------------------------------------- setup header

bool TheoraDecoder::Impl::read_ident(std::span<const u8> p, std::string& error)
{
    BitReader r(p.subspan(7));

    info.versionMajor = int(r.bits(8));
    info.versionMinor = int(r.bits(8));
    info.versionSub = int(r.bits(8));

    mbCols = int(r.bits(16));
    mbRows = int(r.bits(16));
    info.frameWidth = mbCols * 16;
    info.frameHeight = mbRows * 16;

    info.width = int(r.bits(24));
    info.height = int(r.bits(24));
    info.offsetX = int(r.bits(8));
    info.offsetY = int(r.bits(8));

    info.fpsNumerator = int(r.bits(32));
    info.fpsDenominator = int(r.bits(32));
    r.bits(24);                              // pixel aspect numerator
    r.bits(24);                              // pixel aspect denominator
    r.bits(8);                               // colour space
    r.bits(24);                              // nominal bitrate
    r.bits(6);                               // quality hint
    r.bits(5);                               // keyframe granule shift
    info.pixelFormat = int(r.bits(2));
    r.bits(3);                               // reserved

    if (!r.ok()) { error = "the identification header is truncated"; return false; }
    if (info.versionMajor != 3 || info.versionMinor != 2) {
        error = std::format("unsupported Theora bitstream version {}.{}.{}",
                            info.versionMajor, info.versionMinor, info.versionSub);
        return false;
    }
    if (info.width <= 0 || info.height <= 0 ||
        info.width > info.frameWidth || info.height > info.frameHeight) {
        error = "the identification header declares an impossible picture size";
        return false;
    }
    if (info.pixelFormat != 0) {
        error = std::format("only 4:2:0 chroma is supported, this stream is {}",
                            info.pixelFormat == 2 ? "4:2:2" : "4:4:4");
        return false;
    }
    if (info.fpsNumerator <= 0 || info.fpsDenominator <= 0) {
        error = "the identification header declares no frame rate";
        return false;
    }
    return true;
}

// Spec 6.4.2.
bool TheoraDecoder::Impl::read_quant_params(BitReader& r, std::string& error)
{
    int nbits = int(r.bits(4)) + 1;
    for (int qi = 0; qi < 64; ++qi) acScale[std::size_t(qi)] = int(r.bits(nbits));

    nbits = int(r.bits(4)) + 1;
    for (int qi = 0; qi < 64; ++qi) dcScale[std::size_t(qi)] = int(r.bits(nbits));

    baseMatrixCount = int(r.bits(9)) + 1;
    if (!r.ok() || baseMatrixCount > kMaxBaseMatrices) {
        error = "the setup header declares too many base matrices";
        return false;
    }
    baseMatrices.assign(std::size_t(baseMatrixCount), {});
    for (int bmi = 0; bmi < baseMatrixCount; ++bmi)
        for (int ci = 0; ci < 64; ++ci)
            baseMatrices[std::size_t(bmi)][std::size_t(ci)] = u8(r.bits(8));

    const int bmiBits = ilog(baseMatrixCount - 1);

    for (int qti = 0; qti < 2; ++qti) {
        for (int pli = 0; pli < 3; ++pli) {
            int newqr = 1;
            if (qti > 0 || pli > 0) newqr = int(r.bit());

            if (!newqr) {
                // Copy a previously defined set: either the same plane in the
                // previous quantisation type, or the most recent set.
                int rpqr = 0;
                if (qti > 0) rpqr = int(r.bit());
                const int qtj = rpqr ? qti - 1 : (3 * qti + pli - 1) / 3;
                const int plj = rpqr ? pli : (pli + 2) % 3;
                qrCount[qti][pli] = qrCount[qtj][plj];
                std::memcpy(qrSizes[qti][pli], qrSizes[qtj][plj], sizeof(qrSizes[0][0]));
                std::memcpy(qrBmis[qti][pli], qrBmis[qtj][plj], sizeof(qrBmis[0][0]));
                continue;
            }

            int qri = 0, qi = 0;
            qrBmis[qti][pli][0] = int(r.bits(bmiBits));
            if (qrBmis[qti][pli][0] >= baseMatrixCount) {
                error = "a quant range names a base matrix that does not exist";
                return false;
            }
            while (qi < 63) {
                if (qri >= 63) { error = "too many quant ranges"; return false; }
                qrSizes[qti][pli][qri] = int(r.bits(ilog(62 - qi))) + 1;
                qi += qrSizes[qti][pli][qri];
                ++qri;
                qrBmis[qti][pli][qri] = int(r.bits(bmiBits));
                if (!r.ok() || qrBmis[qti][pli][qri] >= baseMatrixCount) {
                    error = "a quant range names a base matrix that does not exist";
                    return false;
                }
            }
            if (qi != 63) { error = "the quant ranges do not cover 63 qi values"; return false; }
            qrCount[qti][pli] = qri;
        }
    }
    return r.ok();
}

bool TheoraDecoder::Impl::read_setup(std::span<const u8> p, std::string& error)
{
    BitReader r(p.subspan(7));

    // Loop filter limits, spec 6.4.1.
    const int lfBits = int(r.bits(3));
    for (int qi = 0; qi < 64; ++qi) lflims[std::size_t(qi)] = int(r.bits(lfBits));

    if (!read_quant_params(r, error)) return false;

    // 80 Huffman trees, spec 6.4.4.
    for (int hti = 0; hti < kNumHuffTables; ++hti) {
        huff[std::size_t(hti)] = HuffTree{};
        int leaves = 0;
        if (!huff[std::size_t(hti)].read(r, 0, 0, leaves) || leaves == 0) {
            error = std::format("Huffman table {} is malformed", hti);
            return false;
        }
    }
    if (!r.ok()) { error = "the setup header is truncated"; return false; }
    return true;
}

// Spec 6.4.3, evaluated once for every (qti, pli, qi) rather than per block.
void TheoraDecoder::Impl::build_quant_matrices()
{
    qmat.assign(std::size_t(2) * 3 * 64 * 64, 0);

    for (int qti = 0; qti < 2; ++qti) {
        for (int pli = 0; pli < 3; ++pli) {
            for (int qi = 0; qi < 64; ++qi) {
                // Find the quant range holding qi, and its end points.
                int qri = 0, qiStart = 0;
                while (qri < qrCount[qti][pli] - 1 &&
                       qiStart + qrSizes[qti][pli][qri] < qi) {
                    qiStart += qrSizes[qti][pli][qri];
                    ++qri;
                }
                const int size = qrSizes[qti][pli][qri];
                const int qiEnd = qiStart + size;
                const auto& bmA = baseMatrices[std::size_t(qrBmis[qti][pli][qri])];
                const auto& bmB = baseMatrices[std::size_t(qrBmis[qti][pli][qri + 1])];

                i16* out = qmat.data() +
                           ((std::size_t(qti) * 3 + std::size_t(pli)) * 64 + std::size_t(qi)) * 64;
                for (int ci = 0; ci < 64; ++ci) {
                    const int bm = (2 * (qiEnd - qi) * bmA[std::size_t(ci)] +
                                    2 * (qi - qiStart) * bmB[std::size_t(ci)] + size) /
                                   (2 * size);
                    const int scale = ci == 0 ? dcScale[std::size_t(qi)] : acScale[std::size_t(qi)];
                    const int v = std::max(qmin_for(qti, ci), std::min((scale * bm / 100) * 4, 4096));
                    out[ci] = i16(v);
                }
            }
        }
    }
}

// Numbers every block and macro block in coded order, and records the reverse
// maps the prediction and filter passes need.
void TheoraDecoder::Impl::build_geometry()
{
    planes[0].width = info.frameWidth;
    planes[0].height = info.frameHeight;
    planes[1].width = planes[2].width = info.frameWidth / 2;
    planes[1].height = planes[2].height = info.frameHeight / 2;

    for (Plane& p : planes) {
        p.hfrags = p.width / 8;
        p.vfrags = p.height / 8;
        p.hsbs = (p.hfrags + 3) / 4;
        p.vsbs = (p.vfrags + 3) / 4;
        p.pixels.assign(std::size_t(p.width) * std::size_t(p.height), 0);
    }

    fragPlane.clear(); fragX.clear(); fragY.clear(); fragSb.clear(); fragMb.clear();
    sbFragCount.clear();

    int sb = 0;
    for (int pli = 0; pli < 3; ++pli) {
        Plane& p = planes[pli];
        p.fragStart = int(fragPlane.size());
        fragOfRaster[pli].assign(std::size_t(p.hfrags) * std::size_t(p.vfrags), -1);

        for (int sby = 0; sby < p.vsbs; ++sby) {
            for (int sbx = 0; sbx < p.hsbs; ++sbx, ++sb) {
                int inThis = 0;
                for (const auto& h : kBlockHilbert) {
                    const int fx = sbx * 4 + h[0];
                    const int fy = sby * 4 + h[1];
                    if (fx >= p.hfrags || fy >= p.vfrags) continue;
                    const int bi = int(fragPlane.size());
                    fragPlane.push_back(pli);
                    fragX.push_back(fx);
                    fragY.push_back(fy);
                    fragSb.push_back(sb);
                    // 4:2:0: a luma block belongs to the macro block covering
                    // its 2x2 group, a chroma block to the co-located one.
                    fragMb.push_back(pli == 0 ? (fy / 2) * mbCols + (fx / 2) : fy * mbCols + fx);
                    fragOfRaster[pli][std::size_t(fy) * std::size_t(p.hfrags) + std::size_t(fx)] = bi;
                    ++inThis;
                }
                sbFragCount.push_back(inThis);
            }
        }
        if (pli == 0) lumaFragCount = int(fragPlane.size());
    }
    fragCount = int(fragPlane.size());
    sbCount = sb;

    // Macro blocks: super blocks of the luma plane in raster order, four macro
    // blocks each along a smaller Hilbert curve.
    mbCount = mbCols * mbRows;
    mbOfRaster.assign(std::size_t(mbCount), -1);
    mbRaster.assign(std::size_t(mbCount), 0);
    {
        const int hsbs = planes[0].hsbs, vsbs = planes[0].vsbs;
        int mbi = 0;
        for (int sby = 0; sby < vsbs; ++sby) {
            for (int sbx = 0; sbx < hsbs; ++sbx) {
                for (const auto& h : kMacroHilbert) {
                    const int mbx = sbx * 2 + h[0];
                    const int mby = sby * 2 + h[1];
                    if (mbx >= mbCols || mby >= mbRows) continue;
                    mbRaster[std::size_t(mbi)] = mby * mbCols + mbx;
                    mbOfRaster[std::size_t(mby) * std::size_t(mbCols) + std::size_t(mbx)] = mbi++;
                }
            }
        }
    }
    // fragMb was filled with raster macro block indices; convert to coded order.
    for (int& m : fragMb) m = mbOfRaster[std::size_t(m)];

    bcoded.assign(std::size_t(fragCount), 0);
    coeffs.assign(std::size_t(fragCount) * 64, 0);
    ncoeffs.assign(std::size_t(fragCount), 0);
    tis.assign(std::size_t(fragCount), 0);
    qiis.assign(std::size_t(fragCount), 0);
    mvx.assign(std::size_t(fragCount), 0);
    mvy.assign(std::size_t(fragCount), 0);
    mbModes.assign(std::size_t(mbCount), 0);

    for (int pli = 0; pli < 3; ++pli) {
        prevRef[pli].assign(planes[pli].pixels.size(), 128);
        goldRef[pli].assign(planes[pli].pixels.size(), 128);
    }
}

// ---------------------------------------------------------- run-length bits

bool TheoraDecoder::Impl::read_long_runs(BitReader& r, int n, std::vector<u8>& out)
{
    out.clear();
    if (n <= 0) return true;
    out.reserve(std::size_t(n));

    int bit = int(r.bit());
    while (int(out.size()) < n) {
        int code = 0;
        while (code < 6 && r.bit()) ++code;      // unary prefix, capped at six
        // b111111 is the seventh row rather than a sixth one-bit longer.
        const int row = (code == 6) ? 6 : code;
        const int len = kLongRun[row][1] + int(r.bits(kLongRun[row][2]));
        if (!r.ok() || len <= 0 || int(out.size()) + len > n) return false;
        out.insert(out.end(), std::size_t(len), u8(bit));
        if (int(out.size()) == n) break;
        // A maximal run does not imply the value flips, so a fresh bit is read.
        bit = (len == 4129) ? int(r.bit()) : 1 - bit;
    }
    return r.ok();
}

bool TheoraDecoder::Impl::read_short_runs(BitReader& r, int n, std::vector<u8>& out)
{
    out.clear();
    if (n <= 0) return true;
    out.reserve(std::size_t(n));

    int bit = int(r.bit());
    while (int(out.size()) < n) {
        int code = 0;
        while (code < 4 && r.bit()) ++code;
        // b11111 is the sixth row; b11110 the fifth.
        int row = code;
        if (code == 4) row = r.bit() ? 5 : 4;
        const int len = kShortRun[row][1] + int(r.bits(kShortRun[row][2]));
        if (!r.ok() || len <= 0 || int(out.size()) + len > n) return false;
        out.insert(out.end(), std::size_t(len), u8(bit));
        if (int(out.size()) == n) break;
        bit = 1 - bit;
    }
    return r.ok();
}

// --------------------------------------------------------------- frame data

bool TheoraDecoder::Impl::read_frame_header(BitReader& r, std::string& error)
{
    if (r.bit() != 0) { error = "not a data packet"; return false; }
    ftype = int(r.bit());
    qis[0] = int(r.bits(6));
    nqis = 1;
    if (r.bit()) {
        qis[1] = int(r.bits(6));
        nqis = 2;
        if (r.bit()) { qis[2] = int(r.bits(6)); nqis = 3; }
    }
    if (ftype == 0 && r.bits(3) != 0) {
        error = "an intra frame set the reserved header bits";
        return false;
    }
    return r.ok();
}

// Spec 7.3.
bool TheoraDecoder::Impl::read_coded_flags(BitReader& r, std::string& error)
{
    if (ftype == 0) {
        std::fill(bcoded.begin(), bcoded.end(), u8(1));
        return true;
    }

    std::vector<u8> partial, full, blocks;
    if (!read_long_runs(r, sbCount, partial)) {
        error = "the partially-coded super block flags did not decode";
        return false;
    }
    int fullCount = 0;
    for (u8 f : partial) if (!f) ++fullCount;
    if (!read_long_runs(r, fullCount, full)) {
        error = "the fully-coded super block flags did not decode";
        return false;
    }
    int partialBlocks = 0;
    for (int s = 0; s < sbCount; ++s)
        if (partial[std::size_t(s)]) partialBlocks += sbFragCount[std::size_t(s)];
    if (!read_short_runs(r, partialBlocks, blocks)) {
        error = "the per-block coded flags did not decode";
        return false;
    }

    std::vector<u8> sbFull(std::size_t(sbCount), 0);
    std::size_t fi = 0;
    for (int s = 0; s < sbCount; ++s)
        if (!partial[std::size_t(s)]) sbFull[std::size_t(s)] = full[fi++];

    std::size_t bit = 0;
    for (int bi = 0; bi < fragCount; ++bi) {
        const int s = fragSb[std::size_t(bi)];
        bcoded[std::size_t(bi)] = partial[std::size_t(s)] ? blocks[bit++] : sbFull[std::size_t(s)];
    }
    return true;
}

// Spec 7.4.
bool TheoraDecoder::Impl::read_modes(BitReader& r, std::string& error)
{
    if (ftype == 0) {
        std::fill(mbModes.begin(), mbModes.end(), u8(1));       // INTRA
        return true;
    }

    const int scheme = int(r.bits(3));
    int alphabet[8];
    if (scheme == 0) {
        for (int mode = 0; mode < 8; ++mode) alphabet[r.bits(3)] = mode;
    } else if (scheme != 7) {
        for (int mi = 0; mi < 8; ++mi) alphabet[mi] = kModeSchemes[mi][scheme - 1];
    }

    // Coded order, not raster: the mode codes appear in the order the macro
    // blocks are traversed, and reading them in the wrong order desynchronises
    // everything that follows.
    for (int mbi = 0; mbi < mbCount; ++mbi) {
        const int raster = mbRaster[std::size_t(mbi)];
        const int mbx = raster % mbCols, mby = raster / mbCols;

        // A macro block only carries a mode if one of its luma blocks is
        // coded; the rest are INTER_NOMV by definition.
        bool anyLuma = false;
        for (int k = 0; k < 4 && !anyLuma; ++k) {
            const int fx = mbx * 2 + (k & 1), fy = mby * 2 + (k >> 1);
            const int bi = fragOfRaster[0][std::size_t(fy) * std::size_t(planes[0].hfrags) +
                                           std::size_t(fx)];
            if (bi >= 0 && bcoded[std::size_t(bi)]) anyLuma = true;
        }
        if (!anyLuma) { mbModes[std::size_t(mbi)] = 0; continue; }

        if (scheme == 7) {
            mbModes[std::size_t(mbi)] = u8(r.bits(3));
        } else {
            int mi = 0;
            while (mi < 7 && r.bit()) ++mi;
            mbModes[std::size_t(mbi)] = u8(alphabet[mi]);
        }
    }
    if (!r.ok()) { error = "the macro block modes did not decode"; return false; }
    return true;
}

// Spec 7.5.
bool TheoraDecoder::Impl::read_motion_vectors(BitReader& r, std::string& error)
{
    std::fill(mvx.begin(), mvx.end(), 0);
    std::fill(mvy.begin(), mvy.end(), 0);
    if (ftype == 0) return true;

    const int mvMode = int(r.bit());

    // One motion vector component, spec 7.5.1.
    const auto readComponent = [&]() -> int {
        if (mvMode) {
            const int mag = int(r.bits(5));
            return r.bit() ? -mag : mag;
        }
        // Table 7.23. The first three bits pick a width: b000/b001/b010 are
        // complete codes for 0 and +/-1, b011 and b100 add only a sign bit for
        // +/-2 and +/-3, and b101, b110, b111 introduce ranges of 4, 8 and 16
        // wide, each carrying the offset from its base and then the sign.
        const int v = int(r.bits(3));
        switch (v) {
            case 0: return 0;
            case 1: return 1;
            case 2: return -1;
            case 3: return r.bit() ? -2 : 2;          // b0110 = 2, b0111 = -2
            case 4: return r.bit() ? -3 : 3;          // b1000 = 3, b1001 = -3
            default: break;
        }
        static constexpr int magBits[] = {2, 3, 4};   // for v = 5, 6, 7
        static constexpr int base[]    = {4, 8, 16};
        const int mag = base[v - 5] + int(r.bits(magBits[v - 5]));
        return r.bit() ? -mag : mag;
    };

    // Rounds a sum of four vectors to the nearest integer, ties away from zero.
    const auto avg4 = [](int s) { return s >= 0 ? (s + 2) / 4 : -((-s + 2) / 4); };

    int last1x = 0, last1y = 0, last2x = 0, last2y = 0;

    // Coded order, as for the modes above: LAST1 and LAST2 chain through the
    // macro blocks in the order they are traversed.
    for (int mbi = 0; mbi < mbCount; ++mbi) {
        {
            const int raster = mbRaster[std::size_t(mbi)];
            const int mbx = raster % mbCols, mby = raster / mbCols;
            const int mode = mbModes[std::size_t(mbi)];

            // Luma blocks in raster order: lower-left, lower-right, upper-left,
            // upper-right (spec 7.5.2).
            int luma[4];
            for (int k = 0; k < 4; ++k) {
                const int fx = mbx * 2 + (k & 1), fy = mby * 2 + (k >> 1);
                luma[k] = fragOfRaster[0][std::size_t(fy) * std::size_t(planes[0].hfrags) +
                                          std::size_t(fx)];
            }
            const int cb = fragOfRaster[1][std::size_t(mby) * std::size_t(planes[1].hfrags) +
                                           std::size_t(mbx)];
            const int cr = fragOfRaster[2][std::size_t(mby) * std::size_t(planes[2].hfrags) +
                                           std::size_t(mbx)];

            int mx = 0, my = 0;
            if (mode == 7) {                                   // INTER_MV_FOUR
                int sx = 0, sy = 0;
                for (int k = 0; k < 4; ++k) {
                    const int bi = luma[k];
                    if (bi >= 0 && bcoded[std::size_t(bi)]) {
                        mx = readComponent();
                        my = readComponent();
                    } else {
                        mx = my = 0;
                    }
                    if (bi >= 0) { mvx[std::size_t(bi)] = mx; mvy[std::size_t(bi)] = my; }
                    sx += mx;
                    sy += my;
                }
                const int cx = avg4(sx), cy = avg4(sy);
                if (cb >= 0) { mvx[std::size_t(cb)] = cx; mvy[std::size_t(cb)] = cy; }
                if (cr >= 0) { mvx[std::size_t(cr)] = cx; mvy[std::size_t(cr)] = cy; }
                // LAST tracks the vector from the last coded luma block.
                last2x = last1x; last2y = last1y;
                last1x = mx;     last1y = my;
                continue;
            }

            switch (mode) {
                case 6:                                        // INTER_GOLDEN_MV
                    mx = readComponent();
                    my = readComponent();
                    break;
                case 4:                                        // INTER_MV_LAST2
                    mx = last2x; my = last2y;
                    last2x = last1x; last2y = last1y;
                    last1x = mx;     last1y = my;
                    break;
                case 3:                                        // INTER_MV_LAST
                    mx = last1x; my = last1y;
                    break;
                case 2:                                        // INTER_MV
                    mx = readComponent();
                    my = readComponent();
                    last2x = last1x; last2y = last1y;
                    last1x = mx;     last1y = my;
                    break;
                default:                                       // NOMV / INTRA
                    mx = my = 0;
                    break;
            }

            for (int k = 0; k < 4; ++k) {
                const int bi = luma[k];
                if (bi >= 0 && bcoded[std::size_t(bi)]) { mvx[std::size_t(bi)] = mx; mvy[std::size_t(bi)] = my; }
            }
            for (int bi : {cb, cr})
                if (bi >= 0 && bcoded[std::size_t(bi)]) { mvx[std::size_t(bi)] = mx; mvy[std::size_t(bi)] = my; }
        }
    }
    if (!r.ok()) { error = "the motion vectors did not decode"; return false; }
    return true;
}

// Spec 7.6.
bool TheoraDecoder::Impl::read_block_qis(BitReader& r, std::string& error)
{
    std::fill(qiis.begin(), qiis.end(), u8(0));
    std::vector<u8> bits;

    for (int qii = 0; qii < nqis - 1; ++qii) {
        int n = 0;
        for (int bi = 0; bi < fragCount; ++bi)
            if (bcoded[std::size_t(bi)] && qiis[std::size_t(bi)] == qii) ++n;
        if (!read_long_runs(r, n, bits)) {
            error = "the block-level qi flags did not decode";
            return false;
        }
        std::size_t k = 0;
        for (int bi = 0; bi < fragCount; ++bi)
            if (bcoded[std::size_t(bi)] && qiis[std::size_t(bi)] == qii)
                qiis[std::size_t(bi)] = u8(qiis[std::size_t(bi)] + bits[k++]);
    }
    return true;
}

// Spec 7.7: 64 passes over the coded blocks, one per zig-zag index.
bool TheoraDecoder::Impl::read_coefficients(BitReader& r, std::string& error)
{
    std::fill(coeffs.begin(), coeffs.end(), i16(0));
    std::fill(ncoeffs.begin(), ncoeffs.end(), u8(0));
    std::fill(tis.begin(), tis.end(), u8(0));

    int eobs = 0;
    int htiL = 0, htiC = 0;

    for (int ti = 0; ti < 64; ++ti) {
        if (ti == 0 || ti == 1) {
            htiL = int(r.bits(4));
            htiC = int(r.bits(4));
        }
        const int hg = huff_group(ti);

        for (int bi = 0; bi < fragCount; ++bi) {
            if (!bcoded[std::size_t(bi)] || tis[std::size_t(bi)] != ti) continue;
            ncoeffs[std::size_t(bi)] = u8(ti);

            if (eobs > 0) {
                tis[std::size_t(bi)] = 64;
                --eobs;
                continue;
            }

            const int hti = 16 * hg + (bi < lumaFragCount ? htiL : htiC);
            const int token = huff[std::size_t(hti)].decode(r);
            if (token < 0) { error = "a DCT token did not decode"; return false; }

            i16* c = coeffs.data() + std::size_t(bi) * 64;

            if (token < 7) {
                // End-of-block run, spec 7.7.1.
                switch (token) {
                    case 0: eobs = 1; break;
                    case 1: eobs = 2; break;
                    case 2: eobs = 3; break;
                    case 3: eobs = int(r.bits(2)) + 4; break;
                    case 4: eobs = int(r.bits(3)) + 8; break;
                    case 5: eobs = int(r.bits(4)) + 16; break;
                    default: {
                        eobs = int(r.bits(12));
                        if (eobs == 0) {
                            // A zero run means every block still short of 64.
                            for (int bj = 0; bj < fragCount; ++bj)
                                if (bcoded[std::size_t(bj)] && tis[std::size_t(bj)] < 64) ++eobs;
                        }
                        break;
                    }
                }
                tis[std::size_t(bi)] = 64;
                --eobs;
                continue;
            }

            // Coefficient token, spec 7.7.2. `zeros` leading zeros then a
            // coefficient of `value`, or a pure zero run when `hasValue` is off.
            int zeros = 0, value = 0;
            bool hasValue = true;
            switch (token) {
                case 7:  zeros = int(r.bits(3)) + 1; hasValue = false; break;
                case 8:  zeros = int(r.bits(6)) + 1; hasValue = false; break;
                case 9:  value = 1; break;
                case 10: value = -1; break;
                case 11: value = 2; break;
                case 12: value = -2; break;
                case 13: value = r.bit() ? -3 : 3; break;
                case 14: value = r.bit() ? -4 : 4; break;
                case 15: value = r.bit() ? -5 : 5; break;
                case 16: value = r.bit() ? -6 : 6; break;
                case 17: case 18: case 19: case 20: case 21: case 22: {
                    // Sign first, then the magnitude offset from the base of
                    // the token's range (spec 7.7.2, steps 11 to 16).
                    static constexpr int magBits[] = {1, 2, 3, 4, 5, 9};
                    static constexpr int base[]    = {7, 9, 13, 21, 37, 69};
                    const int sign = int(r.bit());
                    const int mag = base[token - 17] + int(r.bits(magBits[token - 17]));
                    value = sign ? -mag : mag;
                    break;
                }
                case 23: case 24: case 25: case 26: case 27:
                    zeros = token - 22;                       // one to five zeros
                    value = r.bit() ? -1 : 1;
                    break;
                case 28: {
                    const int sign = int(r.bit());
                    zeros = 6 + int(r.bits(2));
                    value = sign ? -1 : 1;
                    break;
                }
                case 29: {
                    const int sign = int(r.bit());
                    zeros = 10 + int(r.bits(3));
                    value = sign ? -1 : 1;
                    break;
                }
                case 30: {
                    zeros = 1;
                    const int sign = int(r.bit());
                    const int mag = 2 + int(r.bit());
                    value = sign ? -mag : mag;
                    break;
                }
                case 31: {
                    const int sign = int(r.bit());
                    const int mag = 2 + int(r.bit());
                    zeros = 2 + int(r.bit());
                    value = sign ? -mag : mag;
                    break;
                }
                default:
                    error = std::format("DCT token {} is out of range", token);
                    return false;
            }

            int t = tis[std::size_t(bi)];
            if (t + zeros + (hasValue ? 1 : 0) > 64) {
                error = "a DCT token ran past the end of its block";
                return false;
            }
            for (int k = 0; k < zeros; ++k) c[t++] = 0;
            if (hasValue) {
                c[t++] = i16(value);
                ncoeffs[std::size_t(bi)] = u8(t);
            }
            tis[std::size_t(bi)] = u8(t);
        }
        if (!r.ok()) { error = "the DCT coefficients are truncated"; return false; }
    }
    return true;
}

// Spec 7.8: the DC coefficients were coded as differences from a weighted sum
// of neighbours that use the same reference frame.
void TheoraDecoder::Impl::undo_dc_prediction()
{
    for (int pli = 0; pli < 3; ++pli) {
        const Plane& p = planes[pli];
        int lastDc[3] = {0, 0, 0};

        for (int fy = 0; fy < p.vfrags; ++fy) {
            for (int fx = 0; fx < p.hfrags; ++fx) {
                const int bi = fragOfRaster[pli][std::size_t(fy) * std::size_t(p.hfrags) +
                                                 std::size_t(fx)];
                if (bi < 0 || !bcoded[std::size_t(bi)]) continue;

                const int rfi = kModeRef[mbModes[std::size_t(fragMb[std::size_t(bi)])]];

                // Left, lower-left, lower and lower-right, in that order.
                const int nx[4] = {fx - 1, fx - 1, fx,     fx + 1};
                const int ny[4] = {fy,     fy - 1, fy - 1, fy - 1};
                int mask = 0, pbi[4] = {-1, -1, -1, -1};
                for (int k = 0; k < 4; ++k) {
                    if (nx[k] < 0 || nx[k] >= p.hfrags || ny[k] < 0) continue;
                    const int bj = fragOfRaster[pli][std::size_t(ny[k]) * std::size_t(p.hfrags) +
                                                     std::size_t(nx[k])];
                    if (bj < 0 || !bcoded[std::size_t(bj)]) continue;
                    if (kModeRef[mbModes[std::size_t(fragMb[std::size_t(bj)])]] != rfi) continue;
                    mask |= 1 << k;
                    pbi[k] = bj;
                }

                int pred;
                if (mask == 0) {
                    pred = lastDc[rfi];
                } else {
                    const int* w = kPredWeights[mask];
                    int sum = 0;
                    for (int k = 0; k < 4; ++k)
                        if (pbi[k] >= 0) sum += w[k] * coeffs[std::size_t(pbi[k]) * 64];
                    pred = sum / w[4];

                    // With the left, lower-left and lower neighbours all
                    // present, a predictor that strays too far from any one of
                    // them is replaced by that neighbour outright.
                    if ((mask & 0x7) == 0x7) {
                        const int dL = coeffs[std::size_t(pbi[0]) * 64];
                        const int dDL = coeffs[std::size_t(pbi[1]) * 64];
                        const int dD = coeffs[std::size_t(pbi[2]) * 64];
                        if (std::abs(pred - dD) > 128) pred = dD;
                        else if (std::abs(pred - dL) > 128) pred = dL;
                        else if (std::abs(pred - dDL) > 128) pred = dDL;
                    }
                }

                const int dc = trunc16(coeffs[std::size_t(bi) * 64] + pred);
                coeffs[std::size_t(bi) * 64] = i16(dc);
                lastDc[rfi] = dc;
            }
        }
    }
}

// Spec 7.9.
void TheoraDecoder::Impl::reconstruct()
{
    const int qi0 = qis[0];
    int pred[64], res[64], dqc[64];

    for (int bi = 0; bi < fragCount; ++bi) {
        const int pli = fragPlane[std::size_t(bi)];
        Plane& p = planes[pli];
        const int bx = fragX[std::size_t(bi)] * 8;
        const int by = fragY[std::size_t(bi)] * 8;
        const int rpw = p.width, rph = p.height;

        int rfi = 1, mode = 0;
        if (bcoded[std::size_t(bi)]) {
            mode = mbModes[std::size_t(fragMb[std::size_t(bi)])];
            rfi = kModeRef[mode];
        }

        if (bcoded[std::size_t(bi)] && rfi == 0) {
            // INTRA: the predictor is a flat 128, which only re-centres the DC
            // range around zero.
            for (int k = 0; k < 64; ++k) pred[k] = 128;
        } else {
            const std::vector<u8>& ref = (rfi == 2 ? goldRef : prevRef)[pli];
            int mx = 0, my = 0;
            if (bcoded[std::size_t(bi)]) { mx = mvx[std::size_t(bi)]; my = mvy[std::size_t(bi)]; }

            // A component is half-pixel in the luma plane and quarter-pixel on
            // a subsampled chroma axis, so the shift differs by plane. The two
            // whole-pixel vectors truncate toward and away from zero.
            const int shift = pli == 0 ? 1 : 2;
            const int round = (1 << shift) - 1;
            const auto lo = [&](int m) { return m >= 0 ? (m >> shift) : -((-m) >> shift); };
            const auto hi = [&](int m) { return m >= 0 ? ((m + round) >> shift)
                                                       : -(((-m) + round) >> shift); };
            const int mx1 = lo(mx), my1 = lo(my), mx2 = hi(mx), my2 = hi(my);

            for (int y = 0; y < 8; ++y) {
                const int ry1 = std::clamp(by + my1 + y, 0, rph - 1);
                const int ry2 = std::clamp(by + my2 + y, 0, rph - 1);
                for (int x = 0; x < 8; ++x) {
                    const int rx1 = std::clamp(bx + mx1 + x, 0, rpw - 1);
                    const int rx2 = std::clamp(bx + mx2 + x, 0, rpw - 1);
                    const int a = ref[std::size_t(ry1) * std::size_t(rpw) + std::size_t(rx1)];
                    if (mx1 == mx2 && my1 == my2) {
                        pred[y * 8 + x] = a;
                    } else {
                        const int b = ref[std::size_t(ry2) * std::size_t(rpw) + std::size_t(rx2)];
                        pred[y * 8 + x] = (a + b) >> 1;
                    }
                }
            }
        }

        if (!bcoded[std::size_t(bi)]) {
            std::fill(std::begin(res), std::end(res), 0);
        } else {
            const int qti = mode == 1 ? 0 : 1;
            const i16* c = coeffs.data() + std::size_t(bi) * 64;

            if (ncoeffs[std::size_t(bi)] < 2) {
                // DC only: a flat block, computed without the transform. The
                // rounding here is deliberately not the same as the full path.
                const int dc = trunc16((c[0] * quant(qti, pli, qi0)[0] + 15) >> 5);
                std::fill(std::begin(res), std::end(res), dc);
            } else {
                const int qi = qis[qiis[std::size_t(bi)]];
                const i16* dcMat = quant(qti, pli, qi0);
                const i16* acMat = quant(qti, pli, qi);
                dqc[0] = trunc16(c[0] * dcMat[0]);
                for (int ci = 1; ci < 64; ++ci)
                    dqc[ci] = trunc16(c[kZigzag[std::size_t(ci)]] * acMat[ci]);
                idct_2d(dqc, res);
            }
        }

        for (int y = 0; y < 8; ++y) {
            u8* row = p.pixels.data() + std::size_t(by + y) * std::size_t(rpw) + std::size_t(bx);
            for (int x = 0; x < 8; ++x) row[x] = u8(clamp255(pred[y * 8 + x] + res[y * 8 + x]));
        }
    }
}

// Spec 7.10. Each filter writes back into the plane, so the edge order matters.
void TheoraDecoder::Impl::loop_filter()
{
    const int limit = lflims[std::size_t(qis[0])];
    if (limit <= 0) return;

    for (int pli = 0; pli < 3; ++pli) {
        Plane& p = planes[pli];
        u8* buf = p.pixels.data();
        const int w = p.width, h = p.height;

        const auto horizontal = [&](int fx, int fy) {
            for (int y = 0; y < 8; ++y) {
                u8* q = buf + std::size_t(fy + y) * std::size_t(w) + std::size_t(fx);
                const int r = (int(q[0]) - 3 * int(q[1]) + 3 * int(q[2]) - int(q[3]) + 4) >> 3;
                const int f = lflim(r, limit);
                q[1] = u8(clamp255(int(q[1]) + f));
                q[2] = u8(clamp255(int(q[2]) - f));
            }
        };
        const auto vertical = [&](int fx, int fy) {
            for (int x = 0; x < 8; ++x) {
                u8* q = buf + std::size_t(fy) * std::size_t(w) + std::size_t(fx + x);
                const int r = (int(q[0]) - 3 * int(q[std::size_t(w)]) +
                               3 * int(q[std::size_t(2 * w)]) - int(q[std::size_t(3 * w)]) + 4) >> 3;
                const int f = lflim(r, limit);
                q[std::size_t(w)] = u8(clamp255(int(q[std::size_t(w)]) + f));
                q[std::size_t(2 * w)] = u8(clamp255(int(q[std::size_t(2 * w)]) - f));
            }
        };

        for (int fy = 0; fy < p.vfrags; ++fy) {
            for (int fx = 0; fx < p.hfrags; ++fx) {
                const int bi = fragOfRaster[pli][std::size_t(fy) * std::size_t(p.hfrags) +
                                                 std::size_t(fx)];
                if (bi < 0 || !bcoded[std::size_t(bi)]) continue;
                const int bx = fx * 8, by = fy * 8;

                if (bx > 0) horizontal(bx - 2, by);
                if (by > 0) vertical(bx, by - 2);

                // The far edges are only filtered when the neighbour is
                // uncoded; otherwise that block filters the shared edge itself.
                if (bx + 8 < w) {
                    const int bj = fragOfRaster[pli][std::size_t(fy) * std::size_t(p.hfrags) +
                                                     std::size_t(fx + 1)];
                    if (bj >= 0 && !bcoded[std::size_t(bj)]) horizontal(bx + 6, by);
                }
                if (by + 8 < h) {
                    const int bj = fragOfRaster[pli][std::size_t(fy + 1) * std::size_t(p.hfrags) +
                                                     std::size_t(fx)];
                    if (bj >= 0 && !bcoded[std::size_t(bj)]) vertical(bx, by + 6);
                }
            }
        }
    }
}

// Crops the visible picture out of the padded frame and flips it to top-down,
// which is what everything outside this file expects.
void TheoraDecoder::Impl::publish()
{
    frame.width = info.width;
    frame.height = info.height;
    frame.chromaWidth = (info.width + 1) / 2;
    frame.chromaHeight = (info.height + 1) / 2;

    const int offX = info.offsetX, offY = info.offsetY;
    std::vector<u8>* dst[3] = {&frame.y, &frame.cb, &frame.cr};
    const int dw[3] = {frame.width, frame.chromaWidth, frame.chromaWidth};
    const int dh[3] = {frame.height, frame.chromaHeight, frame.chromaHeight};

    for (int pli = 0; pli < 3; ++pli) {
        const Plane& p = planes[pli];
        const int sx = pli == 0 ? offX : offX / 2;
        const int sy = pli == 0 ? offY : offY / 2;
        dst[pli]->resize(std::size_t(dw[pli]) * std::size_t(dh[pli]));

        for (int y = 0; y < dh[pli]; ++y) {
            // Row 0 of the output is the top of the picture, which is the
            // highest row of the bottom-up plane.
            const int srcY = std::clamp(sy + dh[pli] - 1 - y, 0, p.height - 1);
            const u8* src = p.pixels.data() + std::size_t(srcY) * std::size_t(p.width);
            u8* out = dst[pli]->data() + std::size_t(y) * std::size_t(dw[pli]);
            for (int x = 0; x < dw[pli]; ++x)
                out[x] = src[std::size_t(std::clamp(sx + x, 0, p.width - 1))];
        }
    }
}

bool TheoraDecoder::Impl::decode_frame(std::span<const u8> packet, std::string& error)
{
    if (packet.empty()) {
        // A zero-length packet is an inter frame with nothing coded: the
        // previous picture stands.
        ftype = 1;
        nqis = 1;
        qis[0] = 63;
        std::fill(bcoded.begin(), bcoded.end(), u8(0));
    } else {
        BitReader r(packet);
        if (!read_frame_header(r, error)) return false;
        if (!started && ftype != 0) { error = "the first frame is not a keyframe"; return false; }
        if (!read_coded_flags(r, error)) return false;
        if (!read_modes(r, error)) return false;
        if (!read_motion_vectors(r, error)) return false;
        if (!read_block_qis(r, error)) return false;
        if (!read_coefficients(r, error)) return false;

        // A correct decode lands within a byte of the end of the packet, since
        // the encoder pads to a byte boundary and nothing follows. Anything
        // more means this decoder and the encoder disagreed somewhere earlier,
        // and the picture would be quietly wrong rather than obviously so.
        if (r.bits_left() >= 8) {
            error = std::format("{} bits left unread at the end of the packet",
                                r.bits_left());
            return false;
        }
        undo_dc_prediction();
    }

    reconstruct();
    loop_filter();

    for (int pli = 0; pli < 3; ++pli) {
        if (ftype == 0) goldRef[pli] = planes[pli].pixels;
        prevRef[pli] = planes[pli].pixels;
    }
    keyframe = ftype == 0;
    started = true;
    publish();
    return true;
}

// ---------------------------------------------------------------------------

TheoraDecoder::TheoraDecoder() : impl_(std::make_unique<Impl>()) {}
TheoraDecoder::~TheoraDecoder() = default;

bool TheoraDecoder::is_header_packet(std::span<const u8> p) noexcept
{
    // Header packets have the high bit of the first byte set (spec 6.1).
    return !p.empty() && (p[0] & 0x80) != 0;
}

bool TheoraDecoder::is_keyframe_packet(std::span<const u8> p) noexcept
{
    // Data packet, bit 0 clear; the next bit is the frame type, 0 = intra.
    return !p.empty() && (p[0] & 0x80) == 0 && (p[0] & 0x40) == 0;
}

const TheoraInfo& TheoraDecoder::info() const noexcept { return impl_->info; }
const YuvFrame& TheoraDecoder::frame() const noexcept { return impl_->frame; }
bool TheoraDecoder::was_keyframe() const noexcept { return impl_->keyframe; }

bool TheoraDecoder::init(const std::vector<std::vector<u8>>& headers, std::string& error)
{
    error.clear();
    if (headers.size() < 3) { error = "fewer than three setup packets"; return false; }

    for (const auto& h : headers) {
        if (h.size() < 7 || std::memcmp(h.data() + 1, "theora", 6) != 0) {
            error = "a setup packet is not a Theora header";
            return false;
        }
        switch (h[0]) {
            case 0x80:
                if (!impl_->read_ident(h, error)) return false;
                break;
            case 0x81:
                break;                         // comment header, nothing needed
            case 0x82:
                if (!impl_->read_setup(h, error)) return false;
                impl_->ready = true;
                break;
            default:
                error = std::format("unexpected Theora header type 0x{:02X}", h[0]);
                return false;
        }
    }

    if (!impl_->ready) { error = "the setup header is missing"; return false; }
    impl_->build_geometry();
    impl_->build_quant_matrices();
    return true;
}

bool TheoraDecoder::decode(std::span<const u8> packet, std::string& error)
{
    error.clear();
    if (!impl_->ready) { error = "the decoder was never initialised"; return false; }
    return impl_->decode_frame(packet, error);
}

}  // namespace gdarc
