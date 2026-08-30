// Decoder for Grim Dawn .anm animations.
//
// 3,139 files, all version 2. Read out of Engine.dll's
// GAME::GraphicsAnim::LoadANMData (RVA 00098A00) and the per-track reader it
// calls at 00097C20. See docs/ANM.md.
//
//   +0x00  char[3]  "ANM"
//   +0x03  u8       version   2
//   +0x04  u32      trackCount
//   +0x08  u32      frameCount
//   +0x0C  u32      frameRate    30 on every shipped file
//   +0x10           the first track
//
//   track:  u32 nameLength, char name[nameLength],
//           frameCount x key            -- every track is fully sampled;
//                                          there are no sparse keyframes
//
//   key:    56 bytes, 14 floats
//           [ 0.. 2]  translation
//           [ 3.. 6]  rotation quaternion            unit on 100% of keys
//           [ 7.. 9]  scale                          (1,1,1) on 99% of keys
//           [10..13]  stretch (scale orientation)    unit on 100% of keys
//
// That is Shoemake's affine decomposition, M = T * R * Sq * S * Sq^-1, which is
// what a 3ds Max exporter produces -- and the track names are Max Biped bones
// ("Bip01 Spine1", "Bip01 L Clavicle", ...), which is how an animation binds to
// a mesh: they match the bone names in section 8 of a .msh.
//
// Anything after the last key is a **plain text event script**, parsed by
// LoadANMData itself, with three block kinds: CallbackPoint, CreateEntity and
// RagDollData.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

// One sampled frame of one track.
struct AnmKey {
    std::array<float, 3> translation{{0, 0, 0}};
    std::array<float, 4> rotation{{0, 0, 0, 1}};    // x, y, z, w
    std::array<float, 3> scale{{1, 1, 1}};
    std::array<float, 4> stretch{{0, 0, 0, 1}};     // scale orientation

    // The loader negates the vector part of both quaternions as it reads them
    // -- a handedness flip. The values above are what the *file* holds; this is
    // what the engine ends up with.
    [[nodiscard]] std::array<float, 4> engine_rotation() const noexcept;
    [[nodiscard]] std::array<float, 4> engine_stretch() const noexcept;
};

struct AnmTrack {
    std::string name;              // a bone name, matching .msh section 8
    std::size_t offset{0};         // where the name length sits
    std::size_t keyOffset{0};      // where this track's keys start
    std::vector<AnmKey> keys;      // exactly frameCount of them

    // Whether anything about this track changes over the clip. A track that is
    // constant for its whole length is carrying a bind pose, not motion.
    [[nodiscard]] bool animated() const noexcept;
};

// One block of the trailing text script.
struct AnmEvent {
    std::string kind;              // "CallbackPoint", "CreateEntity", "RagDollData"
    int frame{-1};                 // -1 when the block declares none
    // Every key = value pair the block held, in order, so a field this parser
    // does not know about is still shown rather than dropped.
    std::vector<std::pair<std::string, std::string>> fields;
};

struct Animation {
    bool valid{false};
    std::string error;

    std::uint32_t version{0};
    std::uint32_t trackCount{0};
    std::uint32_t frameCount{0};
    std::uint32_t frameRate{0};    // 30 on every shipped file

    std::vector<AnmTrack> tracks;
    std::vector<AnmEvent> events;
    std::string script;            // the trailing text, verbatim

    std::size_t keysEnd{0};        // where the last key ends
    std::size_t size{0};
    bool accounted{false};         // keys plus script account for the file

    [[nodiscard]] double duration() const noexcept
    {
        return frameRate ? double(frameCount) / frameRate : 0.0;
    }
    [[nodiscard]] std::size_t animated_track_count() const noexcept;

    // The tracks that look like a bone hierarchy, as a flat sorted list. The
    // file stores no parent links, so this is a listing, not a tree -- see
    // docs/ANM.md.
    [[nodiscard]] std::string outline() const;
    [[nodiscard]] std::string summary() const;
};

[[nodiscard]] Animation parse_anm(std::span<const std::uint8_t> data);

}  // namespace gdarc
