// rb2 - Rock Band 3's songs as Rock Band 2's: the files of a package translated in memory (rb3_translate.cpp;
// rb3_songs.cpp shows them to the game). Nothing here needs the game or the SDK.

#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rb2::rb3 {

using Bytes = std::vector<uint8_t>;

// A text of the file, whatever its encoding, as the bytes the game is to read.
using TextFor = std::function<std::string(std::string_view)>;

struct Song {
  std::string key;     // its name in songs.dta
  std::string path;    // "songs/<folder>/<name>", its files' without what follows
  bool own = false;    // already a Rock Band 2 song, as it is
  bool keys = false;   // no guitar: the keys are played on it
};

// songs.dta: every song's entry as Rock Band 2's. `keep` says whether a song can be played at all; `origin` is the
// source (game_origin) of the songs that name none, empty for none.
std::string TranslateSongs(std::string_view dta, const TextFor& text, const std::function<bool(const Song&)>& keep,
                           std::vector<Song>& songs, std::string_view origin = {});

struct Translated {
  Bytes mid, milo, weights;
  int cuts = 0;            // camera cuts
  bool made_up = false;    // the song has no cameras of its own
  bool from_milo = false;  // its cameras and lights were in the .milo, as Harmonix's are
};

// A song's notes with its cameras and lights, its lip sync, and the singer's weights. False: the .mid cannot be read.
bool TranslateSong(const Song& song, std::span<const uint8_t> mid, std::span<const uint8_t> milo, const TextFor& text,
                   Translated& out);

// A CharLipSync in the file a song of Rock Band 2 has it in; an empty one gives the file of a song without.
Bytes LipSyncFile(std::span<const uint8_t> lip_sync);

// UTF-8 if it is valid as such, else Windows-1252: as UTF-8.
std::string ToUtf8(std::string_view text);

}  // namespace rb2::rb3
