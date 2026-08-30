// Ogg container: pages in, per-stream packets out.
//
// A page is a 27 byte header, a table of up to 255 segment lengths, then those
// segments back to back. A packet is the concatenation of consecutive segments
// up to and including the first one shorter than 255, and it may run across a
// page boundary, which is what the continuation flag marks.
//
//   0  "OggS"          4
//   4  version         1   (0)
//   5  flags           1   bit0 continued, bit1 first page, bit2 last page
//   6  granule         8
//  14  serial          4
//  18  sequence        4
//  22  crc             4
//  26  segment count   1
//  27  segment table   segment count bytes

#include "video.hpp"

#include <array>
#include <cstring>
#include <format>
#include <map>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

u32 rd32(const u8* p) noexcept
{
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

u64 rd64(const u8* p) noexcept
{
    return u64(rd32(p)) | (u64(rd32(p + 4)) << 32);
}

// Ogg uses a plain CRC-32 with polynomial 0x04C11DB7, no reflection and no
// final inversion. The table is built once on first use.
const std::array<u32, 256>& crc_table()
{
    static const std::array<u32, 256> table = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 r = i << 24;
            for (int k = 0; k < 8; ++k) r = (r & 0x80000000u) ? (r << 1) ^ 0x04C11DB7u : (r << 1);
            t[i] = r;
        }
        return t;
    }();
    return table;
}

u32 ogg_crc(const u8* p, std::size_t n)
{
    const auto& t = crc_table();
    u32 crc = 0;
    for (std::size_t i = 0; i < n; ++i) crc = (crc << 8) ^ t[((crc >> 24) & 0xFF) ^ p[i]];
    return crc;
}

void put32(std::vector<u8>& v, u32 x)
{
    v.push_back(u8(x)); v.push_back(u8(x >> 8));
    v.push_back(u8(x >> 16)); v.push_back(u8(x >> 24));
}

void put64(std::vector<u8>& v, u64 x)
{
    put32(v, u32(x));
    put32(v, u32(x >> 32));
}

// The first bytes of a stream's first packet identify the codec: Theora and
// Vorbis both use a type byte followed by their name.
std::string codec_of(const std::vector<u8>& first)
{
    struct { const char* tag; std::size_t len; const char* name; } known[] = {
        {"\x80theora", 7, "theora"},
        {"\x01vorbis", 7, "vorbis"},
        {"fishead",    7, "skeleton"},
        {"\x7f""FLAC", 5, "flac"},
        {"Speex   ",   8, "speex"},
        {"OpusHead",   8, "opus"},
    };
    for (const auto& k : known)
        if (first.size() >= k.len && std::memcmp(first.data(), k.tag, k.len) == 0) return k.name;
    return "unknown";
}

}  // namespace

