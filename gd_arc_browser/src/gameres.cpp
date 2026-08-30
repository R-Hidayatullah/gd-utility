#include "gameres.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace gdarc {

std::string canonical_path(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\\') c = '/';
        out += char(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

namespace {

std::string lower_ext(const fs::path& p)
{
    std::string e = p.extension().string();
    for (char& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

}  // namespace

void GameResources::clear() noexcept
{
    index_.clear();
    files_.clear();
    loose_.clear();
    databases_.clear();
    archives_.clear();
    root_.clear();
}

// First source to claim a spelling wins, which matches the engine: mods and
// expansions are mounted after the base game and the lookup takes the first
// source that answers.
void GameResources::add(std::string canonicalName, MountedFile f)
{
    const auto at = static_cast<std::uint32_t>(files_.size());
    const std::string mounted = canonicalName;
    if (!index_.emplace(std::move(canonicalName), at).second) return;
    f.path = mounted;
    files_.push_back(std::move(f));
}

void GameResources::mount_archive(const fs::path& p, std::string_view namespacePrefix)
{
    auto arc = std::make_unique<Archive>();
    if (!arc->open(p)) return;

    // The mount point is the archive's own name under whatever namespace it
    // sits in: resources/ archives mount at the root, so Creatures.arc is
    // "creatures/", while database/templates.arc is "database/templates/".
    // Which is also why the expansions overlay the base game rather than
    // sitting beside it -- same archive name, same mount point.
    const std::string prefix =
        std::string(namespacePrefix) + canonical_path(p.stem().string()) + "/";

    const auto ai = static_cast<std::uint32_t>(archives_.size());
    for (const auto& e : arc->entries()) {
        const std::string name = canonical_path(e.name);
        MountedFile f;
        f.kind = SourceKind::Archive;
        f.source = ai;
        f.entry = static_cast<std::uint32_t>(e.index);
        f.size = e.decompressedSize;

        // The mounted spelling is the one the tree shows and records use.
        const std::string mounted = name.starts_with(prefix) ? name : prefix + name;
        add(mounted, f);
        // The bare spelling is how the archive itself stores it, which is what
        // a mesh naming a sibling asset without the prefix will ask for.
        if (mounted != name) {
            if (auto it = index_.find(mounted); it != index_.end()) index_.emplace(name, it->second);
        }
    }
    archives_.push_back(std::move(arc));
}

void GameResources::mount_archives_in(const fs::path& dir, std::string_view namespacePrefix)
{
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    for (const auto& de : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!de.is_regular_file(ec)) continue;
        if (lower_ext(de.path()) == ".arc") mount_archive(de.path(), namespacePrefix);
    }
}

void GameResources::mount_database(const fs::path& p)
{
    auto db = std::make_unique<Database>();
    if (!db->open(p)) return;

    const auto di = static_cast<std::uint32_t>(databases_.size());
    for (const DbRecord& r : db->records()) {
        MountedFile f;
        f.kind = SourceKind::Database;
        f.source = di;
        f.entry = static_cast<std::uint32_t>(r.index);
        f.size = r.decompressedSize;
        add(canonical_path(r.name), f);
    }
    databases_.push_back(std::move(db));
}

void GameResources::mount_from(const fs::path& anyGameFile)
{
    std::error_code ec;

    // Walk up looking for a directory that has resources/ or database/ under
    // it, and keep the *highest* one found rather than the first. An expansion
    // is itself shaped like an install -- gdx2/resources, gdx2/database -- so
    // stopping at the first match mounts only the expansion, and a mesh in
    // gdx2/resources/Creatures.arc naming a base game texture then resolves
    // against nothing.
    fs::path dir = fs::is_directory(anyGameFile, ec) ? anyGameFile : anyGameFile.parent_path();
    fs::path found;
    for (int i = 0; i < 8 && !dir.empty(); ++i) {
        if (fs::is_directory(dir / "resources", ec) || fs::is_directory(dir / "database", ec))
            found = dir;
        const fs::path up = dir.parent_path();
        if (up == dir) break;
        dir = up;
    }
    if (found.empty()) return;
    if (found == root_ && ready()) return;          // already mounted

    clear();
    root_ = found;

    auto mount_tree = [&](const fs::path& base) {
        mount_archives_in(base / "resources", "");
        mount_archives_in(base / "database", "database/");
        std::error_code e2;
        if (fs::is_directory(base / "database", e2))
            for (const auto& de : fs::directory_iterator(base / "database", e2)) {
                if (e2) break;
                if (de.is_regular_file(e2) && lower_ext(de.path()) == ".arz")
                    mount_database(de.path());
            }
    };

    mount_tree(root_);
    for (const char* expansion : {"gdx1", "gdx2", "survivalmode1", "survivalmode2"})
        mount_tree(root_ / expansion);
    if (fs::is_directory(root_ / "mods", ec)) {
        for (const auto& de : fs::directory_iterator(root_ / "mods", ec)) {
            if (ec) break;
            if (de.is_directory(ec)) mount_tree(de.path());
        }
    }
}

void GameResources::mount_folder(const fs::path& dir)
{
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;

    // An install gets the install treatment, so the mount points come out
    // right; anything else is taken as it stands.
    if (fs::is_directory(dir / "resources", ec) || fs::is_directory(dir / "database", ec)) {
        mount_from(dir);
        return;
    }

    clear();
    root_ = dir;

    for (const auto& de : fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (!de.is_regular_file(ec)) continue;
        const fs::path& p = de.path();
        const std::string ext = lower_ext(p);

        if (ext == ".arc") {
            mount_archive(p, "");
            continue;
        }
        if (ext == ".arz") {
            mount_database(p);
            continue;
        }

        std::error_code e2;
        const fs::path rel = fs::relative(p, dir, e2);
        MountedFile f;
        f.kind = SourceKind::Loose;
        f.source = 0;
        f.entry = static_cast<std::uint32_t>(loose_.size());
        f.size = fs::file_size(p, e2);
        loose_.push_back(p);
        add(canonical_path((e2 ? p.filename() : rel).string()), f);
    }
}

bool GameResources::has(std::string_view path) const
{
    return index_.contains(canonical_path(path));
}

std::vector<std::uint8_t> GameResources::load(const MountedFile& f) const
{
    switch (f.kind) {
        case SourceKind::Archive: {
            if (f.source >= archives_.size()) return {};
            const Archive& a = *archives_[f.source];
            if (f.entry >= a.entries().size()) return {};
            return a.extract(a.entries()[f.entry]);
        }
        case SourceKind::Database: {
            if (f.source >= databases_.size()) return {};
            const Database& db = *databases_[f.source];
            if (f.entry >= db.records().size()) return {};
            // A record reads back as the .dbr text it was compiled from, which
            // is the form every modding tool expects.
            const std::string dbr = db.to_dbr(db.records()[f.entry]);
            return std::vector<std::uint8_t>(dbr.begin(), dbr.end());
        }
        case SourceKind::Loose: {
            if (f.entry >= loose_.size()) return {};
            std::ifstream in(loose_[f.entry], std::ios::binary | std::ios::ate);
            if (!in) return {};
            const std::streamoff n = in.tellg();
            if (n <= 0) return {};
            in.seekg(0);
            std::vector<std::uint8_t> out(static_cast<std::size_t>(n));
            in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
            return out;
        }
    }
    return {};
}

std::vector<std::uint8_t> GameResources::load(std::string_view path) const
{
    const auto it = index_.find(canonical_path(path));
    if (it == index_.end()) return {};
    return load(files_[it->second]);
}

std::string GameResources::source_name(const MountedFile& f) const
{
    switch (f.kind) {
        case SourceKind::Archive:
            return f.source < archives_.size() ? archives_[f.source]->path().filename().string()
                                               : std::string{};
        case SourceKind::Database:
            return f.source < databases_.size() ? databases_[f.source]->path().filename().string()
                                                : std::string{};
        case SourceKind::Loose:
            return f.entry < loose_.size() ? loose_[f.entry].string() : std::string{};
    }
    return {};
}

std::string GameResources::source_of(std::string_view path) const
{
    const auto it = index_.find(canonical_path(path));
    if (it == index_.end()) return {};
    return source_name(files_[it->second]);
}

const Database* GameResources::database(const MountedFile& f) const
{
    if (f.kind != SourceKind::Database || f.source >= databases_.size()) return nullptr;
    return databases_[f.source].get();
}

std::string GameResources::describe() const
{
    if (!ready()) return "nothing mounted";
    return std::format("{} archives, {} databases, {} files, mounted from {}", archives_.size(),
                       databases_.size(), files_.size(), root_.string());
}

}  // namespace gdarc
