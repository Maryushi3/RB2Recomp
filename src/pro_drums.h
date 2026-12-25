// rb2 - pro drums (see pro_drums.cpp and pro_drums_menu.cpp).

#pragma once

#include <cstdint>
#include <string_view>

namespace rb2 {

// A file the game opens: a song's notes (.mid) tell where the song is from.
void NoteSongFileOpened(std::string_view name);

// The player's last answer in the menus: pro drums (also before the first one) or drums.
bool ProDrumsChosen(const uint8_t* base);

}  // namespace rb2
