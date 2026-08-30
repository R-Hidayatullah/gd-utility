#include "arc.hpp"

#include "lz4_block.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace gdarc {
namespace {

// Reads a little-endian u32 without aliasing tricks; the compiler folds this
// into a single load on x86.
[[nodiscard]] u32 rd32(const u8* p) noexcept
{
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) |
           (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
}

struct ExtRule {
    std::string_view ext;
    Category cat;
};

// Extensions are matched case-insensitively; archives mix cases freely.
constexpr std::array kExtRules{
    ExtRule{"tex", Category::Texture},   ExtRule{"dds", Category::Texture},
    ExtRule{"tga", Category::Texture},   ExtRule{"png", Category::Texture},
    ExtRule{"jpg", Category::Texture},   ExtRule{"bmp", Category::Texture},
    ExtRule{"msh", Category::Mesh},      ExtRule{"mif", Category::Mesh},
    ExtRule{"anm", Category::Animation},
    ExtRule{"dbr", Category::Database},  ExtRule{"arz", Category::Database},
    ExtRule{"tpl", Category::Database},
    ExtRule{"lua", Category::Script},
    ExtRule{"qst", Category::Quest},
    ExtRule{"cnv", Category::Conversation},
    ExtRule{"txt", Category::Text},      ExtRule{"csv", Category::Text},
    ExtRule{"xml", Category::Text},      ExtRule{"ini", Category::Text},
    ExtRule{"wav", Category::Sound},     ExtRule{"ogg", Category::Sound},
    ExtRule{"mp3", Category::Sound},
    ExtRule{"fnt", Category::Font},      ExtRule{"ttf", Category::Font},
    ExtRule{"shd", Category::Shader},    ExtRule{"fx", Category::Shader},
    ExtRule{"wrl", Category::World},     ExtRule{"lvl", Category::World},
    ExtRule{"map", Category::World},     ExtRule{"pfx", Category::World},
};

}  // namespace

std::string_view FileEntry::extension() const noexcept
{
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return {};
    return std::string_view{name}.substr(dot + 1);
}

std::string_view category_name(Category c) noexcept
{
    switch (c) {
        case Category::Texture:      return "Textures";
        case Category::Mesh:         return "Meshes";
        case Category::Animation:    return "Animations";
        case Category::Database:     return "Database records";
        case Category::Script:       return "Scripts";
        case Category::Quest:        return "Quests";
        case Category::Conversation: return "Conversations";
        case Category::Text:         return "Text";
        case Category::Sound:        return "Sound";
        case Category::Font:         return "Fonts";
        case Category::Shader:       return "Shaders";
        case Category::World:        return "World";
        default:                     return "Other";
    }
}

Category classify(std::string_view path) noexcept
{
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos) return Category::Other;
    std::string ext{path.substr(dot + 1)};
    std::ranges::transform(ext, ext.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (const auto& r : kExtRules)
        if (r.ext == ext) return r.cat;
    return Category::Other;
}

Archive::~Archive() { close(); }

void Archive::close() noexcept
{
    if (base_) { ::UnmapViewOfFile(base_); base_ = nullptr; }
    if (mapping_) { ::CloseHandle(mapping_); mapping_ = nullptr; }
    if (file_ != reinterpret_cast<void*>(-1)) {
        ::CloseHandle(file_);
        file_ = reinterpret_cast<void*>(-1);
    }
    size_ = 0;
    header_ = {};
    chunks_.clear();
    entries_.clear();
}

bool Archive::open(const std::filesystem::path& path)
{
    close();
    path_ = path;
    error_.clear();

    file_ = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) {
        error_ = std::format("cannot open file (GetLastError = {})", ::GetLastError());
        return false;
    }

    LARGE_INTEGER li{};
    if (!::GetFileSizeEx(file_, &li) || li.QuadPart < static_cast<LONGLONG>(kHeaderSize)) {
        error_ = "file is smaller than the 2048 byte ARC header";
        close();
        return false;
    }
    size_ = static_cast<std::size_t>(li.QuadPart);

    // Read-only mapping: archives run to hundreds of megabytes and the browser
    // only ever touches the TOC plus whichever entry is selected.
    mapping_ = ::CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping_) {
        error_ = std::format("CreateFileMapping failed ({})", ::GetLastError());
        close();
        return false;
    }
    base_ = static_cast<const u8*>(::MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
    if (!base_) {
        error_ = std::format("MapViewOfFile failed ({})", ::GetLastError());
        close();
        return false;
    }

    header_.magic          = rd32(base_ + 0x00);
    header_.version        = rd32(base_ + 0x04);
    header_.fileCount      = rd32(base_ + 0x08);
    header_.chunkCount     = rd32(base_ + 0x0C);
    header_.chunkTableSize = rd32(base_ + 0x10);
    header_.nameTableSize  = rd32(base_ + 0x14);
    header_.tocOffset      = rd32(base_ + 0x18);

    if (header_.magic != kMagic) {
        error_ = "not an ARC archive (bad magic)";
        close();
        return false;
    }
    if (header_.version != kVersion) {
        error_ = std::format("unsupported ARC version {} (only 3 is known)", header_.version);
        close();
        return false;
    }
    if (!parse_toc()) {
        close();
        return false;
    }
    return true;
}

