// The songs of a Clone Hero or YARG library as one folder package of Rock Band 2 (docs/song-import.md). The library is only
// read. A line for each song goes to the package's import.tsv, and what is needed to import again to its import.txt.
//
// import_songs LIBRARY --into TITLE: for the launcher, into the game's folder of the user data (45410869). A package of the
// same library that is there is replaced; its songs that did not change are taken over. Told on the standard output (UTF-8):
//   songs ALL NEW       how many there are, and how many are to be converted
//   done NUMBER FOLDER  one more of the new ones
//   finishing           from here on it must not be stopped
//   ok SONGS NEW GONE FAILED, same SONGS FAILED (nothing to do), or error WHAT (none, write, busy, running, other)
// Without a LIBRARY it only mends what an import that was stopped left behind.
// import_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]: a package from nothing. --notes writes the notes of every song
// to a folder too.

#include "game_text.h"
#include "song_audio.h"
#include "song_import.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "../thirdparty/rexglue-sdk/thirdparty/stb/stb_image.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace rb2;

namespace {

import::Bytes ReadFile(const fs::path& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return {};
  import::Bytes bytes(size_t(file.tellg()));
  file.seekg(0);
  file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
  return bytes;
}

bool WriteFile(const fs::path& path, std::initializer_list<std::span<const uint8_t>> parts) {
  std::ofstream file(path, std::ios::binary);
  for (const auto part : parts) file.write(reinterpret_cast<const char*>(part.data()), std::streamsize(part.size()));
  return bool(file);
}

std::string Utf8(const fs::path& path) {
  const std::u8string s = path.u8string();
  return {reinterpret_cast<const char*>(s.data()), s.size()};
}

std::string_view View(const import::Bytes& b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }
std::span<const uint8_t> Span(std::string_view s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

std::string GameText(std::string_view utf8) {
  std::string out;
  if (!GameTextFromUtf8(utf8, out)) return std::string(utf8);
  for (size_t at = 0; (at = out.find("\\q", at)) != std::string::npos;) out.replace(at, 2, "\"");
  return out;
}

// The picture at 256 x 256, each pixel the mean of those it covers.
import::Bytes Picture(const import::Bytes& file) {
  int w = 0, h = 0, n = 0;
  stbi_uc* pixels = stbi_load_from_memory(file.data(), int(file.size()), &w, &h, &n, 4);
  if (!pixels) return {};
  import::Bytes small(256 * 256 * 4);
  for (int y = 0; y < 256; ++y) {
    const int y0 = int(int64_t(y) * h / 256), y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / 256));
    for (int x = 0; x < 256; ++x) {
      const int x0 = int(int64_t(x) * w / 256), x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / 256));
      for (int c = 0; c < 4; ++c) {
        uint64_t sum = 0;
        for (int sy = y0; sy < y1; ++sy) {
          for (int sx = x0; sx < x1; ++sx) sum += pixels[(size_t(sy) * size_t(w) + size_t(sx)) * 4 + size_t(c)];
        }
        small[size_t(y * 256 + x) * 4 + size_t(c)] = uint8_t(sum / uint64_t(int64_t(y1 - y0) * (x1 - x0)));
      }
    }
  }
  stbi_image_free(pixels);
  return import::PictureFile(small);
}

// The loudness songs are brought to, and how far their peaks may go then: the middle of 60 of Harmonix's own, as the game
// mixes them.
constexpr double kLoudness = -8.5, kPeak = 1.9;
constexpr int kRate = 44100;  // the game's own songs'

struct Sound {
  import::Audio audio;
  import::Bytes file;
  double loudness = -70, raised = 0;
  std::string error;
};

