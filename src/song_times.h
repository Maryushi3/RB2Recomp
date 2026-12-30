// rb2 - the songs' lengths and the time in the song on the screen (song_times.cpp).
#pragma once

#include <cstdint>
#include <string_view>

namespace rb2 {

// A text of the notes' file, as the game reads it: the one that ends the song says how long it is.
void NoteSongText(int32_t tick, std::string_view text);

}  // namespace rb2
