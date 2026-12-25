// rb2 - pro drums (see pro_drums.cpp).

#pragma once

#include <string_view>

namespace rb2 {

// A file the game opens: a song's notes (.mid) tell where the song is from.
void NoteSongFileOpened(std::string_view name);

}  // namespace rb2
