#include "arz.hpp"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <format>

#include "lz4_block.hpp"

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

u32 rd32(const u8* p) noexcept
{
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

std::uint16_t rd16(const u8* p) noexcept
{
    return std::uint16_t(u32(p[0]) | (u32(p[1]) << 8));
}

u64 rd64(const u8* p) noexcept
{
    return u64(rd32(p)) | (u64(rd32(p + 4)) << 32);
}

std::string format_filetime(u64 ft)
{
    if (ft == 0) return "(none)";
    FILETIME f{DWORD(ft & 0xFFFFFFFFu), DWORD(ft >> 32)};
    SYSTEMTIME st{};
    if (!::FileTimeToSystemTime(&f, &st)) return std::format("raw 0x{:016X}", ft);
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02} UTC",
                       st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

}  // namespace

std::string_view db_type_name(DbType t) noexcept
{
    switch (t) {
        case DbType::Int:    return "int";
        case DbType::Real:   return "real";
        case DbType::String: return "string";
        case DbType::Bool:   return "bool";
        default:             return "unknown";
    }
}

std::int32_t DbField::as_int(std::size_t i) const noexcept
{
    return i < values.size() ? std::int32_t(values[i]) : 0;
}

float DbField::as_real(std::size_t i) const noexcept
{
    if (i >= values.size()) return 0.0f;
    float f;
    std::memcpy(&f, &values[i], 4);
    return f;
}

Database::~Database() { close(); }

void Database::close() noexcept
{
    if (base_) { ::UnmapViewOfFile(base_); base_ = nullptr; }
    if (mapping_) { ::CloseHandle(mapping_); mapping_ = nullptr; }
    if (file_ != INVALID_HANDLE_VALUE) { ::CloseHandle(file_); file_ = INVALID_HANDLE_VALUE; }
    size_ = 0;
    header_ = {};
    strings_.clear();
    records_.clear();
}

bool Database::open(const std::filesystem::path& path)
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
    if (!::GetFileSizeEx(file_, &li) ||
        li.QuadPart < LONGLONG(kArzHeaderSize + kArzFooterSize)) {
        error_ = "file is too small to be an ARZ database";
        close();
        return false;
    }
    size_ = std::size_t(li.QuadPart);

    // Read-only mapping, as for archives: the base database is 57 MB and only
    // the tables plus the selected record are ever touched.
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

    header_.unknown          = rd16(base_ + 0x00);
    header_.version          = rd16(base_ + 0x02);
    header_.recordTableStart = rd32(base_ + 0x04);
    header_.recordTableSize  = rd32(base_ + 0x08);
    header_.recordCount      = rd32(base_ + 0x0C);
    header_.stringTableStart = rd32(base_ + 0x10);
    header_.stringTableSize  = rd32(base_ + 0x14);

    if (header_.version != kArzVersion) {
        error_ = std::format("unsupported ARZ version {} (only 3 is known)", header_.version);
        close();
        return false;
    }
    // There is no magic to check, so the tables are the sanity check: they must
    // sit inside the file and meet end to end.
    if (std::size_t(header_.recordTableStart) + header_.recordTableSize != header_.stringTableStart ||
        std::size_t(header_.stringTableStart) + header_.stringTableSize + kArzFooterSize != size_) {
        error_ = "the table offsets do not account for the file; this is not an ARZ database";
        close();
        return false;
    }

    if (!parse_tables()) {
        close();
        return false;
    }
    return true;
}

