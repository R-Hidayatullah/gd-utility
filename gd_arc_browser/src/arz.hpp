// Reader for Grim Dawn .arz databases (ARZ version 3).
//
// The .arz is the game's record database: every item, skill, monster, loot
// table and UI element, as name/value records that mirror the .dbr text files
// the editor writes. The game ships six of them -- the base database plus one
// per expansion and mod -- totalling 144 MB and 71,000 records.
//
// Layout, recovered from Engine.dll (LoadTableBinary::Deserialize) and checked
// against all six shipped files:
//
//   0x00  header, 24 bytes
//   0x18  record payloads, each a bare LZ4 block
//   recordTableStart   recordCount x variable-length entries
//   stringTableStart   u32 count, then u32 len + chars
//   EOF - 16           footer
//
// A record decompresses to a flat list of fields:
//
//   u16 type, u16 count, u32 nameIndex, u32 value[count]
//
// where nameIndex and any string value index the string table. That is the
// whole format; there is no nesting.

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "tpl.hpp"

namespace gdarc {

struct ArzHeader {
    std::uint16_t unknown{};        // 2 on every shipped file
    std::uint16_t version{};        // 3
    std::uint32_t recordTableStart{};
    std::uint32_t recordTableSize{};
    std::uint32_t recordCount{};
    std::uint32_t stringTableStart{};
    std::uint32_t stringTableSize{};
};

inline constexpr std::size_t kArzHeaderSize = 24;
inline constexpr std::size_t kArzFooterSize = 16;
inline constexpr std::uint16_t kArzVersion = 3;

struct DbRecord {
    std::uint32_t nameIndex{};          // into the string table
    std::string className;              // "LootRandomizer", often empty
    std::uint32_t offset{};             // from the end of the header
    std::uint32_t compressedSize{};
    std::uint32_t decompressedSize{};
    std::uint64_t fileTime{};           // Windows FILETIME

    std::string name;                   // resolved, e.g. "records/items/....dbr"
    std::size_t index{};                // position in the record table
};

// Field value types, from the type code stored with each field.
enum class DbType : std::uint16_t { Int = 0, Real = 1, String = 2, Bool = 3 };

[[nodiscard]] std::string_view db_type_name(DbType t) noexcept;

struct DbField {
    DbType type{};
    std::string name;
    // Values as stored. Read through as_int / as_real, or as_string for a
    // String field, whose values are string table indices.
    std::vector<std::uint32_t> values;

    [[nodiscard]] std::int32_t as_int(std::size_t i = 0) const noexcept;
    [[nodiscard]] float as_real(std::size_t i = 0) const noexcept;
};

class Database {
public:
    Database() = default;
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    // Maps the file and parses the header, string table and record table.
    bool open(const std::filesystem::path& path);
    void close() noexcept;

    [[nodiscard]] bool is_open() const noexcept { return base_ != nullptr; }
    [[nodiscard]] const ArzHeader& header() const noexcept { return header_; }
    [[nodiscard]] const std::vector<DbRecord>& records() const noexcept { return records_; }
    [[nodiscard]] const std::vector<std::string>& strings() const noexcept { return strings_; }
    [[nodiscard]] std::span<const std::uint8_t> raw() const noexcept { return {base_, size_}; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] const std::string& last_error() const noexcept { return error_; }

    // The trailing 16 bytes. Meaning unknown; exposed so the hex view can show
    // them rather than pretending the file ends at the string table.
    [[nodiscard]] std::span<const std::uint8_t> footer() const noexcept;

    [[nodiscard]] std::string_view string(std::uint32_t index) const noexcept;

    // Decompresses one record and splits it into fields. Returns false and
    // fills `error` if the payload does not decompress or does not divide
    // evenly into fields.
    [[nodiscard]] bool read_fields(const DbRecord& r, std::vector<DbField>& out,
                                   std::string& error) const;

    // The record's fields as text, in the shape a .dbr file uses. When a
    // template is supplied, each field is annotated with the type and
    // description the schema declares for it.
    [[nodiscard]] std::string dump(const DbRecord& r, const Template* tpl = nullptr) const;

    // Just the field lines, which is exactly the content of the .dbr the
    // record was compiled from.
    [[nodiscard]] std::string to_dbr(const DbRecord& r) const;

    // Metadata block for the preview pane.
    [[nodiscard]] std::string summary() const;

private:
    bool parse_tables();

    void* mapping_{nullptr};
    void* file_{reinterpret_cast<void*>(-1)};
    const std::uint8_t* base_{nullptr};
    std::size_t size_{0};

    std::filesystem::path path_;
    std::string error_;
    ArzHeader header_{};
    std::vector<std::string> strings_;
    std::vector<DbRecord> records_;
};

}  // namespace gdarc
