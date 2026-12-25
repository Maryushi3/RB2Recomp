// rb2 - pro drums (see pro_drums.cpp, pro_drums_menu.cpp and pro_drums_charts.cpp).

#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace rex::filesystem {
class VirtualFileSystem;
}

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

// The user data's folder pro_drums, before the game starts.
void SetUpProDrumsFiles(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root);

// The cymbals' notes with a model and textures of their own: the folder's cymbals.mesh, rb2_cymbal.png_xbox,
// rb2_cymbal_ems.png_xbox and rb2_cymbal_norm.png_xbox.
struct CymbalVertex {
  float position[3], normal[3], uv[2];
};
struct CymbalModel {
  std::vector<CymbalVertex> vertices;
  std::vector<uint16_t> indices;  // three a face
};
inline constexpr int kCymbalModels = 5;  // red, yellow, blue, green, Overdrive
const std::vector<CymbalModel>& CymbalModels();  // all of them, or none

// The name under which the game finds a file of the folder that it opens as its own; null = not one.
const char* ProDrumsFile(std::string_view name);

}  // namespace rb2
