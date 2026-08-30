// Handing a payload to the system default application.
//
// Decoding and playback now live in audio.hpp and video.hpp -- everything the
// game ships plays inside the window. This remains for the cases where the
// point is to leave: a payload no in-app decoder handles, or a file the user
// wants to open in their own player.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace gdarc {

// Writes `data` to a temp file named after `suggestedName` and opens it with
// the system default handler. Returns the path, or empty on failure.
[[nodiscard]] std::wstring open_externally(std::span<const std::uint8_t> data,
                                           std::string_view suggestedName,
                                           std::string& error);

}  // namespace gdarc
