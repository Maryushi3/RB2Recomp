// rb2 - Clone Hero's and YARG's songs as Rock Band 2's (docs/song-import.md): a folder's notes.chart or notes.mid, its
// song.ini, audio and picture, turned into the files of a song package. Nothing here needs the game or the SDK.

#pragma once

#include "rb3_translate.h"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rb2::import {

using Bytes = rb3::Bytes;

// song.ini: its names in small letters, its texts UTF-8 without the markup of Clone Hero's (<color=...>).
struct Settings {
  std::map<std::string, std::string> values;

  std::string Text(const std::string& name) const;
  int Number(const std::string& name, int otherwise) const;
};
Settings ReadSettings(std::string_view ini);

// What a song has of an instrument, by the game's names: drum, bass, guitar, vocals.
struct PartInfo {
  int gems[4] = {};  // easy to expert; a singer's are the notes of the only level there is
};

// A syllable of the lyrics and its note.
struct Sung {
  double from = 0, to = 0;  // milliseconds
  int pitch = 0;
  std::string text;  // UTF-8, as charted; "+" goes on with the one before
};

// A charted weight of one of the face's poses, from the track LIPSYNC1: "[Ox_hi 140 hold]".
struct FaceKey {
  double ms = 0;
  std::string pose;
  uint8_t weight = 0;
  char way = 'l';  // to the pose's next one: evenly (l), slower at both ends (e), or at once when it comes (h)
};

struct Notes {
  Bytes mid;  // as Rock Band 3's, for rb3::TranslateSong
  std::map<std::string, PartInfo> parts;
  double first_ms = 0, last_ms = 0, end_ms = 0;
  int open_in_chord = 0;    // open notes left out of a chord
  int double_kicks = 0;     // of a second pedal: left out
  int taps = 0;             // on Expert, as are the next three
  int cut_short = 0;        // notes held on over or as an open note, which has no chords: they end there
  int held_over = 0;        // chords made of a note and the ones still held as it starts
  int uneven_chords = 0;    // chords of notes of different lengths, without those
  std::vector<Sung> sung;
  std::vector<FaceKey> face;  // in order
  double tempo = 120;       // beats a minute, on average
  bool pro_drums = false;
  bool guitar_is_keys = false;
  std::string error;        // not empty: no song came out
  std::vector<std::string> remarks;
};

// `audio_ms`: the audio's length, 0 if not known. `drums_apart`: the drums have two channels of their own. `text` turns UTF-8 into the bytes the game reads.
Notes ReadNotes(std::span<const uint8_t> file, bool chart, const Settings& settings, double audio_ms,
                bool drums_apart, const rb3::TextFor& text);

// The lip sync the syllables make (song_lips.cpp), a CharLipSync for rb3::LipSyncFile; empty without any.
Bytes LipSync(const std::vector<Sung>& sung, double song_ms);
// The charted one.
Bytes LipSync(const std::vector<FaceKey>& face, double song_ms);

// A Vorbis file as a .mogg that is not encrypted: the file as it is behind a seek table.
struct Audio {
  Bytes header;  // what goes before the file; empty: not a single Vorbis stream
  int channels = 0, rate = 0;
  double ms = 0;
  std::map<std::string, std::vector<int>> parts;  // the instruments' own channels, by the names of Notes::parts
  double volume = 0;                              // in dB, for all channels
};
Audio WrapVorbis(std::span<const uint8_t> ogg);

// 256 x 256 RGBA as the game's picture file (DXT1 with its smaller copies).
Bytes PictureFile(std::span<const uint8_t> rgba);
// 128 x 128 RGBA with what is transparent (DXT5).
Bytes IconFile(std::span<const uint8_t> rgba);

// The song's name for the game's files: letters, digits and _, its own for each song.
std::string KeyFor(const Settings& settings, std::span<const uint8_t> notes);

// The song's entry for songs.dta as Rock Band 3's (UTF-8), for rb3::TranslateSongs.
std::string Entry(const std::string& key, const Settings& settings, const Notes& notes, const Audio& audio, bool picture);

}  // namespace rb2::import
