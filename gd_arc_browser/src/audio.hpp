// Audio decoding and playback for archive payloads.
//
// Everything the game ships as sound is decoded to interleaved 16-bit PCM and
// played through waveOut, so playback no longer depends on what the system
// happens to have a codec for:
//
//   .wav   6,733 files, all RIFF/WAVE PCM. 6,544 are 16-bit, 187 are 24-bit
//          and 2 are 8-bit; the 24-bit ones are the reason this does its own
//          conversion rather than handing the buffer to PlaySound, which the
//          default wave mapper often refuses at that depth.
//   .ogg     134 files, all Ogg Vorbis, decoded by the vendored stb_vorbis.
//
// AudioOut streams from a pull callback on its own thread, so a clip can be
// paused, seeked and looped while it plays, and the same device serves the
// video player's soundtrack.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

struct WavInfo {
    bool valid{false};
    int channels{0};
    int sampleRate{0};
    int bitsPerSample{0};
    int format{0};              // WAVE_FORMAT_PCM etc
    std::uint32_t dataBytes{0};
    double seconds{0.0};
    std::string summary;        // human readable, for the preview pane
};

// Parses just the RIFF chunk headers; does not touch sample data.
[[nodiscard]] WavInfo probe_wav(std::span<const std::uint8_t> data);

struct AudioClip {
    int channels{0};
    int sampleRate{0};
    std::vector<std::int16_t> samples;   // interleaved
    std::string codec;                   // "PCM 24-bit", "Ogg Vorbis", ...
    std::string error;

    // Peak envelope for the waveform display: one min/max pair per bucket,
    // built once at decode time so painting never walks the samples.
    std::vector<std::int16_t> peakMin, peakMax;

    [[nodiscard]] bool valid() const noexcept { return channels > 0 && sampleRate > 0; }
    [[nodiscard]] std::size_t frames() const noexcept
    {
        return channels ? samples.size() / std::size_t(channels) : 0;
    }
    [[nodiscard]] double seconds() const noexcept
    {
        return sampleRate ? double(frames()) / sampleRate : 0.0;
    }
    [[nodiscard]] std::string summary() const;
};

// Sniffs RIFF/WAVE and OggS and decodes accordingly. On failure the returned
// clip is invalid and `error` says why.
[[nodiscard]] AudioClip decode_audio(std::span<const std::uint8_t> data);

// Decodes an Ogg Vorbis stream on its own. Exposed because the video player
// hands it a re-muxed Vorbis stream lifted out of a multiplexed Ogg file.
[[nodiscard]] AudioClip decode_vorbis(std::span<const std::uint8_t> data);

// A waveOut device fed by a pull callback running on a dedicated thread.
class AudioOut {
public:
    // Writes up to `frames` interleaved frames and returns how many it wrote.
    // A short write is treated as end of stream.
    using FillFn = std::function<std::size_t(std::int16_t* dst, std::size_t frames)>;

    AudioOut() = default;
    ~AudioOut();
    AudioOut(const AudioOut&) = delete;
    AudioOut& operator=(const AudioOut&) = delete;

    bool open(int channels, int sampleRate, FillFn fill);
    void close();

    void set_paused(bool p);
    [[nodiscard]] bool paused() const noexcept { return paused_.load(); }
    [[nodiscard]] bool open_device() const noexcept { return device_ != nullptr; }

    void set_volume(float v);                       // 0..1
    [[nodiscard]] float volume() const noexcept { return volume_.load(); }

    [[nodiscard]] const std::string& last_error() const noexcept { return error_; }

private:
    void thread_main();

    void* device_{nullptr};                          // HWAVEOUT
    void* event_{nullptr};                           // HANDLE
    void* thread_{nullptr};                          // HANDLE
    std::vector<std::vector<std::int16_t>> blocks_;
    std::vector<unsigned char> headers_;             // WAVEHDR storage
    FillFn fill_;
    int channels_{0};
    std::atomic<bool> paused_{false};
    std::atomic<bool> quit_{false};
    std::atomic<float> volume_{1.0f};
    std::string error_;
};

// A decoded clip plus a play cursor. Owns the device while it is playing.
class ClipPlayer {
public:
    ClipPlayer() = default;
    ~ClipPlayer();

    // Replaces whatever was loaded and stops playback.
    void load(AudioClip clip);
    void unload();

    void play();
    void pause();
    void toggle();
    void stop();                       // pause and rewind

    void seek_frames(std::size_t frame);
    void seek_fraction(double t);      // 0..1

    [[nodiscard]] bool has_clip() const noexcept { return clip_.valid(); }
    [[nodiscard]] bool playing() const;
    [[nodiscard]] bool finished() const noexcept { return finished_.load(); }
    [[nodiscard]] std::size_t position_frames() const noexcept { return cursor_.load(); }
    [[nodiscard]] double position_seconds() const noexcept;
    [[nodiscard]] double fraction() const noexcept;
    [[nodiscard]] const AudioClip& clip() const noexcept { return clip_; }

    void set_loop(bool l) noexcept { loop_.store(l); }
    [[nodiscard]] bool loop() const noexcept { return loop_.load(); }
    void set_volume(float v) { out_.set_volume(v); }
    [[nodiscard]] float volume() const noexcept { return out_.volume(); }

    [[nodiscard]] const std::string& last_error() const noexcept { return out_.last_error(); }

private:
    std::size_t fill(std::int16_t* dst, std::size_t frames);

    AudioOut out_;
    AudioClip clip_;
    mutable std::mutex mutex_;
    std::atomic<std::size_t> cursor_{0};
    std::atomic<bool> loop_{false};
    std::atomic<bool> finished_{false};
};

}  // namespace gdarc
