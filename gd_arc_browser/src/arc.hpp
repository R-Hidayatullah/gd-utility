// Reader for Grim Dawn .arc archives (ARC version 3).
//
// Layout recovered from Engine.dll:
//   GAME::Archive::OpenRead      reads a 2048 byte header, checks "ARC" / v3
//   sub_180039970 (ReadToc)      seeks to tocOffset and reads three tables
//   GAME::Archive::GetFileEntry  indexes entries with <<6, so 64 bytes in RAM
//                                (44 bytes on disk, the rest is runtime state)
//
// On disk, from tocOffset, in order:
//   chunkCount  x 12 bytes   chunk records
//   nameTableSize bytes      NUL-joined path blob
//   fileCount   x 44 bytes   file entries
//
// The header's tocOffset plus those three tables lands exactly on EOF for every
// shipped archive, which is what pins the field order down.

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gdarc {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

inline constexpr u32 kMagic = 0x00435241;   // "ARC\0" little endian
inline constexpr u32 kVersion = 3;
inline constexpr std::size_t kHeaderSize = 2048;
inline constexpr std::size_t kEntryDiskSize = 44;
inline constexpr std::size_t kChunkDiskSize = 12;

struct Header {
    u32 magic{};
    u32 version{};
    u32 fileCount{};
    u32 chunkCount{};
    u32 chunkTableSize{};   // always chunkCount * 12
    u32 nameTableSize{};
    u32 tocOffset{};
};

struct ChunkRecord {
    u32 offset{};
    u32 compressedSize{};
    u32 decompressedSize{};
};

// Entry type: 1 = stored, 3 = LZ4 chunked. Bit 0 marks a live entry; the engine
// keeps bit-0-clear records on a free list rather than exposing them as files.
enum class EntryType : u32 { Stored = 1, Lz4 = 3 };

struct FileEntry {
    u32 type{};
    u32 offset{};
    u32 compressedSize{};
    u32 decompressedSize{};
    u32 crc{};
    u32 fileTimeLow{};
    u32 fileTimeHigh{};
    u32 chunkCount{};
    u32 chunkIndex{};
    u32 nameLength{};
    u32 nameOffset{};

    std::string name;       // resolved from the name table
    std::size_t index{};    // position in the entry table

    [[nodiscard]] bool live() const noexcept { return (type & 1u) != 0; }
    [[nodiscard]] u64 fileTime() const noexcept {
        return (static_cast<u64>(fileTimeHigh) << 32) | fileTimeLow;
    }
    [[nodiscard]] double ratio() const noexcept {
        return compressedSize ? static_cast<double>(decompressedSize) / compressedSize : 0.0;
    }
    [[nodiscard]] std::string_view extension() const noexcept;
};

// Asset categories, named after the engine subsystems the loaders live in
// (see gd_re/ASSETS.md).
enum class Category {
    Texture, Mesh, Animation, Database, Script, Quest, Conversation,
    Text, Sound, Font, Shader, World, Other, Count
};

[[nodiscard]] std::string_view category_name(Category c) noexcept;
[[nodiscard]] Category classify(std::string_view path) noexcept;

class Archive {
public:
    Archive() = default;
    ~Archive();

    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    // Maps the file and parses the three TOC tables. On failure returns false
    // and last_error() explains why.
    bool open(const std::filesystem::path& path);
    void close() noexcept;

    [[nodiscard]] bool is_open() const noexcept { return base_ != nullptr; }
    [[nodiscard]] const Header& header() const noexcept { return header_; }
    [[nodiscard]] const std::vector<FileEntry>& entries() const noexcept { return entries_; }
    [[nodiscard]] const std::vector<ChunkRecord>& chunks() const noexcept { return chunks_; }
    [[nodiscard]] std::span<const u8> raw() const noexcept { return {base_, size_}; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] const std::string& last_error() const noexcept { return error_; }

    // Decompresses one entry. Returns an empty vector on failure.
    [[nodiscard]] std::vector<u8> extract(const FileEntry& e) const;

    // Bytes of the archive itself, for the hex view of structural nodes.
    [[nodiscard]] std::span<const u8> slice(std::size_t off, std::size_t len) const noexcept;

private:
    bool parse_toc();

    void* mapping_{nullptr};
    void* file_{reinterpret_cast<void*>(-1)};
    const u8* base_{nullptr};
    std::size_t size_{0};

    std::filesystem::path path_;
    std::string error_;
    Header header_{};
    std::vector<ChunkRecord> chunks_;
    std::vector<FileEntry> entries_;
};

}  // namespace gdarc
