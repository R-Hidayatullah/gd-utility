#include "media.hpp"

#include <windows.h>
#include <shellapi.h>

#include <format>

namespace gdarc {
namespace {

std::wstring widen(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

}  // namespace

std::wstring open_externally(std::span<const std::uint8_t> data,
                             std::string_view suggestedName,
                             std::string& error)
{
    error.clear();

    wchar_t dir[MAX_PATH]{};
    if (!::GetTempPathW(MAX_PATH, dir)) {
        error = "GetTempPath failed";
        return {};
    }

    std::wstring leaf = widen(suggestedName);
    if (const auto p = leaf.find_last_of(L"/\\"); p != std::wstring::npos)
        leaf = leaf.substr(p + 1);
    if (leaf.empty()) leaf = L"gd_media.bin";

    std::wstring path = std::wstring(dir) + L"gd_arc_" + leaf;

    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = "could not create the temp file";
        return {};
    }
    DWORD wrote = 0;
    const BOOL ok = ::WriteFile(h, data.data(), DWORD(data.size()), &wrote, nullptr);
    ::CloseHandle(h);
    if (!ok || wrote != data.size()) {
        error = "could not write the temp file";
        return {};
    }

    const auto rc = reinterpret_cast<INT_PTR>(
        ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
    if (rc <= 32) {
        error = std::format("no application is registered for this file type (code {})", rc);
        return {};
    }
    return path;
}

}  // namespace gdarc