std::vector<OggStream> ogg_demux(std::span<const u8> data, std::string& error)
{
    error.clear();
    std::vector<OggStream> out;
    std::map<u32, std::size_t> index;                 // serial -> slot in `out`
    std::map<u32, std::vector<u8>> partial;           // packet spanning pages

    std::size_t pos = 0;
    std::size_t pages = 0, badCrc = 0;

    while (pos + 27 <= data.size()) {
        if (std::memcmp(data.data() + pos, "OggS", 4) != 0) {
            // Resynchronise on the next capture pattern instead of giving up:
            // one damaged page should not cost the rest of the file.
            ++pos;
            continue;
        }
        const u8* h = data.data() + pos;
        if (h[4] != 0) { ++pos; continue; }

        const int segments = h[26];
        const std::size_t headerLen = 27 + std::size_t(segments);
        if (pos + headerLen > data.size()) break;

        std::size_t bodyLen = 0;
        for (int i = 0; i < segments; ++i) bodyLen += h[27 + i];
        if (pos + headerLen + bodyLen > data.size()) break;

        const bool continued = (h[5] & 0x01) != 0;
        const u64 granule = rd64(h + 6);
        const u32 serial = rd32(h + 14);
        const u32 stored = rd32(h + 22);

        // The CRC covers the whole page with the checksum field zeroed.
        {
            std::vector<u8> page(h, h + headerLen + bodyLen);
            page[22] = page[23] = page[24] = page[25] = 0;
            if (ogg_crc(page.data(), page.size()) != stored) {
                ++badCrc;
                pos += headerLen + bodyLen;
                continue;
            }
        }
        ++pages;

        auto it = index.find(serial);
        if (it == index.end()) {
            index.emplace(serial, out.size());
            out.push_back(OggStream{.serial = serial});
            it = index.find(serial);
        }
        OggStream& st = out[it->second];

        const u8* body = h + headerLen;
        std::size_t bodyPos = 0;
        std::vector<u8>& carry = partial[serial];
        if (!continued) carry.clear();

        for (int i = 0; i < segments; ++i) {
            const std::size_t len = h[27 + i];
            carry.insert(carry.end(), body + bodyPos, body + bodyPos + len);
            bodyPos += len;
            if (len < 255) {                       // segment terminates a packet
                st.packets.push_back(std::move(carry));
                // Only the last packet finishing on a page carries its granule;
                // the others are interior and get -1, matching libogg.
                st.granule.push_back(bodyPos == bodyLen ? std::int64_t(granule) : -1);
                carry.clear();
            }
        }

        pos += headerLen + bodyLen;
    }

    for (OggStream& s : out)
        if (!s.packets.empty()) s.codec = codec_of(s.packets.front());

    if (out.empty()) error = "no Ogg pages found";
    else if (badCrc) error = std::format("{} of {} pages failed their checksum and were skipped",
                                         badCrc, pages + badCrc);
    return out;
}

std::vector<u8> ogg_remux(const OggStream& s)
{
    std::vector<u8> out;
    if (s.packets.empty()) return out;

    u32 sequence = 0;

    // Emits one page holding `segs` segment lengths and the bytes behind them.
    const auto emit = [&](const std::vector<u8>& segs, const u8* body, std::size_t bodyLen,
                          bool first, bool last, bool continued, std::int64_t granule) {
        const std::size_t start = out.size();
        out.insert(out.end(), {'O', 'g', 'g', 'S'});
        out.push_back(0);
        out.push_back(u8((continued ? 0x01 : 0) | (first ? 0x02 : 0) | (last ? 0x04 : 0)));
        put64(out, u64(granule));
        put32(out, s.serial);
        put32(out, sequence++);
        put32(out, 0);                                   // checksum, filled below
        out.push_back(u8(segs.size()));
        out.insert(out.end(), segs.begin(), segs.end());
        out.insert(out.end(), body, body + bodyLen);
        const u32 crc = ogg_crc(out.data() + start, out.size() - start);
        out[start + 22] = u8(crc);
        out[start + 23] = u8(crc >> 8);
        out[start + 24] = u8(crc >> 16);
        out[start + 25] = u8(crc >> 24);
    };

    // One packet per page keeps this simple and costs 28 bytes a packet, which
    // no decoder minds; the point is only to make the stream self-contained.
    for (std::size_t i = 0; i < s.packets.size(); ++i) {
        const std::vector<u8>& pkt = s.packets[i];
        const bool first = i == 0;
        const bool last = i + 1 == s.packets.size();
        const std::int64_t granule = i < s.granule.size() ? s.granule[i] : -1;

        // A packet longer than 255*255 needs more than one page; split it and
        // mark the tails as continuations.
        std::size_t done = 0;
        bool continued = false;
        do {
            const std::size_t room = std::min<std::size_t>(255 * 255, pkt.size() - done);
            const bool tail = done + room == pkt.size();

            std::vector<u8> segs;
            std::size_t n = room;
            while (n >= 255) { segs.push_back(255); n -= 255; }
            if (tail) segs.push_back(u8(n));
            else if (n) { segs.push_back(u8(n)); }

            emit(segs, pkt.data() + done, room, first && !continued, last && tail, continued,
                 tail ? granule : -1);
            done += room;
            continued = true;
        } while (done < pkt.size());
    }
    return out;
}

}  // namespace gdarc