Sound SoundOf(const std::vector<fs::path>& files, const import::Notes& notes) {
  Sound out;
  audio::Sound all;
  const auto finish = [&] {
    out.loudness = audio::Loudness(all);
    const double most = 20 * std::log10(kPeak / std::max(0.01, double(audio::Peak(all))));
    out.audio.volume = std::clamp(kLoudness - out.loudness, -20.0, std::max(0.0, most));
    if (out.audio.volume <= 0) return;
    // The game takes volumes above 0 for 0: the file itself becomes louder.
    out.raised = audio::Amplify(out.file, out.audio.volume);
    out.audio.volume = 0;
    const auto parts = out.audio.parts;
    out.audio = import::WrapVorbis(out.file);
    out.audio.parts = parts;
  };
  if (files.size() == 1) {
    out.file = ReadFile(files[0]);
    out.audio = import::WrapVorbis(out.file);
    const audio::Sound read = audio::Read(out.file);
    if (!read.error.empty()) {
      out.error = read.error;
      return out;
    }
    audio::Mix(all, read);
    if (!out.audio.header.empty() && out.audio.channels <= 2 && out.audio.rate == kRate) {  // as it is
      if (read.channels.size() == 1) all.channels.pop_back();
      finish();
      return out;
    }
  }
  // What is no instrument's of the notes is in the background.
  std::map<std::string, audio::Sound> stems;
  const bool bass = std::any_of(files.begin(), files.end(), [](const fs::path& f) { return f.stem() == "bass"; });
  for (const fs::path& path : files) {
    const audio::Sound sound = audio::At(audio::Read(ReadFile(path)), kRate);
    if (!sound.error.empty()) {
      out.error = Utf8(path.filename()) + ": " + sound.error;
      return out;
    }
    std::string name = Utf8(path.stem());
    std::string part = name.starts_with("drums")    ? "drum"
                       : name.starts_with("vocals") ? "vocals"
                       : name == "rhythm" && !bass  ? "bass"
                                                    : name;
    if (notes.guitar_is_keys) part = part == "keys" ? "guitar" : part == "guitar" ? "song" : part;
    if (files.size() == 1 || !notes.parts.contains(part)) part = "song";
    audio::Mix(stems[part], sound);
  }
  size_t length = 0;
  for (const auto& [part, stem] : stems) length = std::max(length, stem.Length());
  audio::Sound apart;
  apart.rate = kRate;
  all = {};
  for (const char* part : {"drum", "bass", "guitar", "vocals", "song"}) {
    const auto stem = stems.find(part);
    if (stem == stems.end()) continue;
    audio::Mix(all, stem->second);
    for (auto& channel : stem->second.channels) {
      channel.resize(length);
      if (std::string_view(part) != "song") out.audio.parts[part].push_back(int(apart.channels.size()));
      apart.channels.push_back(std::move(channel));
    }
  }
  const auto parts = out.audio.parts;
  out.file = audio::Write(apart, 0.6f);
  out.audio = import::WrapVorbis(out.file);
  out.audio.parts = parts;
  if (out.audio.header.empty()) out.error = "could not be written";
  finish();
  return out;
}

// The files of a song's folder.
struct Source {
  fs::path folder, ini, mid, chart, picture;
  std::vector<fs::path> audio;
  std::string key, stamp;  // the song's name for the game, and what tells whether its files changed
};

