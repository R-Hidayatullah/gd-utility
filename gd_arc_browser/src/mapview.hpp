// Level map viewer.
//
// Two things in a .map can be drawn (see map.hpp for why only two): the region
// minimaps, and the placement groups. The pane shows either, with the same
// pan/zoom:
//
//   Placements   every instance plotted top-down in world XZ, coloured by the
//                kind of record it places. Hovering names the record under the
//                cursor; the number keys toggle a kind off and on.
//   Minimap      the region minimap bitmaps, one at a time.
//
// Tab switches, F fits, the wheel zooms about the cursor and a drag pans.

#pragma once

#include <windows.h>

#include <string>

#include "map.hpp"

namespace gdarc {

inline constexpr wchar_t kMapViewClass[] = L"GdArcMapView";

void mapview_register(HINSTANCE inst);
HWND mapview_create(HWND parent, HINSTANCE inst, int id);

// Takes ownership of the parsed map.
void mapview_set(HWND hwnd, MapFile map, std::string caption);
void mapview_clear(HWND hwnd);

// One line for the status bar.
[[nodiscard]] std::string mapview_status(HWND hwnd);

}  // namespace gdarc
