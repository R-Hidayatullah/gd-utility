#include "audio.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>

#include "third_party/stb_vorbis.h"

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using s16 = std::int16_t;

// Four 32 ms blocks: short enough that pause and seek feel immediate, long
// enough that the refill thread is nowhere near the wire.
constexpr int kBlocks = 4;
constexpr int kBlockMs = 32;

// A decoded clip is held whole in memory, so refuse anything absurd rather than
// trying to allocate it. The largest thing the game ships decodes to ~60 MB.
constexpr std::size_t kMaxSamples = 512u * 1024 * 1024 / sizeof(s16);

u32 rd32(const u8* p) noexcept
{
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

std::uint16_t rd16(const u8* p) noexcept
{
    return std::uint16_t(u32(p[0]) | (u32(p[1]) << 8));
}

const char* format_name(int tag)
{
    switch (tag) {
        case 1:  return "PCM";
        case 2:  return "ADPCM";
        case 3:  return "IEEE float";
        case 6:  return "A-law";
        case 7:  return "mu-law";
        case 17: return "IMA ADPCM";
        case 85: return "MP3";
        case 0xFFFE: return "extensible";
        default: return "unknown";
    }
}

s16 clamp_to_s16(float v) noexcept
{
    const float s = v * 32767.0f;
    if (s >= 32767.0f) return 32767;
    if (s <= -32768.0f) return -32768;
    return s16(std::lrintf(s));
}

// Builds the min/max envelope the waveform display draws from.
void build_peaks(AudioClip& c)
{
    constexpr std::size_t kBuckets = 4096;
    const std::size_t frames = c.frames();
    if (!frames || !c.channels) return;

    const std::size_t buckets = std::min(kBuckets, frames);
    c.peakMin.assign(buckets, 0);
    c.peakMax.assign(buckets, 0);

    for (std::size_t b = 0; b < buckets; ++b) {
        const std::size_t begin = frames * b / buckets;
        const std::size_t end = std::max(begin + 1, frames * (b + 1) / buckets);
        s16 lo = 32767, hi = -32768;
        for (std::size_t f = begin; f < end && f < frames; ++f) {
            // The envelope is a mono summary: take the extremes over channels.
            for (int ch = 0; ch < c.channels; ++ch) {
                const s16 s = c.samples[f * std::size_t(c.channels) + std::size_t(ch)];
                lo = std::min(lo, s);
                hi = std::max(hi, s);
            }
        }
        c.peakMin[b] = lo;
        c.peakMax[b] = hi;
    }
}

AudioClip decode_wav(std::span<const u8> d)
{
    AudioClip c;

    const WavInfo info = probe_wav(d);
    if (!info.valid) { c.error = "not a readable RIFF/WAVE file"; return c; }
    if (info.format != 1 && info.format != 3 && info.format != 0xFFFE) {
        c.error = std::format("unsupported WAVE codec {} ({})", format_name(info.format),
                              info.format);
        return c;
    }
    if (info.channels < 1 || info.channels > 8) {
        c.error = std::format("unsupported channel count {}", info.channels);
        return c;
    }

    // Find the data chunk again, this time for its bytes.
    std::span<const u8> pcm;
    std::size_t off = 12;
    while (off + 8 <= d.size()) {
        const u32 sz = rd32(d.data() + off + 4);
        const std::size_t body = off + 8;
        if (sz > d.size() - body) break;
        if (std::memcmp(d.data() + off, "data", 4) == 0) { pcm = d.subspan(body, sz); break; }
        off = body + sz + (sz & 1);
    }
    if (pcm.empty()) { c.error = "WAVE file has no data chunk"; return c; }

    const int bytes = info.bitsPerSample / 8;
    if (bytes < 1 || bytes > 4) {
        c.error = std::format("unsupported bit depth {}", info.bitsPerSample);
        return c;
    }

    const std::size_t total = pcm.size() / std::size_t(bytes);
    if (total > kMaxSamples) { c.error = "clip is too large to decode"; return c; }

    c.channels = info.channels;
    c.sampleRate = info.sampleRate;
    c.samples.resize(total);

    const bool isFloat = info.format == 3;
    for (std::size_t i = 0; i < total; ++i) {
        const u8* p = pcm.data() + i * std::size_t(bytes);
        switch (bytes) {
            case 1:  // 8-bit PCM is unsigned and centred on 128
                c.samples[i] = s16((int(p[0]) - 128) * 256);
                break;
            case 2:
                c.samples[i] = s16(std::uint16_t(p[0] | (p[1] << 8)));
                break;
            case 3:  // 24-bit, little endian, keep the top 16 bits
                c.samples[i] = s16(std::uint16_t(p[1] | (p[2] << 8)));
                break;
            default:
                if (isFloat) {
                    float f;
                    const u32 v = rd32(p);
                    std::memcpy(&f, &v, 4);
                    c.samples[i] = clamp_to_s16(f);
                } else {
                    c.samples[i] = s16(std::uint16_t(p[2] | (p[3] << 8)));
                }
                break;
        }
    }

    c.codec = isFloat ? std::format("IEEE float {}-bit", info.bitsPerSample)
                      : std::format("PCM {}-bit", info.bitsPerSample);
    build_peaks(c);
    return c;
}

}  // namespace

