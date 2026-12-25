// rb2 - pro drums (see pro_drums.cpp, pro_drums_menu.cpp and pro_drums_charts.cpp).

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace rb2 {

// A file the game opens: a song's notes (.mid) tell where the song is from.
void NoteSongFileOpened(std::string_view name);

// The player's last answer in the menus: pro drums (also before the first one) or drums.
bool ProDrumsChosen(const uint8_t* base);

// From this tick on the notes of a lane (2 yellow, 3 blue, 4 green) are toms, or no longer.
struct TomMarker {
  int32_t tick;
  int lane;
  bool on;
};

// The tom markers of a song's .mid, in order; empty = none.
std::vector<TomMarker> TomMarkers(std::span<const uint8_t> mid);

// Those that the user data's folder pro_drums has for a song without its own.
std::vector<TomMarker> AddedTomMarkers(std::string_view song);
void SetUpProDrumsCharts(const std::filesystem::path& user_data_root);

}  // namespace rb2
