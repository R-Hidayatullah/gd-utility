// D3D11 mesh viewer.
//
// Renders a parsed .msh with the game's own shaders: the material names a .ssh,
// its DirectX11 profile yields vs_5_0/ps_5_0 DXBC, and the input layout plus
// constant buffers are built from that bytecode's own RDEF/ISGN reflection.
// Constants are filled by matching reflected variable names (worldToScreenMatrix,
// objectToRegionMatrix, lightDirection, ...) rather than hard-coded offsets.
//
// When a game shader cannot be used -- no DirectX11 profile, an input the mesh
// does not provide, or a device that refuses the bytecode -- the viewer falls
// back to a small built-in shader so the geometry is still visible, and says so
// in its status line.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "mesh.hpp"
#include "shaderpack.hpp"

namespace gdarc {

// The viewer is two windows: a frame that paints the toolbar and the
// information panel, and a child viewport that owns the D3D11 swap chain. A
// present covers the whole window it targets, so the chrome cannot share one.
inline constexpr wchar_t kMeshViewClass[] = L"GdArcMeshView";
inline constexpr wchar_t kMeshViewportClass[] = L"GdArcMeshViewport";

// Returns the raw bytes of an archive entry by path, or empty if absent.
using AssetResolver = std::function<std::vector<std::uint8_t>(const std::string&)>;

void meshview_register(HINSTANCE inst);
HWND meshview_create(HWND parent, HINSTANCE inst, int id);

// `resolver` is used to pull the .ssh named by the material and its textures.
void meshview_set(HWND hwnd, const Mesh& mesh, AssetResolver resolver, std::string caption);
void meshview_clear(HWND hwnd);

// One line describing which render path was taken; shown in the status bar.
[[nodiscard]] std::string meshview_status(HWND hwnd);

// Forces the built-in shader even when a game shader is available. Useful both
// as a user toggle and to tell a geometry problem apart from a constant-buffer
// one. Takes effect on the next meshview_set.
void meshview_force_fallback(HWND hwnd, bool force);
[[nodiscard]] bool meshview_forcing_fallback(HWND hwnd);

}  // namespace gdarc
