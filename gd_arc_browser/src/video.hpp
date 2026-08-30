// Ogg demuxing and Theora video decoding.
//
// The only video the game ships is video/Intro.ogg: 137 MB of Theora video and
// Vorbis audio multiplexed in an Ogg container, with an Ogg Skeleton stream in
// front (the "fishead"/"fisbone" packets), written by libtheora 0.27.
//
// Windows has no Theora codec and the game does not install one -- the engine
// carries its own -- so this decodes the format directly:
//
//   ogg.cpp      pages -> per-stream packets, the container layer only
//   theora.cpp   VP3.2 frame decoding: block coding, motion vectors, DCT
//                token unpacking, dequantisation, IDCT, reconstruction and
//                the loop filter
//   video.cpp    ties them together and converts Y'CbCr 4:2:0 to BGRA
//
// The Vorbis logical stream is lifted out of the same file and handed to the
// audio decoder, so a video plays with its soundtrack.

#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "audio.hpp"

namespace gdarc {

// ------------------------------------------------------------------- Ogg

// One logical stream's packets, in order, recovered from the page chain.
struct OggStream {
    std::uint32_t serial{0};
    std::string codec;                                  // "theora", "vorbis", ...
    std::vector<std::vector<std::uint8_t>> packets;
    std::vector<std::int64_t> granule;                  // page granule per packet
};

// Splits an Ogg bitstream into its logical streams. Pages with a bad capture
// pattern are skipped rather than aborting the parse, so a truncated tail
// costs the last page and nothing more.
[[nodiscard]] std::vector<OggStream> ogg_demux(std::span<const std::uint8_t> data,
                                               std::string& error);

// Rebuilds a single logical stream into a standalone Ogg file, which is what
// lets a general-purpose Vorbis decoder read one track out of a multiplexed
// file it would otherwise reject.
[[nodiscard]] std::vector<std::uint8_t> ogg_remux(const OggStream& s);

// ---------------------------------------------------------------- Theora

struct TheoraInfo {
    int width{0}, height{0};                // the visible picture
    int frameWidth{0}, frameHeight{0};      // padded to whole macroblocks
    int offsetX{0}, offsetY{0};             // where the picture sits in the frame
    int fpsNumerator{0}, fpsDenominator{0};
    int pixelFormat{0};                     // 0 = 4:2:0, 2 = 4:2:2, 3 = 4:4:4
    int versionMajor{0}, versionMinor{0}, versionSub{0};
    [[nodiscard]] double fps() const noexcept
    {
        return fpsDenominator ? double(fpsNumerator) / fpsDenominator : 0.0;
    }
};

// A decoded picture, in the planar form Theora produces.
struct YuvFrame {
    int width{0}, height{0};                // luma plane
    int chromaWidth{0}, chromaHeight{0};
    std::vector<std::uint8_t> y, cb, cr;
    // The planes are only allocated once a picture has actually been decoded,
    // so an initialised-but-never-fed decoder does not look like a frame.
    [[nodiscard]] bool valid() const noexcept
    {
        return width > 0 && height > 0 && !y.empty();
    }
};

class TheoraDecoder {
public:
    TheoraDecoder();
    ~TheoraDecoder();
    TheoraDecoder(const TheoraDecoder&) = delete;
    TheoraDecoder& operator=(const TheoraDecoder&) = delete;

    // Feeds the three setup packets (identification, comment, setup tables).
    // Returns false and fills `error` if any of them is malformed.
    bool init(const std::vector<std::vector<std::uint8_t>>& headerPackets, std::string& error);

    // Decodes one data packet on top of the reference frames held inside.
    // A packet must be fed in stream order; seeking means restarting from a
    // keyframe. Returns false on a packet the decoder cannot follow, in which
    // case the previous frame is left intact.
    bool decode(std::span<const std::uint8_t> packet, std::string& error);

    // True when the last packet fed was a keyframe.
    [[nodiscard]] bool was_keyframe() const noexcept;

    // Packets carrying no coded frame repeat the previous picture.
    [[nodiscard]] static bool is_header_packet(std::span<const std::uint8_t> packet) noexcept;
    [[nodiscard]] static bool is_keyframe_packet(std::span<const std::uint8_t> packet) noexcept;

    [[nodiscard]] const TheoraInfo& info() const noexcept;
    // The visible picture, cropped out of the padded frame.
    [[nodiscard]] const YuvFrame& frame() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ----------------------------------------------------------------- Video

struct VideoFrame {
    int width{0}, height{0};
    std::vector<std::uint32_t> pixels;      // BGRA, top-down
    double time{0.0};                       // presentation time, seconds
    [[nodiscard]] bool valid() const noexcept { return width > 0 && height > 0; }
};

// A demuxed video ready to play: random access by time, with the soundtrack
// already decoded.
class VideoStream {
public:
    // Takes its own copy of the video packets, so `data` need not outlive it.
    // Returns null and fills `error` on failure.
    [[nodiscard]] static std::unique_ptr<VideoStream> open(std::span<const std::uint8_t> data,
                                                           std::string& error);
    ~VideoStream();

    [[nodiscard]] int width() const noexcept { return info_.width; }
    [[nodiscard]] int height() const noexcept { return info_.height; }
    [[nodiscard]] double fps() const noexcept { return info_.fps(); }
    [[nodiscard]] double duration() const noexcept { return duration_; }
    [[nodiscard]] std::size_t frame_count() const noexcept { return frames_.size(); }
    [[nodiscard]] const TheoraInfo& info() const noexcept { return info_; }

    // The soundtrack, empty when the file carries no Vorbis stream.
    [[nodiscard]] AudioClip& audio() noexcept { return audio_; }

    // Decodes the frame containing time `t`. Decoding is sequential, so this
    // walks forward from the current position, or back to the preceding
    // keyframe when `t` is behind it. Returns false past the end.
    bool frame_at(double t, VideoFrame& out);

    // Presentation times of the keyframes, which are the only points a decode
    // can start from.
    [[nodiscard]] std::vector<double> keyframe_times() const;

    [[nodiscard]] std::string summary() const;
    [[nodiscard]] const std::string& warning() const noexcept { return warning_; }

private:
    VideoStream() = default;

    TheoraDecoder decoder_;
    TheoraInfo info_{};
    // The video packets, owned. Seeking replays from a keyframe, so every
    // packet has to stay available for the life of the stream.
    std::vector<std::vector<std::uint8_t>> frames_;
    std::vector<std::uint8_t> keyframes_;      // parallel flags
    AudioClip audio_;
    double duration_{0.0};
    std::size_t next_{0};              // index of the next packet to decode
    bool primed_{false};
    std::string warning_;
};

}  // namespace gdarc