Source Look(const fs::path& folder) {
  static constexpr std::string_view kStems[] = {"song",    "guitar",  "bass",    "rhythm",  "drums",    "drums_1",  "drums_2",
                                                "drums_3", "drums_4", "vocals",  "vocals_1", "vocals_2", "keys",     "crowd"};
  Source out;
  out.folder = folder;
  for (const auto& entry : fs::directory_iterator(folder)) {
    std::string name = Utf8(entry.path().filename());
    for (char& c : name) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    const std::string stem = name.substr(0, name.rfind('.')), kind = name.substr(std::min(name.size(), name.rfind('.')));
    if (name == "song.ini") out.ini = entry.path();
    if (name == "notes.mid") out.mid = entry.path();
    if (name == "notes.chart") out.chart = entry.path();
    if (stem == "album" && (kind == ".png" || kind == ".jpg" || kind == ".jpeg")) out.picture = entry.path();
    if ((kind == ".ogg" || kind == ".opus" || kind == ".mp3" || kind == ".wav") &&
        std::find(std::begin(kStems), std::end(kStems), stem) != std::end(kStems)) {
      out.audio.push_back(entry.path());
    }
  }
  std::sort(out.audio.begin(), out.audio.end());
  // Its texts, notes and picture whole, of its audio the names, sizes and ends: dates change when a library is copied.
  uint64_t hash = 0xCBF29CE484222325ull;
  const auto add = [&hash](std::span<const uint8_t> bytes) {
    for (const uint8_t b : bytes) hash = (hash ^ b) * 0x100000001B3ull;
    hash = (hash ^ bytes.size()) * 0x100000001B3ull;
  };
  const import::Bytes ini = ReadFile(out.ini), notes = ReadFile(out.mid.empty() ? out.chart : out.mid);
  add(ini);
  add(notes);
  if (!out.picture.empty()) add(ReadFile(out.picture));
  for (const fs::path& path : out.audio) {
    const std::string name = Utf8(path.filename()), size = std::to_string(fs::file_size(path));
    add(Span(name));
    add(Span(size));
    std::ifstream file(path, std::ios::binary);
    import::Bytes part(65536);
    for (const auto from : {std::ios::beg, std::ios::end}) {
      if (from == std::ios::end && fs::file_size(path) > part.size()) file.seekg(-std::streamoff(part.size()), from);
      file.read(reinterpret_cast<char*>(part.data()), std::streamsize(part.size()));
      add({part.data(), size_t(file.gcount())});
      file.clear();
    }
  }
  char text[24];
  std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash));
  out.stamp = text;
  out.key = import::KeyFor(import::ReadSettings(View(ini)), notes);
  return out;
}

struct Result {
  std::string entry, line, state;
  bool written = true;  // false: the package's drive did not take it
};