bool Archive::parse_toc()
{
    const std::size_t chunkTable = header_.tocOffset;
    const std::size_t nameTable  = chunkTable + header_.chunkTableSize;
    const std::size_t entryTable = nameTable + header_.nameTableSize;
    const std::size_t end        = entryTable + std::size_t{header_.fileCount} * kEntryDiskSize;

    if (end > size_) {
        error_ = std::format("TOC runs past EOF (needs {} bytes, file is {})", end, size_);
        return false;
    }
    if (header_.chunkTableSize != header_.chunkCount * kChunkDiskSize) {
        error_ = "chunk table size does not match chunk count";
        return false;
    }

    chunks_.resize(header_.chunkCount);
    for (u32 i = 0; i < header_.chunkCount; ++i) {
        const u8* p = base_ + chunkTable + std::size_t{i} * kChunkDiskSize;
        chunks_[i] = {rd32(p), rd32(p + 4), rd32(p + 8)};
    }

    const char* names = reinterpret_cast<const char*>(base_ + nameTable);
    entries_.reserve(header_.fileCount);

    for (u32 i = 0; i < header_.fileCount; ++i) {
        const u8* p = base_ + entryTable + std::size_t{i} * kEntryDiskSize;
        FileEntry e{};
        e.type             = rd32(p + 0x00);
        e.offset           = rd32(p + 0x04);
        e.compressedSize   = rd32(p + 0x08);
        e.decompressedSize = rd32(p + 0x0C);
        e.crc              = rd32(p + 0x10);
        e.fileTimeLow      = rd32(p + 0x14);
        e.fileTimeHigh     = rd32(p + 0x18);
        e.chunkCount       = rd32(p + 0x1C);
        e.chunkIndex       = rd32(p + 0x20);
        e.nameLength       = rd32(p + 0x24);
        e.nameOffset       = rd32(p + 0x28);
        e.index            = i;

        if (!e.live()) continue;          // free-list record, not a file

        if (std::size_t{e.nameOffset} + e.nameLength <= header_.nameTableSize)
            e.name.assign(names + e.nameOffset, e.nameLength);
        else
            e.name = std::format("<bad name @{}+{}>", e.nameOffset, e.nameLength);

        entries_.push_back(std::move(e));
    }
    return true;
}

std::span<const u8> Archive::slice(std::size_t off, std::size_t len) const noexcept
{
    if (!base_ || off >= size_) return {};
    return {base_ + off, std::min(len, size_ - off)};
}

std::vector<u8> Archive::extract(const FileEntry& e) const
{
    if (!base_) return {};
    std::vector<u8> out;

    // No chunk records means the payload is stored verbatim.
    if (e.chunkCount == 0) {
        const auto src = slice(e.offset, e.decompressedSize);
        if (src.size() != e.decompressedSize) return {};
        out.assign(src.begin(), src.end());
        return out;
    }

    if (std::size_t{e.chunkIndex} + e.chunkCount > chunks_.size()) return {};

    out.resize(e.decompressedSize);
    std::size_t written = 0;

    for (u32 c = 0; c < e.chunkCount; ++c) {
        const ChunkRecord& ch = chunks_[e.chunkIndex + c];
        const auto src = slice(ch.offset, ch.compressedSize);
        if (src.size() != ch.compressedSize) return {};
        if (written + ch.decompressedSize > out.size()) return {};

        std::span<u8> dst{out.data() + written, ch.decompressedSize};

        if (ch.compressedSize == ch.decompressedSize) {
            std::memcpy(dst.data(), src.data(), src.size());   // chunk stored raw
        } else {
            const std::size_t got = lz4_decompress_block(src, dst);
            if (got != ch.decompressedSize) return {};
        }
        written += ch.decompressedSize;
    }

    out.resize(written);
    return out;
}

}  // namespace gdarc
