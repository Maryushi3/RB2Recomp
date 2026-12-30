// import_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]: the songs of a Clone Hero or YARG library as one folder package
// of Rock Band 2 (docs/song-import.md). The library is only read. --notes writes the notes of every song to a folder too.
// A line for each song goes to PACKAGE/import.tsv.

#include "game_text.h"
#include "song_audio.h"
#include "song_import.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "../thirdparty/rexglue-sdk/thirdparty/stb/stb_image.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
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

struct Result {
  std::string key, entry, line, state;
};

Result Convert(const fs::path& folder, const fs::path& library, const fs::path& package, const fs::path& notes_folder) {
  static constexpr std::string_view kStems[] = {"song",    "guitar",  "bass",    "rhythm",  "drums",    "drums_1",  "drums_2",
                                                "drums_3", "drums_4", "vocals",  "vocals_1", "vocals_2", "keys",     "crowd"};
  Result result;
  fs::path ini, mid, chart, picture;
  std::vector<fs::path> audio;
  for (const auto& entry : fs::directory_iterator(folder)) {
    std::string name = Utf8(entry.path().filename());
    for (char& c : name) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    const std::string stem = name.substr(0, name.rfind('.')), kind = name.substr(std::min(name.size(), name.rfind('.')));
    if (name == "song.ini") ini = entry.path();
    if (name == "notes.mid") mid = entry.path();
    if (name == "notes.chart") chart = entry.path();
    if (stem == "album" && (kind == ".png" || kind == ".jpg" || kind == ".jpeg")) picture = entry.path();
    if ((kind == ".ogg" || kind == ".opus" || kind == ".mp3" || kind == ".wav") &&
        std::find(std::begin(kStems), std::end(kStems), stem) != std::end(kStems)) {
      audio.push_back(entry.path());
    }
  }
  const import::Settings settings = import::ReadSettings(View(ReadFile(ini)));
  const import::Bytes file = ReadFile(mid.empty() ? chart : mid);
  import::Notes notes = import::ReadNotes(file, mid.empty(), settings, settings.Number("song_length", 0), false, GameText);
  Sound sound;
  if (!audio.empty() && notes.error.empty()) {
    std::sort(audio.begin(), audio.end());
    sound = SoundOf(audio, notes);
    if (sound.error.empty()) {
      notes = import::ReadNotes(file, mid.empty(), settings, sound.audio.ms, sound.audio.parts.contains("drum"), GameText);
    }
  }
  const import::Audio& wrapped = sound.audio;
  result.key = import::KeyFor(settings, file);
  rb3::Translated translated;
  rb3::Song song{result.key, "songs/" + result.key + "/" + result.key, false, false};
  if (!notes.error.empty()) {
    result.state = "failed: " + notes.error;
  } else if (!rb3::TranslateSong(song, notes.mid, {}, GameText, translated)) {
    result.state = "failed: the notes could not be translated";
  } else {
    if (!notes_folder.empty()) WriteFile(notes_folder / (result.key + ".mid"), {translated.mid});
    if (audio.empty()) {
      result.state = "no audio";
    } else if (!sound.error.empty()) {
      result.state = "failed: " + sound.error;
    } else {
      result.state = "ok";
      const import::Bytes art = picture.empty() ? import::Bytes{} : Picture(ReadFile(picture));
      if (!picture.empty() && art.empty()) result.state = "ok, picture not read";
      const fs::path to = package / "songs" / result.key;
      fs::create_directories(to / "gen");
      bool written = WriteFile(to / (result.key + ".mid"), {translated.mid}) &&
                     WriteFile(to / (result.key + ".mogg"), {wrapped.header, sound.file}) && WriteFile(to / (result.key + ".pan"), {}) &&
                     WriteFile(to / "gen" / (result.key + ".milo_xbox"), {translated.milo}) &&
                     WriteFile(to / "gen" / (result.key + "_weights.bin"), {translated.weights});
      if (!art.empty()) written = WriteFile(to / "gen" / (result.key + "_keep.png_xbox"), {art}) && written;
      if (written) {
        std::vector<rb3::Song> songs;
        result.entry = rb3::TranslateSongs(import::Entry(result.key, settings, notes, wrapped, !art.empty()),
                                           [](std::string_view s) { return std::string(s); },
                                           [](const rb3::Song&) { return true; }, songs);
        if (songs.size() != 1) result.state = "failed: the song's entry could not be read back";
      } else {
        result.state = "failed: could not be written";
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
  result.line = result.state + "\t" + result.key + "\t" + Utf8(fs::relative(folder, library)) + "\t" + levels + "\t" + times + "\t" + remarks;
  return result;
}

}  // namespace

int wmain(int count, wchar_t** arguments) {
  fs::path library, package, notes_folder;
  std::string only;
  for (int i = 1; i < count; ++i) {
    const std::wstring_view a = arguments[i];
    if (a == L"--notes" && i + 1 < count) {
      notes_folder = arguments[++i];
    } else if (a == L"--only" && i + 1 < count) {
      only = Utf8(arguments[++i]);
    } else {
      (library.empty() ? library : package) = a;
    }
  }
  if (library.empty() || package.empty()) {
    std::puts("import_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]");
    return 2;
  }
  std::vector<fs::path> folders;
  for (auto at = fs::recursive_directory_iterator(library, fs::directory_options::skip_permission_denied); at != fs::end(at); ++at) {
    if (!at->is_regular_file() || at->path().filename() != "song.ini") continue;
    const fs::path folder = at->path().parent_path();
    if (!fs::exists(folder / "notes.mid") && !fs::exists(folder / "notes.chart")) continue;
    if (only.empty() || Utf8(fs::relative(folder, library)).find(only) != std::string::npos) folders.push_back(folder);
  }
  std::sort(folders.begin(), folders.end());
  fs::create_directories(package / "songs");
  if (!notes_folder.empty()) fs::create_directories(notes_folder);

  std::vector<Result> results(folders.size());
  std::atomic<size_t> next = 0;
  std::vector<std::thread> workers;
  for (unsigned i = 0; i < std::clamp(std::thread::hardware_concurrency() * 2 / 3, 1u, 8u); ++i) {
    workers.emplace_back([&] {
      for (size_t n; (n = next++) < folders.size();) {
        try {
          results[n] = Convert(folders[n], library, package, notes_folder);
        } catch (const std::exception& e) {
          results[n].state = std::string("failed: ") + e.what();
          results[n].line = results[n].state + "\t\t" + Utf8(fs::relative(folders[n], library)) + "\t\t\t\t\t\t";
        }
      }
    });
  }
  for (std::thread& worker : workers) worker.join();

  std::string dta, report = "state\tkey\tfolder\tnotes\tfirst ms\tlast ms\tend ms\taudio ms\tremarks\n";
  std::map<std::string, int> states;
  std::map<std::string, size_t> keys;
  for (size_t n = 0; n < results.size(); ++n) {
    Result& r = results[n];
    if (const auto [same, fresh] = keys.try_emplace(r.key, n); !fresh && !r.key.empty()) {
      r.state = "the same song twice";
      r.line = r.state + r.line.substr(r.line.find('\t'));
    } else {
      dta += r.entry;
    }
    ++states[r.state];
    report += r.line + "\n";
  }
  WriteFile(package / "songs" / "songs.dta", {Span(dta)});
  WriteFile(package / "import.tsv", {Span(report)});
  std::printf("%zu songs\n", results.size());
  for (const auto& [state, number] : states) std::printf("%5d %s\n", number, state.c_str());
  return 0;
}