Result Convert(const Source& source, const fs::path& library, const fs::path& package, const fs::path& notes_folder) {
  Result result;
  const auto& [folder, ini, mid, chart, picture, audio, key, stamp] = source;
  const import::Settings settings = import::ReadSettings(View(ReadFile(ini)));
  const import::Bytes file = ReadFile(mid.empty() ? chart : mid);
  import::Notes notes = import::ReadNotes(file, mid.empty(), settings, settings.Number("song_length", 0), false, GameText);
  Sound sound;
  if (!audio.empty() && notes.error.empty()) {
    sound = SoundOf(audio, notes);
    if (sound.error.empty()) {
      notes = import::ReadNotes(file, mid.empty(), settings, sound.audio.ms, sound.audio.parts.contains("drum"), GameText);
    }
  }
  const import::Audio& wrapped = sound.audio;
  rb3::Translated translated;
  rb3::Song song{key, "songs/" + key + "/" + key, false, false};
  if (!notes.error.empty()) {
    result.state = "failed: " + notes.error;
  } else if (!rb3::TranslateSong(song, notes.mid, {}, GameText, translated)) {
    result.state = "failed: the notes could not be translated";
  } else {
    if (!notes_folder.empty()) WriteFile(notes_folder / (key + ".mid"), {translated.mid});
    if (audio.empty()) {
      result.state = "no audio";
    } else if (!sound.error.empty()) {
      result.state = "failed: " + sound.error;
    } else {
      result.state = "ok";
      const import::Bytes art = picture.empty() ? import::Bytes{} : Picture(ReadFile(picture));
      if (!picture.empty() && art.empty()) result.state = "ok, picture not read";
      const fs::path to = package / "songs" / key;
      fs::create_directories(to / "gen");
      bool written = WriteFile(to / (key + ".mid"), {translated.mid}) &&
                     WriteFile(to / (key + ".mogg"), {wrapped.header, sound.file}) && WriteFile(to / (key + ".pan"), {}) &&
                     WriteFile(to / "gen" / (key + ".milo_xbox"), {translated.milo}) &&
                     WriteFile(to / "gen" / (key + "_weights.bin"), {translated.weights});
      if (!art.empty()) written = WriteFile(to / "gen" / (key + "_keep.png_xbox"), {art}) && written;
      if (written) {
        std::vector<rb3::Song> songs;
        result.entry = rb3::TranslateSongs(import::Entry(key, settings, notes, wrapped, !art.empty()),
                                           [](std::string_view s) { return std::string(s); },
                                           [](const rb3::Song&) { return true; }, songs);
        if (songs.size() != 1) result.state = "failed: the song's entry could not be read back";
      } else {
        result.state = "failed: could not be written";
        result.written = false;
      }
    }
  }
  std::string levels, remarks;
  for (const auto& [part, info] : notes.parts) {
    levels += part + "=";
    for (const int n : info.gems) levels += std::to_string(n) + "/";
    levels.back() = ' ';
  }
  for (const std::string& r : notes.remarks) remarks += r + "; ";
  if (notes.open_in_chord) remarks += std::to_string(notes.open_in_chord) + " open notes left out of chords; ";
  if (notes.taps) remarks += std::to_string(notes.taps) + " taps; ";
  if (notes.cut_short) remarks += std::to_string(notes.cut_short) + " held notes cut short; ";
  if (notes.held_over) remarks += std::to_string(notes.held_over) + " chords with a held note; ";
  if (notes.uneven_chords) remarks += std::to_string(notes.uneven_chords) + " uneven chords; ";
  if (notes.double_kicks) remarks += std::to_string(notes.double_kicks) + " double kicks left out; ";
  if (notes.parts.contains("drum") && !notes.pro_drums) remarks += "no cymbals charted; ";
  for (const auto& [part, channels] : wrapped.parts) remarks += part + " apart; ";
  char volume[64];
  std::snprintf(volume, sizeof(volume), "%.1f LUFS %+.1f dB; ", sound.loudness, sound.raised + wrapped.volume);
  remarks += volume;
  char times[96];
  std::snprintf(times, sizeof(times), "%.0f\t%.0f\t%.0f\t%.0f", notes.first_ms, notes.last_ms, notes.end_ms, wrapped.ms);
  result.line = result.state + "\t" + key + "\t" + Utf8(fs::relative(folder, library)) + "\t" + levels + "\t" + times + "\t" + remarks;
  return result;
}

// The converter's version: songs of another one are converted again.
constexpr int kVersion = 1;
constexpr const char* kState = "import.txt";

struct Song {
  std::string stamp, key, folder, entry, line;  // no key: it could not be converted, and its line says why
};

// A package's import.txt: "rb2 import VERSION", "library PATH" (from the title's folder when on the same drive), "songs NUMBER",
// then STAMP KEY FROM SIZE for each song, the last two its part of songs.dta, and STAMP - LINE for one that failed.
struct State {
  fs::path package, library;
  std::map<std::string, Song> songs;  // by their stamps
};

