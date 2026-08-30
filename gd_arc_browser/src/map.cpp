#include "map.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

// Scans stop growing rather than exhausting memory on a hostile or simply
// enormous file; world001.map is 818 MB and its placement count is not known
// ahead of time.
constexpr std::size_t kMaxImages = 512;
constexpr std::size_t kMaxInstancesTotal = 2'000'000;
constexpr std::size_t kMaxGroupNames = 200'000;
constexpr std::size_t kMaxGroupInstances = 2'000'000;

std::uint32_t rd32(std::span<const std::uint8_t> d, std::size_t o) noexcept
{
    std::uint32_t v = 0;
    std::memcpy(&v, d.data() + o, 4);
    return v;
}

std::uint16_t rd16(std::span<const std::uint8_t> d, std::size_t o) noexcept
{
    std::uint16_t v = 0;
    std::memcpy(&v, d.data() + o, 2);
    return v;
}

float rdf(std::span<const std::uint8_t> d, std::size_t o) noexcept
{
    float v = 0;
    std::memcpy(&v, d.data() + o, 4);
    return v;
}

// A length-prefixed path. Rejects anything that is not plain printable ASCII,
// which is what every string in the shipped files is.
bool read_string(std::span<const std::uint8_t> d, std::size_t& o, std::string& out,
                 std::size_t maxLen = 250)
{
    if (o + 4 > d.size()) return false;
    const std::uint32_t len = rd32(d, o);
    if (len < 1 || len > maxLen) return false;
    if (o + 4 + len > d.size()) return false;
    for (std::size_t i = 0; i < len; ++i) {
        const std::uint8_t c = d[o + 4 + i];
        if (c < 0x20 || c > 0x7E) return false;
    }
    out.assign(reinterpret_cast<const char*>(d.data() + o + 4), len);
    o += 4 + len;
    return true;
}

// A minimap: u16 w, u16 h, u16 32, then w*h BGRA. The bit depth constant is
// the cheap first filter; the alpha column being strictly 0 or 255 across the
// whole surface is what makes a false positive essentially impossible.
bool try_image(std::span<const std::uint8_t> d, std::size_t o, MapImage& out, std::size_t& end)
{
    if (o + 6 > d.size()) return false;
    if (d[o + 4] != 0x20 || d[o + 5] != 0x00) return false;      // u16 bpp == 32

    const int w = rd16(d, o);
    const int h = rd16(d, o + 2);
    if (w < 16 || h < 16 || w > 4096 || h > 4096) return false;
    if (w > h * 4 || h > w * 4) return false;

    const std::size_t need = std::size_t(w) * std::size_t(h) * 4;
    if (o + 6 + need > d.size()) return false;

    const std::size_t px = o + 6;
    for (std::size_t i = 3; i < need; i += 4) {
        const std::uint8_t a = d[px + i];
        if (a != 0x00 && a != 0xFF) return false;
    }

    out.offset = o;
    out.width = w;
    out.height = h;
    out.pixels.resize(std::size_t(w) * std::size_t(h));
    for (std::size_t i = 0; i < out.pixels.size(); ++i) {
        const std::uint8_t b = d[px + i * 4 + 0];
        const std::uint8_t g = d[px + i * 4 + 1];
        const std::uint8_t r = d[px + i * 4 + 2];
        const std::uint8_t a = d[px + i * 4 + 3];
        out.pixels[i] = (std::uint32_t(a) << 24) | (std::uint32_t(r) << 16) |
                        (std::uint32_t(g) << 8) | std::uint32_t(b);
    }
    end = px + need;
    return true;
}

bool unit_row(const float* r) noexcept
{
    const float l = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
    return l > 0.96f && l < 1.04f;
}

