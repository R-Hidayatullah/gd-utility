// Owner-drawn hex viewer control.
//
// A custom window class rather than a listbox: the data can be tens of
// megabytes, so rows are painted on demand from a borrowed buffer and nothing
// is ever copied into control-owned storage.

#pragma once

#include <windows.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gdarc {

inline constexpr wchar_t kHexViewClass[] = L"GdArcHexView";

// Registers the window class once per process. Safe to call repeatedly.
void hexview_register(HINSTANCE inst);

// Creates a hex view child window.
HWND hexview_create(HWND parent, HINSTANCE inst, int id);

// Points the view at a buffer. The caller keeps ownership and must keep it
// alive until the next call; `base_address` is the value shown in the offset
// column, so a view onto an archive can show true file offsets.
void hexview_set_data(HWND hwnd, std::span<const std::uint8_t> data,
                      std::uint64_t base_address = 0);

// Highlights a byte range (used to point at the header field or table the tree
// selection refers to). Pass len == 0 to clear.
void hexview_set_highlight(HWND hwnd, std::size_t offset, std::size_t len);

// Scrolls so that `offset` is visible.
void hexview_goto(HWND hwnd, std::size_t offset);

}  // namespace gdarc