bool Database::parse_tables()
{
    // ---- string table: u32 count, then u32 len + chars ----
    {
        std::size_t p = header_.stringTableStart;
        const std::size_t end = p + header_.stringTableSize;
        if (p + 4 > size_) { error_ = "string table is out of range"; return false; }
        const u32 count = rd32(base_ + p);
        p += 4;
        if (count > (1u << 24)) { error_ = "implausible string count"; return false; }

        strings_.reserve(count);
        for (u32 i = 0; i < count; ++i) {
            if (p + 4 > end) { error_ = "string table is truncated"; return false; }
            const u32 len = rd32(base_ + p);
            p += 4;
            if (len > end - p) { error_ = "a string runs past the table"; return false; }
            strings_.emplace_back(reinterpret_cast<const char*>(base_ + p), len);
            p += len;
        }
        if (p != end) {
            error_ = std::format("string table ends at 0x{:X}, expected 0x{:X}", p, end);
            return false;
        }
    }

    // ---- record table: variable length, because the class name is inline ----
    {
        std::size_t p = header_.recordTableStart;
        const std::size_t end = p + header_.recordTableSize;
        records_.reserve(header_.recordCount);

        for (u32 i = 0; i < header_.recordCount; ++i) {
            if (p + 8 > end) { error_ = "record table is truncated"; return false; }
            DbRecord r;
            r.index = i;
            r.nameIndex = rd32(base_ + p);
            p += 4;
            const u32 classLen = rd32(base_ + p);
            p += 4;
            if (classLen > 1024 || classLen > end - p) {
                error_ = std::format("record {} declares a {} byte class name", i, classLen);
                return false;
            }
            r.className.assign(reinterpret_cast<const char*>(base_ + p), classLen);
            p += classLen;

            if (p + 20 > end) { error_ = "record table is truncated"; return false; }
            r.offset = rd32(base_ + p);
            r.compressedSize = rd32(base_ + p + 4);
            r.decompressedSize = rd32(base_ + p + 8);
            r.fileTime = rd64(base_ + p + 12);
            p += 20;

            if (kArzHeaderSize + std::size_t(r.offset) + r.compressedSize > size_) {
                error_ = std::format("record {} points outside the file", i);
                return false;
            }
            r.name = std::string(string(r.nameIndex));
            records_.push_back(std::move(r));
        }
        if (p != end) {
            error_ = std::format("record table ends at 0x{:X}, expected 0x{:X}", p, end);
            return false;
        }
    }
    return true;
}

std::span<const u8> Database::footer() const noexcept
{
    if (!base_ || size_ < kArzFooterSize) return {};
    return {base_ + size_ - kArzFooterSize, kArzFooterSize};
}

std::string_view Database::string(u32 index) const noexcept
{
    return index < strings_.size() ? std::string_view(strings_[index]) : std::string_view{};
}

bool Database::read_fields(const DbRecord& r, std::vector<DbField>& out, std::string& error) const
{
    out.clear();
    error.clear();
    if (!base_) { error = "no database is open"; return false; }

    const std::size_t at = kArzHeaderSize + r.offset;
    if (at + r.compressedSize > size_) { error = "record points outside the file"; return false; }

    std::vector<u8> data(r.decompressedSize);
    const std::size_t got = lz4_decompress_block({base_ + at, r.compressedSize}, {data});
    if (got != r.decompressedSize) {
        error = std::format("record did not decompress ({} of {} bytes)", got, r.decompressedSize);
        return false;
    }

    std::size_t p = 0;
    while (p + 8 <= data.size()) {
        DbField f;
        f.type = DbType(rd16(data.data() + p));
        const u32 count = rd16(data.data() + p + 2);
        const u32 nameIndex = rd32(data.data() + p + 4);
        p += 8;
        if (std::size_t(count) * 4 > data.size() - p) {
            error = std::format("a field declares {} values but only {} bytes remain",
                                count, data.size() - p);
            return false;
        }
        f.name = std::string(string(nameIndex));
        f.values.reserve(count);
        for (u32 k = 0; k < count; ++k) f.values.push_back(rd32(data.data() + p + std::size_t(k) * 4));
        p += std::size_t(count) * 4;
        out.push_back(std::move(f));
    }

    // Fields tile the record exactly. A remainder means the field framing is
    // wrong, which would otherwise show up as plausible-looking nonsense.
    if (p != data.size()) {
        error = std::format("{} bytes left over after the last field", data.size() - p);
        return false;
    }
    return true;
}