// An InstanceGroup. Both counts have to be exact -- the strings must tile the
// span they claim and the records must all carry an in-range name index and an
// orthonormal orientation -- so the whole block either reads or is rejected.
bool try_group(std::span<const std::uint8_t> d, std::size_t o, MapGroup& out, std::size_t& end)
{
    if (o + 8 > d.size()) return false;
    const std::uint32_t nameCount = rd32(d, o);
    if (nameCount < 1 || nameCount > kMaxGroupNames) return false;

    // Cheap rejection before allocating: the first length prefix has to look
    // like one. This is what keeps the scan from building a vector at every
    // fourth offset of an 818 MB file.
    if (o + 8 > d.size()) return false;
    {
        const std::uint32_t first = rd32(d, o + 4);
        if (first < 1 || first > 250) return false;
        if (o + 8 + first > d.size()) return false;
    }

    std::size_t p = o + 4;
    std::vector<std::string> names;
    names.reserve(std::min<std::size_t>(nameCount, 4096));
    std::string s;
    for (std::uint32_t i = 0; i < nameCount; ++i) {
        if (!read_string(d, p, s)) return false;
        names.push_back(s);
    }

    if (p + 4 > d.size()) return false;
    const std::uint32_t instCount = rd32(d, p);
    if (instCount < 1 || instCount > kMaxGroupInstances) return false;

    const std::size_t recs = p + 4;
    if (instCount > (d.size() - recs) / 56) return false;

    // Every record is checked, not a sample of them. Checking the first few is
    // enough to find the real groups but not enough to reject the false ones:
    // an 818 MB file has offsets where eight records happen to read as valid
    // and the rest is noise, which is what put 1e38 into the world bounds
    // before this validated the whole array.
    std::vector<MapInstance> insts(instCount);
    for (std::size_t i = 0; i < instCount; ++i) {
        const std::size_t b = recs + i * 56;
        MapInstance& m = insts[i];
        m.nameIndex = rd32(d, b);
        if (m.nameIndex >= nameCount) return false;
        for (int k = 0; k < 9; ++k) m.rot[k] = rdf(d, b + 4 + std::size_t(k) * 4);
        if (!unit_row(m.rot) || !unit_row(m.rot + 3) || !unit_row(m.rot + 6)) return false;
        for (int k = 0; k < 3; ++k) {
            m.pos[k] = rdf(d, b + 40 + std::size_t(k) * 4);
            if (!std::isfinite(m.pos[k]) || std::fabs(m.pos[k]) > 1e6f) return false;
        }
        m.flags = rd32(d, b + 52);
    }

    out.offset = o;
    out.names = std::move(names);
    out.instances = std::move(insts);
    end = recs + std::size_t(instCount) * 56;
    out.length = end - o;
    return true;
}

bool contains(std::string_view hay, std::string_view needle) noexcept
{
    return hay.find(needle) != std::string_view::npos;
}

}  // namespace

bool is_map(std::span<const std::uint8_t> d) noexcept
{
    return d.size() >= 4 && d[0] == 'M' && d[1] == 'A' && d[2] == 'P';
}

PlacementKind classify_placement(std::string_view p) noexcept
{
    std::string s(p);
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));

    if (contains(s, "/creatures/") || contains(s, "/npcs/")) return PlacementKind::Creature;
    if (contains(s, "/lights/") || contains(s, "light_")) return PlacementKind::Light;
    if (contains(s, "/fx/") || contains(s, "/decals/") || contains(s, "particle") ||
        contains(s, "emitter"))
        return PlacementKind::Effect;
    if (contains(s, "/terrain/") || contains(s, "cliff_") || contains(s, "rock_"))
        return PlacementKind::Terrain;
    if (contains(s, "/flora/") || contains(s, "tree") || contains(s, "bush") ||
        contains(s, "weeds") || contains(s, "grass"))
        return PlacementKind::Flora;
    if (contains(s, "/buildings/") || contains(s, "/farm") || contains(s, "wall") ||
        contains(s, "fence") || contains(s, "/outpost/"))
        return PlacementKind::Building;
    if (contains(s, "/level art/")) return PlacementKind::Prop;
    return PlacementKind::Other;
}

std::string_view placement_kind_name(PlacementKind k) noexcept
{
    switch (k) {
        case PlacementKind::Terrain:  return "Terrain";
        case PlacementKind::Flora:    return "Flora";
        case PlacementKind::Building: return "Buildings";
        case PlacementKind::Prop:     return "Props";
        case PlacementKind::Creature: return "Creatures";
        case PlacementKind::Light:    return "Lights";
        case PlacementKind::Effect:   return "Effects";
        default:                      return "Other";
    }
}

std::uint32_t placement_kind_colour(PlacementKind k) noexcept
{
    switch (k) {
        case PlacementKind::Terrain:  return 0x8A7A62;
        case PlacementKind::Flora:    return 0x5FA85F;
        case PlacementKind::Building: return 0xC08A4A;
        case PlacementKind::Prop:     return 0x9A93C8;
        case PlacementKind::Creature: return 0xD4534E;
        case PlacementKind::Light:    return 0xE8CE5A;
        case PlacementKind::Effect:   return 0x54B4C8;
        default:                      return 0x8A8A8A;
    }
}

