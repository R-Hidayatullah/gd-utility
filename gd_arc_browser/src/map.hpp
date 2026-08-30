// Reader for Grim Dawn .map level maps (MAP version 9).
//
// The 22 shipped .map files are the largest assets in the game -- world001.map
// alone is 818 MB decompressed. The format is a BinaryReader stream, not a
// table of contents, so a full parse would need the exact read order out of
// GAME::Level::Load (Engine.dll RVA 0012AF60). What is recovered here is the
// fixed head of that stream plus the two structures that can be found by
// signature, which between them are what a viewer needs:
//
//   head        "MAP" u8 ver(9), u32 unk, u32 27, u32 unk, u32 questCount,
//               questCount x length-prefixed quest paths, then u32 17.
//               The quest list is what pins the head down: parsing exactly
//               questCount strings lands on the same constant 17 in every
//               shipped file, mainmenu (0 quests) and world001 (255) alike.
//
//   minimap     u16 width, u16 height, u16 32, then width*height BGRA pixels.
//               Region minimaps -- GAME::Region::LoadRegionIcon /
//               SetMinimapData(unsigned, unsigned).
//
//   placements  u32 nameCount, nameCount x length-prefixed record paths,
//               u32 instanceCount, instanceCount x 56 bytes:
//                   u32 nameIndex          into the name list above
//                   float rot[9]           3x3 orientation, row major
//                   float pos[3]           world position
//                   u32   flags            0 on every shipped instance
//               This is GAME::InstanceGroup::Load (RVA 00124320). Every row of
//               every matrix is unit length, which is what makes the signature
//               safe to scan for: random data does not produce orthonormal
//               matrices, and the name indices all have to land in range.
//
// Everything else in the file -- terrain lattices, sector layers, navigation --
// is not decoded. What the scan does find is reported honestly: parse_map fills
// `scanned` with how much was covered so a viewer can say "these placements are
// what was recognised", not "this is the level".

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

// A region minimap: BGRA, top-down, as stored.
struct MapImage {
    std::size_t offset{};                  // of the 6 byte size header
    int width{};
    int height{};
    std::vector<std::uint32_t> pixels;     // 0xAARRGGBB
};

struct MapInstance {
    std::uint32_t nameIndex{};
    float rot[9]{};
    float pos[3]{};
    std::uint32_t flags{};
};

// One InstanceGroup: the record paths it places, and every placement.
struct MapGroup {
    std::size_t offset{};
    std::size_t length{};
    std::vector<std::string> names;
    std::vector<MapInstance> instances;
};

struct MapFile {
    bool valid{false};
    std::string error;

    std::uint8_t version{};
    std::uint32_t field04{}, field08{}, field0C{};
    std::vector<std::string> quests;
    std::size_t headEnd{};                  // first byte past the recognised head

    std::vector<MapImage> images;
    std::vector<MapGroup> groups;

    std::size_t instanceCount{};
    std::size_t size{};
    std::size_t recognisedBytes{};          // covered by images + groups + head

    // World bounds over every placement, XYZ. Only meaningful when
    // instanceCount is non-zero.
    float boundsMin[3]{0, 0, 0};
    float boundsMax[3]{0, 0, 0};

    [[nodiscard]] std::string summary() const;
};

// True if `data` starts with the MAP magic.
[[nodiscard]] bool is_map(std::span<const std::uint8_t> data) noexcept;

// Parses the head and scans the whole buffer for minimaps and placement
// groups. Safe on truncated or hostile input: every read is bounds checked.
[[nodiscard]] MapFile parse_map(std::span<const std::uint8_t> data);

// The coarse asset class of a placed record, used to colour the map. Derived
// from the record path, which is the only classifier the file itself offers.
enum class PlacementKind {
    Terrain, Flora, Building, Prop, Creature, Light, Effect, Other, Count
};

[[nodiscard]] PlacementKind classify_placement(std::string_view recordPath) noexcept;
[[nodiscard]] std::string_view placement_kind_name(PlacementKind k) noexcept;
[[nodiscard]] std::uint32_t placement_kind_colour(PlacementKind k) noexcept;   // 0x00RRGGBB

}  // namespace gdarc