WavInfo probe_wav(std::span<const u8> d)
{
    WavInfo info;
    if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0 ||
        std::memcmp(d.data() + 8, "WAVE", 4) != 0) {
        return info;
    }

    // Walk the chunk list rather than assuming fmt is first and 16 bytes long.
    std::size_t off = 12;
    bool haveFmt = false;
    while (off + 8 <= d.size()) {
        const char* id = reinterpret_cast<const char*>(d.data() + off);
        const u32 sz = rd32(d.data() + off + 4);
        const std::size_t body = off + 8;
        if (sz > d.size() - body) break;

        if (std::memcmp(id, "fmt ", 4) == 0 && sz >= 16) {
            info.format = rd16(d.data() + body);
            info.channels = rd16(d.data() + body + 2);
            info.sampleRate = int(rd32(d.data() + body + 4));
            info.bitsPerSample = rd16(d.data() + body + 14);
            // WAVE_FORMAT_EXTENSIBLE hides the real tag in the first two bytes
            // of its GUID; without this a 24-bit extensible file reads as an
            // unknown codec and gets refused.
            if (info.format == 0xFFFE && sz >= 40) info.format = rd16(d.data() + body + 24);
            haveFmt = true;
        } else if (std::memcmp(id, "data", 4) == 0) {
            info.dataBytes = sz;
        }
        off = body + sz + (sz & 1);         // chunks are word aligned
    }

    if (!haveFmt) return info;
    info.valid = true;

    const int bytesPerSec = info.sampleRate * info.channels * std::max(1, info.bitsPerSample / 8);
    if (bytesPerSec > 0) info.seconds = double(info.dataBytes) / bytesPerSec;

    info.summary = std::format(
        "codec        : {} ({})\n"
        "channels     : {}\n"
        "sample rate  : {} Hz\n"
        "bit depth    : {}\n"
        "data         : {} bytes\n"
        "duration     : {:.2f} s",
        format_name(info.format), info.format, info.channels,
        info.sampleRate, info.bitsPerSample, info.dataBytes, info.seconds);
    return info;
}

AudioClip decode_vorbis(std::span<const u8> d)
{
    AudioClip c;
    if (d.size() > std::size_t(INT_MAX)) { c.error = "Vorbis stream is too large"; return c; }

    int channels = 0, rate = 0;
    short* out = nullptr;
    const int frames = stb_vorbis_decode_memory(d.data(), int(d.size()), &channels, &rate, &out);
    if (frames < 0 || !out) {
        c.error = "the Vorbis stream did not decode";
        if (out) std::free(out);
        return c;
    }
    if (channels < 1 || rate < 1) {
        std::free(out);
        c.error = "the Vorbis stream declares no channels or sample rate";
        return c;
    }

    const std::size_t total = std::size_t(frames) * std::size_t(channels);
    if (total > kMaxSamples) {
        std::free(out);
        c.error = "clip is too large to decode";
        return c;
    }

    c.channels = channels;
    c.sampleRate = rate;
    c.samples.assign(out, out + total);
    std::free(out);

    c.codec = "Ogg Vorbis";
    build_peaks(c);
    return c;
}

