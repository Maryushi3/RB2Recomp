// rb2 - the audio of imported songs (docs/song-import.md): MP3, Opus and Vorbis files read, brought to one rate, and written
// as one Vorbis file. Nothing here needs the game.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace rb2::audio {

struct Sound {
  int rate = 0;
  std::vector<std::vector<float>> channels;  // all of one length
  std::string error;                         // not empty: not read

  size_t Length() const { return channels.empty() ? 0 : channels[0].size(); }
};

// What a player hears of the file: without the silence encoders add at both ends.
Sound Read(std::span<const uint8_t> file);

// The sound at another rate, one or two channels.
Sound At(const Sound& sound, int rate);

// Adds `other` (the same rate) to a stereo sound, which grows with it.
void Mix(Sound& into, const Sound& other);

// A Vorbis file, `quality` from -0.1 to 1. More than two channels are kept apart from each other. Empty: failed.
std::vector<uint8_t> Write(const Sound& sound, float quality);

// Makes a Vorbis file louder (or quieter) by about `db` without encoding it again: its samples are sums of products of the
// numbers in its codebooks, which are multiplied. Returns the change made, 0 when the file is not understood.
double Amplify(std::vector<uint8_t>& vorbis, double db);

// The loudness of ITU-R BS.1770-4 in LUFS, all channels as front ones; -70 for silence.
double Loudness(const Sound& sound);

// The furthest any sample goes; 1 is full scale.
float Peak(const Sound& sound);

}  // namespace rb2::audio
