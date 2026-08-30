// Owner-drawn media player pane.
//
// One window serves both kinds of playable asset. The top area shows either the
// waveform envelope of a decoded clip or the current video frame; the strip
// below it is the transport, and is identical in both cases:
//
//   [>][#]  0:07 / 1:12  |------o-------------------|  loop  [volume]
//
// The seek bar takes a click or a drag anywhere along it, the buttons are hit
// tested by rectangle, and space / arrow keys work when the pane has focus.
// Everything repaints off a timer while playback runs, so the playhead moves
// without the owner having to poll.

#pragma once

#include <windows.h>

#include <string>

#include "audio.hpp"
#include "video.hpp"

namespace gdarc {

inline constexpr wchar_t kMediaViewClass[] = L"GdArcMediaView";

void mediaview_register(HINSTANCE inst);
HWND mediaview_create(HWND parent, HINSTANCE inst, int id);

// Loads a decoded clip. `caption` is drawn above the waveform.
void mediaview_set_audio(HWND hwnd, AudioClip clip, std::string caption);

// Loads a demuxed video. The pane pulls frames and drives the soundtrack.
void mediaview_set_video(HWND hwnd, std::unique_ptr<VideoStream> video, std::string caption);

// Shows `message` in place of a player, for a payload that could not be decoded.
void mediaview_set_error(HWND hwnd, std::string caption, std::string message);

void mediaview_clear(HWND hwnd);

// Transport control from the menu and accelerators.
void mediaview_play(HWND hwnd);
void mediaview_pause(HWND hwnd);
void mediaview_toggle(HWND hwnd);
void mediaview_stop(HWND hwnd);

// One line for the status bar.
[[nodiscard]] std::string mediaview_status(HWND hwnd);

}  // namespace gdarc