AudioClip decode_audio(std::span<const u8> d)
{
    if (d.size() >= 12 && std::memcmp(d.data(), "RIFF", 4) == 0 &&
        std::memcmp(d.data() + 8, "WAVE", 4) == 0) {
        return decode_wav(d);
    }
    if (d.size() >= 4 && std::memcmp(d.data(), "OggS", 4) == 0) return decode_vorbis(d);

    AudioClip c;
    c.error = "not a RIFF/WAVE or Ogg stream";
    return c;
}

std::string AudioClip::summary() const
{
    if (!valid()) return error;
    return std::format(
        "codec        : {}\n"
        "channels     : {}\n"
        "sample rate  : {} Hz\n"
        "frames       : {}\n"
        "duration     : {:.2f} s",
        codec, channels, sampleRate, frames(), seconds());
}

// ---------------------------------------------------------------- AudioOut

AudioOut::~AudioOut() { close(); }

bool AudioOut::open(int channels, int sampleRate, FillFn fill)
{
    close();
    error_.clear();
    if (channels < 1 || channels > 8 || sampleRate < 1000 || !fill) {
        error_ = "invalid audio format";
        return false;
    }

    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = WORD(channels);
    wf.nSamplesPerSec = DWORD(sampleRate);
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = WORD(channels * 2);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;

    event_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event_) { error_ = "could not create the audio event"; return false; }

    HWAVEOUT dev = nullptr;
    const MMRESULT rc = ::waveOutOpen(&dev, WAVE_MAPPER, &wf,
                                      reinterpret_cast<DWORD_PTR>(event_), 0, CALLBACK_EVENT);
    if (rc != MMSYSERR_NOERROR) {
        ::CloseHandle(static_cast<HANDLE>(event_));
        event_ = nullptr;
        error_ = std::format("waveOutOpen failed ({})", int(rc));
        return false;
    }
    device_ = dev;
    channels_ = channels;
    fill_ = std::move(fill);
    paused_.store(false);
    quit_.store(false);

    const std::size_t framesPerBlock = std::size_t(sampleRate) * kBlockMs / 1000;
    blocks_.assign(kBlocks, std::vector<s16>(framesPerBlock * std::size_t(channels), 0));
    headers_.assign(sizeof(WAVEHDR) * kBlocks, 0);

    for (int i = 0; i < kBlocks; ++i) {
        auto* h = reinterpret_cast<WAVEHDR*>(headers_.data()) + i;
        h->lpData = reinterpret_cast<LPSTR>(blocks_[std::size_t(i)].data());
        h->dwBufferLength = DWORD(blocks_[std::size_t(i)].size() * sizeof(s16));
        ::waveOutPrepareHeader(dev, h, sizeof(WAVEHDR));
        h->dwFlags |= WHDR_DONE;         // so the thread claims it on the first pass
    }

    thread_ = ::CreateThread(
        nullptr, 0,
        [](LPVOID p) -> DWORD { static_cast<AudioOut*>(p)->thread_main(); return 0; },
        this, 0, nullptr);
    if (!thread_) {
        error_ = "could not start the audio thread";
        close();
        return false;
    }
    return true;
}

