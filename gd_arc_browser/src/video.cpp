// Ties the Ogg demuxer, the Theora decoder and the Vorbis decoder together
// into something the player pane can scrub through.

#include "video.hpp"

#include <algorithm>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

using u8 = std::uint8_t;

// Theora's colour conversion is the ITU-R BT.601 one, on studio-swing input:
// luma runs 16..235 and chroma 16..240, so both are expanded before the matrix.
inline int clamp8(int v) noexcept { return v < 0 ? 0 : (v > 255 ? 255 : v); }

void yuv420_to_bgra(const YuvFrame& f, int width, int height, std::vector<std::uint32_t>& out)
{
    out.assign(std::size_t(width) * std::size_t(height), 0xFF000000u);
    if (f.y.empty()) return;

    for (int y = 0; y < height; ++y) {
        const u8* rowY = f.y.data() + std::size_t(y) * std::size_t(f.width);
        const std::size_t cy = std::size_t(y * f.chromaHeight / std::max(1, f.height));
        const u8* rowU = f.cb.data() + cy * std::size_t(f.chromaWidth);
        const u8* rowV = f.cr.data() + cy * std::size_t(f.chromaWidth);
        std::uint32_t* dst = out.data() + std::size_t(y) * std::size_t(width);

        for (int x = 0; x < width; ++x) {
            const int cx = x * f.chromaWidth / std::max(1, f.width);
            const int Y = (int(rowY[x]) - 16) * 298;
            const int U = int(rowU[cx]) - 128;
            const int V = int(rowV[cx]) - 128;

            const int r = clamp8((Y + 409 * V + 128) >> 8);
            const int g = clamp8((Y - 100 * U - 208 * V + 128) >> 8);
            const int b = clamp8((Y + 516 * U + 128) >> 8);
            dst[x] = 0xFF000000u | std::uint32_t(r << 16) | std::uint32_t(g << 8) | std::uint32_t(b);
        }
    }
}

}  // namespace

VideoStream::~VideoStream() = default;

std::unique_ptr<VideoStream> VideoStream::open(std::span<const u8> data, std::string& error)
{
    error.clear();

    std::string demuxError;
    std::vector<OggStream> streams = ogg_demux(data, demuxError);
    if (streams.empty()) {
        error = demuxError.empty() ? "not an Ogg bitstream" : demuxError;
        return nullptr;
    }

    OggStream* theora = nullptr;
    const OggStream* vorbis = nullptr;
    for (OggStream& s : streams) {
        if (!theora && s.codec == "theora") theora = &s;
        if (!vorbis && s.codec == "vorbis") vorbis = &s;
    }
    if (!theora) {
        error = "the Ogg file carries no Theora video stream";
        return nullptr;
    }

    auto v = std::unique_ptr<VideoStream>(new VideoStream());
    if (!demuxError.empty()) v->warning_ = demuxError;

    // The three setup packets come first; everything after them is a frame.
    std::vector<std::vector<u8>> headers;
    std::size_t firstData = 0;
    for (std::size_t i = 0; i < theora->packets.size(); ++i) {
        if (!TheoraDecoder::is_header_packet(theora->packets[i])) { firstData = i; break; }
        headers.push_back(theora->packets[i]);
        firstData = i + 1;
    }
    if (headers.size() < 3) {
        error = "the Theora stream is missing its setup headers";
        return nullptr;
    }

    std::string initError;
    if (!v->decoder_.init(headers, initError)) {
        error = std::format("Theora setup headers: {}", initError);
        return nullptr;
    }
    v->info_ = v->decoder_.info();

    v->frames_.reserve(theora->packets.size() - firstData);
    v->keyframes_.reserve(theora->packets.size() - firstData);
    for (std::size_t i = firstData; i < theora->packets.size(); ++i) {
        auto& p = theora->packets[i];
        v->keyframes_.push_back(u8(TheoraDecoder::is_keyframe_packet(p)));
        v->frames_.push_back(std::move(p));
    }
    if (v->frames_.empty()) {
        error = "the Theora stream carries no frames";
        return nullptr;
    }

    const double fps = v->info_.fps();
    v->duration_ = fps > 0 ? double(v->frames_.size()) / fps : 0.0;

    // The soundtrack lives in a separate logical stream that a plain Vorbis
    // decoder will not read out of a multiplexed file, so rebuild it as its own
    // Ogg bitstream first.
    if (vorbis) {
        AudioClip clip = decode_vorbis(ogg_remux(*vorbis));
        if (clip.valid()) {
            // Prefer the soundtrack's own length: it is sample-accurate, where
            // the frame count is only as good as the declared frame rate.
            if (clip.seconds() > 0) v->duration_ = clip.seconds();
            v->audio_ = std::move(clip);
        } else if (v->warning_.empty()) {
            v->warning_ = "the soundtrack did not decode: " + clip.error;
        }
    }

    return v;
}