namespace {

// One field in the .dbr form: "name,value;value,".
std::string field_line(const Database& db, const DbField& f)
{
    std::string s = f.name;
    s += ',';
    for (std::size_t i = 0; i < f.values.size(); ++i) {
        if (i) s += ';';
        switch (f.type) {
            case DbType::String: s += std::string(db.string(f.values[i])); break;
            case DbType::Real:   s += std::format("{:g}", f.as_real(i)); break;
            default:             s += std::format("{}", f.as_int(i)); break;
        }
    }
    s += ',';
    return s;
}

}  // namespace

std::string Database::to_dbr(const DbRecord& r) const
{
    std::vector<DbField> fields;
    std::string err;
    if (!read_fields(r, fields, err)) return {};

    std::string s;
    for (const DbField& f : fields) { s += field_line(*this, f); s += "\n"; }
    return s;
}

std::string Database::dump(const DbRecord& r, const Template* tpl) const
{
    std::vector<DbField> fields;
    std::string err;
    if (!read_fields(r, fields, err)) return std::format("*** {} ***\n", err);

    std::string s = std::format(
        "record      : {}\nclass       : {}\nfields      : {}\n"
        "compressed  : {} -> {} bytes ({:.2f}x)\nmodified    : {}\n",
        r.name, r.className.empty() ? "(none)" : r.className, fields.size(),
        r.compressedSize, r.decompressedSize,
        r.compressedSize ? double(r.decompressedSize) / r.compressedSize : 0.0,
        format_filetime(r.fileTime));

    if (tpl) {
        s += std::format("template    : {}{}\n", tpl->path,
                         tpl->valid ? std::format(", {} variables", tpl->vars.size())
                                    : std::format(" -- {}", tpl->error));
    }
    s += "\n";

    // Widest field name, so the annotations line up without a second pass over
    // a record that can hold several hundred fields.
    std::size_t width = 0;
    for (const DbField& f : fields) width = std::max(width, f.name.size());

    std::string lastGroup;
    for (const DbField& f : fields) {
        const TemplateVar* v = tpl && tpl->valid ? tpl->find(f.name) : nullptr;

        // Group headings come from the template, and only when they change.
        if (v && !v->group.empty() && v->group != lastGroup) {
            s += std::format("\n// {}\n", v->group);
            lastGroup = v->group;
        }

        const std::string line = field_line(*this, f);
        if (!v) { s += line; s += "\n"; continue; }

        s += line;
        // Pad to the name column plus the value, then annotate.
        const std::size_t pad = width + 24;
        if (line.size() < pad) s.append(pad - line.size(), ' ');
        s += std::format("  // {}", v->type);
        if (v->cls == "array") s += "[]";
        if (!v->description.empty()) s += std::format(" -- {}", v->description);
        s += "\n";
    }

    if (tpl && tpl->valid) {
        // Fields the record carries that the template never declared are worth
        // seeing: they are either a schema mismatch or a field this reader has
        // mis-named.
        std::size_t unknown = 0;
        for (const DbField& f : fields) if (!tpl->find(f.name)) ++unknown;
        if (unknown) s += std::format("\n// {} field(s) not declared by the template\n", unknown);
    }
    return s;
}

std::string Database::summary() const
{
    std::string s = std::format(
        "ARZ version : {}\nrecords     : {}\nstrings     : {}\n"
        "record table: 0x{:X} .. 0x{:X}\nstring table: 0x{:X} .. 0x{:X}\n"
        "payloads    : 0x{:X} .. 0x{:X}  (LZ4)\nfooter      : 16 bytes at 0x{:X}\n",
        header_.version, records_.size(), strings_.size(),
        header_.recordTableStart, header_.recordTableStart + header_.recordTableSize,
        header_.stringTableStart, header_.stringTableStart + header_.stringTableSize,
        kArzHeaderSize, header_.recordTableStart,
        size_ - kArzFooterSize);

    std::uint64_t packed = 0, raw = 0;
    for (const DbRecord& r : records_) { packed += r.compressedSize; raw += r.decompressedSize; }
    s += std::format("payload     : {} packed -> {} raw ({:.2f}x)\n", packed, raw,
                     packed ? double(raw) / double(packed) : 0.0);
    return s;
}

}  // namespace gdarc
