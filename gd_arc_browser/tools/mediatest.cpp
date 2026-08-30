// Exercises the audio and video decoders over real assets.
//
//   mediatest <game root>            decode every .wav and .ogg in every archive
//   mediatest --video <file.ogg>     demux and report a Theora file
//
// The archive sweep is the regression test for audio: it decodes each payload
// in full and checks that the frame count, rate and channel count are sane,
// which is what catches a bit-depth conversion going wrong.

#include "arc.hpp"
#include "audio.hpp"
#include "video.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <cstdio>
#include <cstring>
#include <format>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace gdarc;
namespace fs = std::filesystem;

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::uint8_t> slurp(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return {};
    const std::streamoff n = f.tellg();
    f.seekg(0);
    std::vector<std::uint8_t> d(std::size_t(n < 0 ? std::streamoff{0} : n));
    f.read(reinterpret_cast<char*>(d.data()), std::streamsize(d.size()));
    return d;
}

int report_video(const fs::path& path)
{
    const auto data = slurp(path);
    if (data.empty()) { std::printf("could not read %s\n", path.string().c_str()); return 1; }
    std::printf("file        : %s (%zu bytes)\n\n", path.string().c_str(), data.size());

    std::string demuxError;
    const auto streams = ogg_demux(data, demuxError);
    std::printf("logical streams: %zu%s%s\n", streams.size(),
                demuxError.empty() ? "" : "   note: ", demuxError.c_str());
    for (const auto& s : streams)
        std::printf("   serial 0x%08X  %-10s %6zu packets\n", s.serial, s.codec.c_str(),
                    s.packets.size());

    std::string error;
    auto v = VideoStream::open(data, error);
    if (!v) { std::printf("\nvideo open failed: %s\n", error.c_str()); return 1; }
    std::printf("\n%s", v->summary().c_str());

    VideoFrame frame;
    const bool got = v->frame_at(0.0, frame);
    std::printf("\nfirst frame : %s\n", got ? "decoded" : "not decoded");
    if (!v->warning().empty()) std::printf("warning     : %s\n", v->warning().c_str());
    return got ? 0 : 1;
}

// Decodes up to `count` frames spread across the file and writes each to a PNG,
// which is the only way to tell a decoder that runs from one that is right.
int dump_frames(const fs::path& path, int count, const fs::path& outDir, bool keyframesOnly)
{
    const auto data = slurp(path);
    if (data.empty()) { std::printf("could not read %s\n", path.string().c_str()); return 1; }

    std::string error;
    auto v = VideoStream::open(data, error);
    if (!v) { std::printf("video open failed: %s\n", error.c_str()); return 1; }
    fs::create_directories(outDir);

    std::printf("%s\n", v->summary().c_str());

    // Keyframes decode from a cold start with no motion compensation, so a
    // broken picture there points at the intra path rather than the inter one.
    const std::vector<double> keys = v->keyframe_times();
    std::printf("keyframes    : %zu\n\n", keys.size());

    int written = 0;
    for (int i = 0; i < count; ++i) {
        double t = v->duration() * double(i) / double(std::max(1, count));
        if (keyframesOnly && !keys.empty())
            t = keys[keys.size() - 1 - std::size_t(i) * keys.size() / std::size_t(std::max(1, count))];
        VideoFrame frame;
        if (!v->frame_at(t, frame)) { std::printf("  t=%.2f  no frame\n", t); continue; }

        // The frame is BGRA; stb wants RGBA, so swap as it is copied out.
        std::vector<std::uint8_t> rgba(std::size_t(frame.width) * std::size_t(frame.height) * 4);
        for (std::size_t k = 0; k < frame.pixels.size(); ++k) {
            const std::uint32_t p = frame.pixels[k];
            rgba[k * 4 + 0] = std::uint8_t(p >> 16);
            rgba[k * 4 + 1] = std::uint8_t(p >> 8);
            rgba[k * 4 + 2] = std::uint8_t(p);
            rgba[k * 4 + 3] = 255;
        }
        const std::string out = (outDir / std::format("frame_{:03}.png", i)).string();
        if (::stbi_write_png(out.c_str(), frame.width, frame.height, 4, rgba.data(),
                             frame.width * 4)) {
            std::printf("  t=%7.2f s  ->  %s\n", t, out.c_str());
            ++written;
        }
    }
    if (!v->warning().empty()) std::printf("warning: %s\n", v->warning().c_str());
    return written ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: mediatest <game root> | mediatest --video <file.ogg>");
        return 2;
    }
    if (std::wcscmp(argv[1], L"--video") == 0) {
        if (argc < 3) { std::puts("--video needs a path"); return 2; }
        return report_video(fs::path(argv[2]));
    }
    if (std::wcscmp(argv[1], L"--keyframes") == 0) {
        if (argc < 5) { std::puts("--keyframes <file.ogg> <count> <outdir>"); return 2; }
        return dump_frames(fs::path(argv[2]), int(std::wcstol(argv[3], nullptr, 10)),
                           fs::path(argv[4]), true);
    }
    if (std::wcscmp(argv[1], L"--frames") == 0) {
        if (argc < 5) { std::puts("--frames <file.ogg> <count> <outdir>"); return 2; }
        return dump_frames(fs::path(argv[2]), int(std::wcstol(argv[3], nullptr, 10)),
                           fs::path(argv[4]), false);
    }

    std::vector<fs::path> archives;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(argv[1], ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && lower(it->path().extension().string()) == ".arc")
            archives.push_back(it->path());
    }

    std::map<std::string, std::size_t> byCodec;
    std::map<std::string, std::size_t> failures;
    std::string firstFailure;
    std::size_t ok = 0, bad = 0;
    double totalSeconds = 0;

    for (const auto& p : archives) {
        Archive a;
        if (!a.open(p.wstring().c_str())) continue;
        for (const auto& e : a.entries()) {
            const std::string ext = lower(fs::path(e.name).extension().string());
            if (ext != ".wav" && ext != ".ogg") continue;

            const auto data = a.extract(e);
            const AudioClip clip = decode_audio(data);
            if (!clip.valid() || clip.frames() == 0) {
                ++bad;
                failures[clip.error.empty() ? "produced no frames" : clip.error]++;
                if (firstFailure.empty()) firstFailure = e.name;
                continue;
            }
            ++ok;
            byCodec[clip.codec]++;
            totalSeconds += clip.seconds();
        }
        std::printf("  %-34s done\n", p.filename().string().c_str());
        std::fflush(stdout);
    }

    std::printf("\ndecoded : %zu ok, %zu failed, %.1f minutes of audio\n",
                ok, bad, totalSeconds / 60.0);
    std::puts("by codec:");
    for (const auto& [k, n] : byCodec) std::printf("   %-20s %6zu\n", k.c_str(), n);
    if (bad) {
        std::puts("failures:");
        for (const auto& [k, n] : failures) std::printf("   %6zu  %s\n", n, k.c_str());
        std::printf("   first: %s\n", firstFailure.c_str());
    }
    return bad ? 1 : 0;
}