bool VideoStream::frame_at(double t, VideoFrame& out)
{
    if (frames_.empty()) return false;

    const double fps = info_.fps();
    const std::size_t want = fps > 0
        ? std::min(frames_.size() - 1, std::size_t(std::max(0.0, t) * fps))
        : 0;

    // Theora frames are differential, so the target can only be reached by
    // decoding forward. Going backwards -- or starting cold -- means rewinding
    // to the keyframe at or before it and replaying from there.
    if (!primed_ || want + 1 < next_) {
        std::size_t key = 0;
        for (std::size_t i = want + 1; i-- > 0;) {
            if (keyframes_[i]) { key = i; break; }
        }
        next_ = key;
        primed_ = true;
    }

    std::string err;
    while (next_ <= want) {
        if (!decoder_.decode(frames_[next_], err)) {
            if (warning_.empty())
                warning_ = std::format("frame {} did not decode: {}", next_, err);
            ++next_;
            break;
        }
        ++next_;
    }

    const YuvFrame& f = decoder_.frame();
    if (!f.valid()) return false;

    out.width = info_.width;
    out.height = info_.height;
    out.time = fps > 0 ? double(want) / fps : 0.0;
    yuv420_to_bgra(f, out.width, out.height, out.pixels);
    return true;
}

std::vector<double> VideoStream::keyframe_times() const
{
    std::vector<double> out;
    const double fps = info_.fps();
    if (fps <= 0) return out;
    for (std::size_t i = 0; i < keyframes_.size(); ++i)
        if (keyframes_[i]) out.push_back((double(i) + 0.5) / fps);   // mid-frame, so a seek lands on it
    return out;
}

std::string VideoStream::summary() const
{
    std::string s = std::format(
        "codec        : Theora {}.{}.{}\n"
        "picture      : {} x {}\n"
        "coded frame  : {} x {} (offset {},{})\n"
        "frame rate   : {}/{} = {:.3f} fps\n"
        "chroma       : {}\n"
        "frames       : {}\n"
        "duration     : {:.2f} s\n",
        info_.versionMajor, info_.versionMinor, info_.versionSub,
        info_.width, info_.height, info_.frameWidth, info_.frameHeight,
        info_.offsetX, info_.offsetY,
        info_.fpsNumerator, info_.fpsDenominator, info_.fps(),
        info_.pixelFormat == 0 ? "4:2:0" : (info_.pixelFormat == 2 ? "4:2:2" : "4:4:4"),
        frames_.size(), duration_);

    if (audio_.valid())
        s += std::format("soundtrack   : {}, {} Hz, {} ch, {:.2f} s\n", audio_.codec,
                         audio_.sampleRate, audio_.channels, audio_.seconds());
    else
        s += "soundtrack   : none\n";

    if (!warning_.empty()) s += std::format("\nnote         : {}\n", warning_);
    return s;
}

}  // namespace gdarc