bool SameFolder(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (fs::equivalent(a, b, ec)) return true;
  return CompareStringOrdinal(a.lexically_normal().c_str(), -1, b.lexically_normal().c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool ReadState(const fs::path& package, const fs::path& title, State& out) {
  std::ifstream file(package / kState, std::ios::binary);
  std::string line;
  if (!std::getline(file, line) || !line.starts_with("rb2 import ")) return false;
  out.package = package;
  const bool current = line == "rb2 import " + std::to_string(kVersion);
  const import::Bytes dta = ReadFile(package / "songs" / "songs.dta");
  while (std::getline(file, line)) {
    if (line.starts_with("library ")) {
      const std::string path = line.substr(8);
      out.library = (title / fs::path(std::u8string(path.begin(), path.end()))).lexically_normal();
    } else if (current && !line.starts_with("songs ")) {
      std::istringstream words(line);
      Song song;
      size_t from = 0, size = 0;
      words >> song.stamp >> song.key;
      if (song.key == "-") {
        song.key.clear();
        song.line = line.substr(std::min(line.size(), song.stamp.size() + 3));
      } else {
        words >> from >> size;
        if (!words || from > dta.size() || size > dta.size() - from) continue;
        song.entry.assign(View(dta).substr(from, size));
        // Only what is as it was written.
        if (song.entry.find(song.key) == std::string::npos || !fs::exists(package / "songs" / song.key / (song.key + ".mogg"))) continue;
      }
      out.songs[song.stamp] = std::move(song);
    }
  }
  return !out.library.empty();
}

// For the launcher: one line, at once.
std::mutex g_tell;
void Tell(const std::string& line) {
  std::lock_guard lock(g_tell);
  std::printf("%s\n", line.c_str());
  std::fflush(stdout);
}

struct Folders {
  fs::path title, on, off, making, old;
  explicit Folders(const fs::path& t)
      : title(t), on(t / "00000002"), off(t / "Disabled DLC"), making(t / "Importing"), old(t / "Import replaced") {}
};

// A name the game has not seen: its song cache knows a package's songs by it.
fs::path FreshName(const fs::path& parent) {
  SYSTEMTIME now;
  GetLocalTime(&now);
  char name[48];
  for (int n = now.wSecond;; ++n) {
    std::snprintf(name, sizeof(name), "Imported-%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, n);
    if (!fs::exists(parent / name)) return parent / name;
  }
}

// An import that ended while it replaced a package: the package gets back the songs it gave away. One that ended earlier or
// later left only what is not needed.
void Recover(const Folders& at) {
  std::error_code ec;
  if (fs::exists(at.old / kState)) {
    if (fs::exists(at.making)) {
      for (const auto& song : fs::directory_iterator(at.making / "songs", ec)) {
        std::error_code kept;
        if (song.is_directory() && !fs::exists(at.old / "songs" / song.path().filename())) {
          fs::rename(song.path(), at.old / "songs" / song.path().filename(), kept);
        }
      }
      fs::rename(at.old, FreshName(at.on));
    }
  }
  fs::remove_all(at.old, ec);
  fs::remove_all(at.making, ec);
}

int Import(const fs::path& library, const Folders* at, fs::path package, const fs::path& notes_folder, const std::string& only) {
  State old;
  fs::path parent;
  if (at) {
    Recover(*at);
    parent = at->on;
    for (const fs::path& where : {at->on, at->off}) {
      std::error_code ec;
      for (const auto& entry : fs::directory_iterator(where, ec)) {
        State state;
        if (!old.package.empty() || !entry.is_directory() || !ReadState(entry.path(), at->title, state)) continue;
        if (!SameFolder(state.library, library)) continue;
        old = std::move(state);
        parent = where;
      }
    }
    package = at->making;
  }
  std::vector<fs::path> folders;
  for (auto entry = fs::recursive_directory_iterator(library, fs::directory_options::skip_permission_denied); entry != fs::end(entry);
       ++entry) {
    if (!entry->is_regular_file() || entry->path().filename() != "song.ini") continue;
    const fs::path folder = entry->path().parent_path();
    if (!fs::exists(folder / "notes.mid") && !fs::exists(folder / "notes.chart")) continue;
    if (only.empty() || Utf8(fs::relative(folder, library)).find(only) != std::string::npos) folders.push_back(folder);
  }
  if (folders.empty()) {
    Tell(at ? "error none" : "no songs");
    return 1;
  }
  std::sort(folders.begin(), folders.end());

  const auto in_parallel = [](size_t count, const auto& work) {
    std::atomic<size_t> next = 0;
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency() * 2 / 3, 1u, 8u); ++i) {
      workers.emplace_back([&] {
        for (size_t n; (n = next++) < count;) work(n);
      });
    }
    for (std::thread& worker : workers) worker.join();
  };
  const auto name_of = [&](size_t n) { return Utf8(fs::relative(folders[n], library)); };
  const auto failure = [&](size_t n, const std::string& why) {
    return Result{{}, "failed: " + why + "\t\t" + name_of(n) + "\t\t\t\t\t\t", "failed: " + why};
  };

  std::vector<Source> sources(folders.size());
  std::vector<Result> results(folders.size());
  in_parallel(folders.size(), [&](size_t n) {
    try {
      sources[n] = Look(folders[n]);
    } catch (const std::exception& e) {
      sources[n] = {};
      results[n] = failure(n, e.what());
    }
  });
  // The first folder of a song counts; what the old package has of it is taken over.
  std::set<std::string> keys, taken;
  std::vector<size_t> to_convert;
  for (size_t n = 0; n < folders.size(); ++n) {
    if (!results[n].state.empty()) continue;
    if (!keys.insert(sources[n].key).second) {
      results[n].state = "the same song twice";
      results[n].line = results[n].state + "\t" + sources[n].key + "\t" + name_of(n) + "\t\t\t\t\t\t";
    } else if (const auto had = old.songs.find(sources[n].stamp); had != old.songs.end()) {
      const Song& song = had->second;
      if (song.key.empty()) {
        results[n].line = song.line;
        results[n].state = song.line.substr(0, song.line.find('\t'));
      } else {
        taken.insert(song.key);
        results[n].entry = song.entry;
        results[n].state = "ok";
      }
    } else {
      to_convert.push_back(n);
    }
  }
  size_t had = 0, gone = 0;
  for (const auto& [stamp, song] : old.songs) {
    had += !song.key.empty();
    gone += !song.key.empty() && !keys.contains(song.key);
  }
  const auto failed = [&] {
    return std::count_if(results.begin(), results.end(), [](const Result& r) { return r.state.starts_with("failed") || r.state == "no audio"; });
  };
  if (at) {
    Tell("songs " + std::to_string(folders.size()) + " " + std::to_string(to_convert.size()));
    if (to_convert.empty() && !old.package.empty() && taken.size() == had) {
      Tell("same " + std::to_string(taken.size()) + " " + std::to_string(failed()));
      return 0;
    }
  }
  fs::create_directories(package / "songs");
  if (!notes_folder.empty()) fs::create_directories(notes_folder);

  std::atomic<size_t> done = 0;
  std::atomic<bool> full = false;
  in_parallel(to_convert.size(), [&](size_t i) {
    const size_t n = to_convert[i];
    if (full) return;
    try {
      results[n] = Convert(sources[n], library, package, notes_folder);
    } catch (const fs::filesystem_error& e) {
      results[n] = failure(n, e.what());
      results[n].written = false;
    } catch (const std::exception& e) {
      results[n] = failure(n, e.what());
    }
    if (at && !results[n].written) full = true;
    if (at) Tell("done " + std::to_string(++done) + " " + Utf8(folders[n].filename()));
  });
  if (full) {
    Recover(*at);
    Tell("error write");
    return 1;
  }

  // The list of what is taken over comes from the old package's.
  std::map<std::string, std::string> lines;
  if (!taken.empty()) {
    const import::Bytes report = ReadFile(old.package / "import.tsv");
    std::istringstream text{std::string(View(report))};
    for (std::string line; std::getline(text, line);) {
      const size_t from = line.find('\t') + 1;
      lines.emplace(line.substr(from, line.find('\t', from) - from), line);
    }
  }
  std::string dta, songs, report = "state\tkey\tfolder\tnotes\tfirst ms\tlast ms\tend ms\taudio ms\tremarks\n";
  std::map<std::string, int> states;
  size_t count = 0;
  for (size_t n = 0; n < results.size(); ++n) {
    Result& r = results[n];
    if (r.line.empty()) r.line = lines[sources[n].key];
    if (!r.entry.empty()) {
      songs += sources[n].stamp + " " + sources[n].key + " " + std::to_string(dta.size()) + " " + std::to_string(r.entry.size()) + "\n";
      dta += r.entry;
      ++count;
    } else if (!sources[n].stamp.empty() && r.state != "the same song twice") {
      songs += sources[n].stamp + " - " + r.line + "\n";
    }
    ++states[r.state];
    report += r.line + "\n";
  }
  if (count == 0) {
    if (at) Recover(*at);
    Tell(at ? "error none" : "no song could be converted");
    return 1;
  }
  const fs::path from = at ? at->title : package;
  const std::string state = "rb2 import " + std::to_string(kVersion) + "\nlibrary " + Utf8(library.lexically_proximate(from)) + "\nsongs " +
                            std::to_string(count) + "\n" + songs;
  if (!WriteFile(package / "songs" / "songs.dta", {Span(dta)}) || !WriteFile(package / "import.tsv", {Span(report)}) ||
      !WriteFile(package / kState, {Span(state)})) {
    if (at) Recover(*at);
    Tell("error write");
    return 1;
  }
  if (!at) {
    std::printf("%zu songs\n", results.size());
    for (const auto& [name, number] : states) std::printf("%5d %s\n", number, name.c_str());
    return 0;
  }

  Tell("finishing");
  try {
    if (!old.package.empty()) {
      fs::rename(old.package, at->old);  // not while the game has a file of it open
      for (const std::string& key : taken) fs::rename(at->old / "songs" / key, package / "songs" / key);
    }
    fs::create_directories(parent);
    fs::rename(package, FreshName(parent));
  } catch (const fs::filesystem_error&) {
    Recover(*at);
    Tell("error busy");
    return 1;
  }
  std::error_code ec;
  fs::remove_all(at->old, ec);
  Tell("ok " + std::to_string(count) + " " + std::to_string(count - taken.size()) + " " + std::to_string(gone) + " " +
       std::to_string(failed()));
  return 0;
}

}  // namespace

