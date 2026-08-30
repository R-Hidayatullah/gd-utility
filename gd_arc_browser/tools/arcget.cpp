// Extracts entries whose path contains a substring, into a directory.
//
//   arcget <archive.arc> <substring> <outdir> [max]

#include "arc.hpp"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

using namespace gdarc;
namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 4) { std::puts("usage: arcget <archive> <substring> <outdir> [max]"); return 2; }

    Archive a;
    if (!a.open(argv[1])) { std::printf("open failed: %s\n", a.last_error().c_str()); return 1; }

    char needle[512]{};
    ::WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, needle, sizeof needle - 1, nullptr, nullptr);
    char outdir[512]{};
    ::WideCharToMultiByte(CP_UTF8, 0, argv[3], -1, outdir, sizeof outdir - 1, nullptr, nullptr);
    const std::size_t maxN = argc >= 5 ? std::wcstoul(argv[4], nullptr, 10) : 8;

    fs::create_directories(outdir);
    std::size_t n = 0;
    for (const auto& e : a.entries()) {
        if (e.name.find(needle) == std::string::npos) continue;
        const auto data = a.extract(e);
        std::string leaf = e.name;
         for (char& c : leaf) if (c == 47 || c == 92) c = '_';
        const fs::path out = fs::path(outdir) / leaf;
        std::ofstream(out, std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        std::printf("%s  %zu bytes\n", out.string().c_str(), data.size());
        if (++n >= maxN) break;
    }
    if (!n) std::puts("no match");
    return 0;
}