std::string MapFile::summary() const
{
    std::string s = std::format(
        "MAP version {}\n"
        "size            : {} bytes\n"
        "+0x04 unknown   : {}\n"
        "+0x08 constant  : {}   (27 on every shipped map)\n"
        "+0x0C unknown   : {}\n"
        "quests          : {}\n"
        "head parsed to  : 0x{:X}\n\n",
        version, size, field04, field08, field0C, quests.size(), headEnd);

    s += std::format("minimaps found  : {}\n", images.size());
    for (std::size_t i = 0; i < images.size() && i < 12; ++i)
        s += std::format("  [{}] {}x{}  @0x{:X}\n", i, images[i].width, images[i].height,
                         images[i].offset);
    if (images.size() > 12) s += std::format("  ... and {} more\n", images.size() - 12);

    s += std::format("\nplacement groups: {}\ninstances       : {}\n",
                     groups.size(), instanceCount);
    if (instanceCount) {
        s += std::format("world bounds    : x {:.1f} .. {:.1f}\n"
                         "                  y {:.1f} .. {:.1f}\n"
                         "                  z {:.1f} .. {:.1f}\n",
                         boundsMin[0], boundsMax[0], boundsMin[1], boundsMax[1],
                         boundsMin[2], boundsMax[2]);
    }
    if (size) {
        s += std::format("\nrecognised      : {} bytes ({:.1f}% of the file)\n",
                         recognisedBytes, 100.0 * double(recognisedBytes) / double(size));
    }
    s += "\nTerrain lattices, sector layers and navigation data are not decoded;\n"
         "what is drawn is the minimaps and the placement groups found by scan.\n";

    if (!quests.empty()) {
        s += std::format("\n---- quests ({}) ----\n", quests.size());
        for (std::size_t i = 0; i < quests.size() && i < 60; ++i) s += "  " + quests[i] + "\n";
        if (quests.size() > 60) s += std::format("  ... and {} more\n", quests.size() - 60);
    }
    return s;
}

MapFile parse_map(std::span<const std::uint8_t> d)
{
    MapFile m;
    m.size = d.size();

    if (!is_map(d)) {
        m.error = "not a MAP file";
        return m;
    }
    m.version = d[3];

    // ---- head ----
    // Parsing exactly questCount strings has to land on the constant 17, which
    // is what confirms the field at +0x10 is the quest count rather than one of
    // the several other counts in the head.
    if (d.size() >= 20) {
        m.field04 = rd32(d, 4);
        m.field08 = rd32(d, 8);
        m.field0C = rd32(d, 12);
        const std::uint32_t questCount = rd32(d, 16);
        if (questCount <= 4096) {
            std::size_t o = 20;
            std::string s;
            bool ok = true;
            std::vector<std::string> quests;
            for (std::uint32_t i = 0; i < questCount && ok; ++i) {
                if (!read_string(d, o, s)) ok = false;
                else quests.push_back(s);
            }
            if (ok && o + 4 <= d.size() && rd32(d, o) == 17) {
                m.quests = std::move(quests);
                m.headEnd = o + 4;
            }
        }
    }
    if (m.headEnd == 0) m.headEnd = std::min<std::size_t>(d.size(), 20);

    // ---- scan ----
    m.valid = true;
    std::size_t o = 0;
    const std::size_t n = d.size();
    while (o + 8 <= n) {
        std::size_t end = 0;

        if (m.images.size() < kMaxImages) {
            MapImage img;
            if (try_image(d, o, img, end)) {
                m.recognisedBytes += end - o;
                m.images.push_back(std::move(img));
                o = end;
                continue;
            }
        }

        if (m.instanceCount < kMaxInstancesTotal) {
            MapGroup g;
            if (try_group(d, o, g, end)) {
                m.recognisedBytes += end - o;
                m.instanceCount += g.instances.size();
                m.groups.push_back(std::move(g));
                o = end;
                continue;
            }
        }
        ++o;
    }
    m.recognisedBytes += m.headEnd;

    // ---- bounds ----
    bool first = true;
    for (const MapGroup& g : m.groups) {
        for (const MapInstance& i : g.instances) {
            for (int k = 0; k < 3; ++k) {
                if (first) {
                    m.boundsMin[k] = m.boundsMax[k] = i.pos[k];
                } else {
                    m.boundsMin[k] = std::min(m.boundsMin[k], i.pos[k]);
                    m.boundsMax[k] = std::max(m.boundsMax[k], i.pos[k]);
                }
            }
            first = false;
        }
    }
    return m;
}

}  // namespace gdarc