void AudioOut::thread_main()
{
    auto* dev = static_cast<HWAVEOUT>(device_);
    auto* hdrs = reinterpret_cast<WAVEHDR*>(headers_.data());

    while (!quit_.load()) {
        bool queued = false;
        for (int i = 0; i < kBlocks && !quit_.load(); ++i) {
            WAVEHDR& h = hdrs[i];
            if (!(h.dwFlags & WHDR_DONE)) continue;

            auto& buf = blocks_[std::size_t(i)];
            const std::size_t frames = buf.size() / std::size_t(channels_);

            std::size_t got = 0;
            if (!paused_.load()) got = fill_(buf.data(), frames);
            if (got < frames)
                std::fill(buf.begin() + std::ptrdiff_t(got * std::size_t(channels_)),
                          buf.end(), s16(0));

            // Volume is applied here rather than through waveOutSetVolume,
            // which is a per-device control the user may share with other apps.
            const float vol = volume_.load();
            if (vol < 0.999f) {
                for (s16& s : buf) s = s16(std::lrintf(float(s) * vol));
            }

            h.dwFlags &= ~WHDR_DONE;
            h.dwBufferLength = DWORD(buf.size() * sizeof(s16));
            if (::waveOutWrite(dev, &h, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                h.dwFlags |= WHDR_DONE;
                break;
            }
            queued = true;
        }
        // Every block is still in flight (or the write failed): wait for one to
        // come back rather than spinning.
        if (!queued) ::WaitForSingleObject(static_cast<HANDLE>(event_), 100);
    }
}

void AudioOut::close()
{
    if (thread_) {
        quit_.store(true);
        ::SetEvent(static_cast<HANDLE>(event_));
        ::WaitForSingleObject(static_cast<HANDLE>(thread_), 2000);
        ::CloseHandle(static_cast<HANDLE>(thread_));
        thread_ = nullptr;
    }
    if (device_) {
        auto* dev = static_cast<HWAVEOUT>(device_);
        ::waveOutReset(dev);
        if (!headers_.empty()) {
            auto* hdrs = reinterpret_cast<WAVEHDR*>(headers_.data());
            for (int i = 0; i < kBlocks; ++i) ::waveOutUnprepareHeader(dev, &hdrs[i], sizeof(WAVEHDR));
        }
        ::waveOutClose(dev);
        device_ = nullptr;
    }
    if (event_) {
        ::CloseHandle(static_cast<HANDLE>(event_));
        event_ = nullptr;
    }
    blocks_.clear();
    headers_.clear();
    fill_ = nullptr;
    channels_ = 0;
    quit_.store(false);
}

void AudioOut::set_paused(bool p) { paused_.store(p); }

void AudioOut::set_volume(float v) { volume_.store(std::clamp(v, 0.0f, 1.0f)); }

// -------------------------------------------------------------- ClipPlayer

ClipPlayer::~ClipPlayer() { out_.close(); }

void ClipPlayer::load(AudioClip clip)
{
    out_.close();
    {
        std::lock_guard lock(mutex_);
        clip_ = std::move(clip);
    }
    cursor_.store(0);
    finished_.store(false);
}

void ClipPlayer::unload()
{
    out_.close();
    std::lock_guard lock(mutex_);
    clip_ = AudioClip{};
    cursor_.store(0);
    finished_.store(false);
}

std::size_t ClipPlayer::fill(s16* dst, std::size_t frames)
{
    std::lock_guard lock(mutex_);
    const std::size_t total = clip_.frames();
    if (!total) return 0;

    const std::size_t ch = std::size_t(clip_.channels);
    std::size_t written = 0;
    std::size_t pos = cursor_.load();

    while (written < frames) {
        if (pos >= total) {
            if (!loop_.load()) { finished_.store(true); break; }
            pos = 0;
        }
        const std::size_t run = std::min(frames - written, total - pos);
        std::memcpy(dst + written * ch, clip_.samples.data() + pos * ch, run * ch * sizeof(s16));
        written += run;
        pos += run;
    }

    cursor_.store(pos);
    return written;
}

void ClipPlayer::play()
{
    if (!clip_.valid()) return;
    if (finished_.load() || position_frames() >= clip_.frames()) {
        cursor_.store(0);
        finished_.store(false);
    }
    if (!out_.open_device()) {
        out_.open(clip_.channels, clip_.sampleRate,
                  [this](s16* dst, std::size_t n) { return fill(dst, n); });
    }
    out_.set_paused(false);
}

void ClipPlayer::pause() { out_.set_paused(true); }

void ClipPlayer::toggle()
{
    if (playing()) pause(); else play();
}

void ClipPlayer::stop()
{
    out_.close();
    cursor_.store(0);
    finished_.store(false);
}

void ClipPlayer::seek_frames(std::size_t frame)
{
    const std::size_t total = clip_.frames();
    cursor_.store(total ? std::min(frame, total) : 0);
    if (frame < total) finished_.store(false);
}

void ClipPlayer::seek_fraction(double t)
{
    seek_frames(std::size_t(std::clamp(t, 0.0, 1.0) * double(clip_.frames())));
}

bool ClipPlayer::playing() const
{
    return out_.open_device() && !out_.paused() && !finished_.load();
}

double ClipPlayer::position_seconds() const noexcept
{
    return clip_.sampleRate ? double(cursor_.load()) / clip_.sampleRate : 0.0;
}

double ClipPlayer::fraction() const noexcept
{
    const std::size_t total = clip_.frames();
    return total ? double(cursor_.load()) / double(total) : 0.0;
}

}  // namespace gdarc
