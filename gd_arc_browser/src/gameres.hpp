// Every source of assets in an install, as one searchable namespace.
//
// A database record names its assets the way the engine's file system resolves
// them -- "creatures/npcs/foo.msh", "items/gearhands/bar.tex" -- with no clue
// which of the 70-odd archives holds them. FileSystem::AddSourceArchive mounts
// them all into one namespace and looks a path up across the lot; this is the
// same idea, so that selecting a record can show the texture it points at, and
// so that a whole install can be browsed as one tree instead of one archive at
// a time.
//
// Three kinds of source are mounted into that namespace:
//
//   Archive    every .arc found. An archive stores its entries relative to a
//              mount point rather than as full paths -- Creatures.arc holds
//              "enemies/prawn/prawna01.msh" and a record asks for
//              "creatures/enemies/prawn/prawna01.msh" -- so each entry is
//              indexed under both spellings.
//   Database   every .arz found. Its records appear as their own .dbr paths,
//              and read back as the .dbr text they were compiled from.
//   Loose      files sitting on disk, for a folder that is not an install.
//
// Archives and databases are memory mapped, so mounting all of them costs an
// index rather than the bytes.

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "arc.hpp"
#include "arz.hpp"

namespace gdarc {

enum class SourceKind { Archive, Database, Loose };

struct MountedFile {
    std::string path;             // the mounted virtual path
    SourceKind kind{SourceKind::Archive};
    std::uint32_t source{};       // index into archives_ / databases_ / loose paths
    std::uint32_t entry{};        // entry index, record index, or loose index
    std::uint64_t size{};         // uncompressed
};

class GameResources {
public:
    GameResources() = default;

    // Finds the install root by walking up from any file inside it and mounts
    // every archive and database found. Safe to call repeatedly; only the
    // first mount for a given root does the work.
    void mount_from(const std::filesystem::path& anyGameFile);

    // Mounts a directory as it stands: every .arc and .arz below it is mounted,
    // and everything else below it is listed as a loose file. This is what
    // "open a folder" does, and it works on an install, a mod, or a folder of
    // extracted assets.
    void mount_folder(const std::filesystem::path& dir);

    void clear() noexcept;

    [[nodiscard]] bool ready() const noexcept { return !files_.empty(); }
    [[nodiscard]] std::size_t archive_count() const noexcept { return archives_.size(); }
    [[nodiscard]] std::size_t database_count() const noexcept { return databases_.size(); }
    [[nodiscard]] std::size_t file_count() const noexcept { return files_.size(); }
    [[nodiscard]] const std::vector<MountedFile>& files() const noexcept { return files_; }
    [[nodiscard]] const std::filesystem::path& root() const noexcept { return root_; }

    // Case and separator insensitive lookup across every mounted source.
    [[nodiscard]] bool has(std::string_view path) const;
    [[nodiscard]] std::vector<std::uint8_t> load(std::string_view path) const;
    [[nodiscard]] std::vector<std::uint8_t> load(const MountedFile& f) const;

    // Which source a path came from, for the preview metadata.
    [[nodiscard]] std::string source_of(std::string_view path) const;
    [[nodiscard]] std::string source_name(const MountedFile& f) const;

    // The database a mounted record belongs to, so a record can be shown with
    // its fields rather than only as text.
    [[nodiscard]] const Database* database(const MountedFile& f) const;

    [[nodiscard]] std::string describe() const;

private:
    // `namespacePrefix` is what every archive in `dir` mounts under: "" for a
    // resources/ directory, "database/" for a database/ one.
    void mount_archives_in(const std::filesystem::path& dir, std::string_view namespacePrefix);
    void mount_archive(const std::filesystem::path& p, std::string_view namespacePrefix);
    void mount_database(const std::filesystem::path& p);
    void add(std::string canonicalName, MountedFile f);

    std::filesystem::path root_;
    std::vector<std::unique_ptr<Archive>> archives_;
    std::vector<std::unique_ptr<Database>> databases_;
    std::vector<std::filesystem::path> loose_;
    std::vector<MountedFile> files_;
    // canonical path -> index into files_. A file can be indexed under more
    // than one spelling, so this is many-to-one.
    std::unordered_map<std::string, std::uint32_t> index_;
};

// Lower cases and turns backslashes into forward slashes.
[[nodiscard]] std::string canonical_path(std::string_view s);

}  // namespace gdarc
