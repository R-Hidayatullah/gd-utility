// Decoder for Grim Dawn .pfx particle effects.
//
// 3,668 files, no magic of their own: the first u32 is the version, 101 on
// every one, and the "PFX1" tag sits *after* each emitter's name rather than at
// the start of the file, which is why nothing identifies these by their first
// bytes.
//
// Read out of Engine.dll: GAME::EffectData::BufferLoad (RVA 00061830),
// GAME::EmitterData::InternalBinaryRead (00067430) and
// GAME::CurveData::BinaryRead (00182F40). See docs/PFX.md.
//
//   u32 version == 101
//   repeat until the buffer is consumed:
//       string  emitterName
//       char[4] "PFX1"
//       u32     unknown        zero on every shipped emitter
//       u32     payloadSize    bytes from here to the end of this emitter --
//                              skipped by the loader, so it is an independent
//                              check on the walk
//       i32 n ; n x string     [0] texture, [1] shader
//       i32 n ; n x u32        booleans
//       i32 n ; n x i32        integers
//       i32 n ; n x f32        floats
//       i32 n ; n x curve
//
//   curve: f32 domain, f32 range, i32 pointCount, pointCount x { f32, f32 }
//
// An emitter is a property bag read back by index -- EmitterData::GetString,
// GetBoolean, GetInteger, GetFloat and GetCurve all take an int. Two of those
// indices are pinned by their setters and the rest are not, so this reports
// them by number. See docs/PFX.md for what the shipped editor says the
// parameter set is.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

struct PfxCurvePoint { float x{0}, y{0}; };

struct PfxCurve {
    float domain{0};      // CurveData::SetDomain
    float range{0};       // CurveData::SetRange
    std::vector<PfxCurvePoint> points;
    std::size_t offset{0};

    // The value range the points actually span, for the inspector.
    void bounds(float& minY, float& maxY) const;
};

struct PfxEmitter {
    std::string name;
    std::uint32_t unknown0{0};      // zero on every shipped emitter
    std::uint32_t payloadSize{0};   // declared; checked against the walk
    bool payloadSizeMatches{false};

    std::vector<std::string> strings;    // [0] texture, [1] shader
    std::vector<std::uint8_t> bools;
    std::vector<std::int32_t> ints;
    std::vector<float> floats;
    std::vector<PfxCurve> curves;

    std::size_t offset{0}, length{0};

    [[nodiscard]] const std::string& texture() const noexcept;
    [[nodiscard]] const std::string& shader() const noexcept;
};

struct ParticleEffect {
    bool valid{false};
    std::string error;

    std::uint32_t version{0};
    std::vector<PfxEmitter> emitters;

    std::size_t size{0};
    bool tiled{false};              // emitters accounted for the file exactly
    bool sizesMatch{false};         // every declared payloadSize agreed

    std::vector<std::string> references;   // textures and shaders, deduplicated

    [[nodiscard]] std::size_t curve_count() const noexcept;

    [[nodiscard]] std::string outline() const;   // emitters, properties, curves
    [[nodiscard]] std::string summary() const;   // header, counts and the checks
};

[[nodiscard]] ParticleEffect parse_pfx(std::span<const std::uint8_t> data);

// True when the payload looks like a .pfx: version 101 followed by a plausible
// length-prefixed name and the "PFX1" tag. There is no magic to test, so this
// is what identifies the format.
[[nodiscard]] bool is_pfx(std::span<const std::uint8_t> data);

}  // namespace gdarc