int wmain(int count, wchar_t** arguments) {
  fs::path library, package, notes_folder, title;
  std::string only;
  for (int i = 1; i < count; ++i) {
    const std::wstring_view a = arguments[i];
    if (a == L"--notes" && i + 1 < count) {
      notes_folder = arguments[++i];
    } else if (a == L"--only" && i + 1 < count) {
      only = Utf8(arguments[++i]);
    } else if (a == L"--into" && i + 1 < count) {
      title = arguments[++i];
    } else {
      (library.empty() ? library : package) = a;
    }
  }
  if (title.empty() ? package.empty() : !package.empty()) {
    std::puts("import_songs [LIBRARY] --into TITLE\nimport_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]");
    return 2;
  }
  _setmode(_fileno(stdout), _O_BINARY);
  if (!library.empty()) library = fs::absolute(library).lexically_normal();
  if (!library.has_filename() && library != library.root_path()) library = library.parent_path();
  if (title.empty()) return Import(library, nullptr, package, notes_folder, only);
  const Folders at(fs::absolute(title).lexically_normal());
  const HANDLE one = CreateMutexW(nullptr, TRUE, L"Local\\rb2-import-songs");
  if (!one || GetLastError() == ERROR_ALREADY_EXISTS) {
    Tell("error running");
    return 1;
  }
  SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
  try {
    if (library.empty()) {
      Recover(at);
      return 0;
    }
    if (!fs::is_directory(library)) {
      Tell("error none");
      return 1;
    }
    return Import(library, &at, {}, notes_folder, only);
  } catch (const std::exception& e) {
    Tell(std::string("error other ") + e.what());
    return 1;
  }
}
