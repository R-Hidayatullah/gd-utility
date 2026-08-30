// Console harness: exercises the same arc.cpp / lz4_block.hpp the GUI uses, so
// the parser and decompressor can be verified without driving the window.
//
//   arctest <archive.arc>            summary + per-category counts
//   arctest <archive.arc> --verify   decompress every entry, check sizes
//   arctest <archive.arc> --cat <n>  dump entry n to stdout

#include "arc.hpp"
#include "mesh.hpp"
#include "shaderpack.hpp"
#include "texture.hpp"

#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <map>
#include <string>

using namespace gdarc;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::puts("usage: arctest <archive.arc> [--verify | --cat <index>]");
        return 2;
    }

    Archive a;
    if (!a.open(argv[1])) {
        std::printf("open failed: %s\n", a.last_error().c_str());
        return 1;
    }

    // --cat writes raw bytes to stdout, so the summary must not go there.
    if (argc >= 4 && std::wcscmp(argv[2], L"--cat") == 0) {
        const std::size_t idx = static_cast<std::size_t>(std::wcstoul(argv[3], nullptr, 10));
        if (idx >= a.entries().size()) { std::fputs("index out of range\n", stderr); return 1; }
        const auto& e = a.entries()[idx];
        const auto data = a.extract(e);
        std::fprintf(stderr, "%s : %zu bytes\n", e.name.c_str(), data.size());
        // Without this the CRT expands every 0x0A to CRLF and mangles the dump.
        ::_setmode(::_fileno(stdout), _O_BINARY);
        std::fwrite(data.data(), 1, data.size(), stdout);
        return 0;
    }

    const auto& h = a.header();
    std::printf("archive      : %s\n", a.path().string().c_str());
    std::printf("size         : %zu bytes\n", a.raw().size());
    std::printf("version      : %u\n", h.version);
    std::printf("fileCount    : %u  (live entries: %zu)\n", h.fileCount, a.entries().size());
    std::printf("chunkCount   : %u\n", h.chunkCount);
    std::printf("tocOffset    : 0x%X\n", h.tocOffset);

    const std::size_t tocEnd = std::size_t{h.tocOffset} + h.chunkTableSize +
                               h.nameTableSize + std::size_t{h.fileCount} * kEntryDiskSize;
    std::printf("toc ends at  : 0x%zX  -> %s\n", tocEnd,
                tocEnd == a.raw().size() ? "EXACT (matches EOF)" : "MISMATCH");

    std::map<std::string, std::size_t> cats;
    for (const auto& e : a.entries()) cats[std::string(category_name(classify(e.name)))]++;
    std::puts("\ncategories:");
    for (const auto& [k, v] : cats) std::printf("  %-18s %6zu\n", k.c_str(), v);

    if (argc >= 3 && std::wcscmp(argv[2], L"--verify") == 0) {
        std::size_t ok = 0, bad = 0;
        unsigned long long total = 0;
        for (const auto& e : a.entries()) {
            const auto data = a.extract(e);
            if (data.size() == e.decompressedSize) { ++ok; total += data.size(); }
            else {
                ++bad;
                if (bad <= 10)
                    std::printf("  FAIL %s: got %zu want %u\n",
                                e.name.c_str(), data.size(), e.decompressedSize);
            }
        }
        std::printf("\nverify: %zu ok, %zu failed, %llu bytes decompressed\n", ok, bad, total);
        return bad ? 1 : 0;
    }

    // --assets parses every mesh, shader and texture in the archive, which is
    // the real regression test for the format work.
    if (argc >= 3 && std::wcscmp(argv[2], L"--assets") == 0) {
        std::size_t msh = 0, mshBad = 0, mshEmpty = 0, ssh = 0, sshNoDx11 = 0, tex = 0, texBad = 0;
        std::size_t tris = 0, dxbc = 0;
        std::string firstErr;

        for (const auto& e : a.entries()) {
            std::string lower = e.name;
            for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
            const auto data = a.extract(e);
            if (data.empty()) continue;

            if (lower.ends_with(".msh")) {
                ++msh;
                const Mesh m = parse_msh(data);
                if (!m.valid) {
                    if (m.empty) {
                        ++mshEmpty;          // deliberately geometry-less
                    } else {
                        ++mshBad;
                        if (firstErr.empty()) firstErr = e.name + ": " + m.error;
                    }
                } else {
                    tris += m.indices.size() / 3;
                }
            } else if (lower.ends_with(".ssh")) {
                ++ssh;
                const ShaderPack p = parse_ssh(data);
                if (!p.valid || p.d3d11.empty()) ++sshNoDx11;
                dxbc += p.d3d11.size();
            } else if (lower.ends_with(".tex")) {
                ++tex;
                std::string err;
                if (!decode_texture(data, err).valid()) {
                    ++texBad;
                    if (firstErr.empty()) firstErr = e.name + ": " + err;
                }
            }
        }
        std::printf("\nassets:\n");
        std::printf("  meshes   %6zu  failed %zu  empty %zu  (%zu triangles)\n",
                    msh, mshBad, mshEmpty, tris);
        std::printf("  shaders  %6zu  without DirectX11 %zu   (%zu DXBC blobs)\n",
                    ssh, sshNoDx11, dxbc);
        std::printf("  textures %6zu  failed %zu\n", tex, texBad);
        if (!firstErr.empty()) std::printf("  first error: %s\n", firstErr.c_str());
        return (mshBad || texBad) ? 1 : 0;
    }

    std::puts("\nfirst entries:");
    for (std::size_t i = 0; i < a.entries().size() && i < 8; ++i) {
        const auto& e = a.entries()[i];
        std::printf("  [%3zu] type=%u off=0x%-8X %8u -> %-8u chunks=%u@%-5u %s\n",
                    i, e.type, e.offset, e.compressedSize, e.decompressedSize,
                    e.chunkCount, e.chunkIndex, e.name.c_str());
    }
    return 0;
}
