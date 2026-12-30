// rb2 - Clone Hero's and YARG's songs as Rock Band 2's (docs/song-import.md).
//
// Both kinds of notes are read into the same parts (Part), then written as one .mid of Rock Band's kind, 480 ticks a beat.
// What a strummed and what a hammered note is differs between the formats and the games, so it is worked out here by the
// source's own rules and written for each note as a forced one (101 and 102 for Expert, 89 and 90 for Hard).

#include "song_import.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <optional>
#include <set>
#include <utility>

namespace rb2::import {
namespace {

constexpr uint32_t kDivision = 480;
constexpr int kExpert = 3;
constexpr uint8_t kTapNote = 104;  // Clone Hero's mark for taps, read by src/open_notes.cpp
constexpr uint32_t kShort = 60;  // a note without a sustain, in ticks

std::string Lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
  return out;
}

std::string_view Trim(std::string_view s) {
  while (!s.empty() && uint8_t(s.front()) <= ' ') s.remove_prefix(1);
  while (!s.empty() && uint8_t(s.back()) <= ' ') s.remove_suffix(1);
  return s;
}

std::string_view Unquoted(std::string_view s) {
  s = Trim(s);
  if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
  return s;
}

std::optional<double> Real(std::string_view s) {
  s = Trim(s);
  if (!s.empty() && s.front() == '+') s.remove_prefix(1);
  double value = 0;
  const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
  if (result.ec != std::errc()) return std::nullopt;
  return value;
}

std::vector<std::string_view> Words(std::string_view s) {
  std::vector<std::string_view> words;
  while (!(s = Trim(s)).empty()) {
    size_t n = 0;
    while (n < s.size() && uint8_t(s[n]) > ' ') ++n;
    words.push_back(s.substr(0, n));
    s.remove_prefix(n);
  }
  return words;
}

template <typename Line>
void EachLine(std::string_view text, Line&& line) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  while (!text.empty()) {
    const size_t end = std::min(text.find('\n'), text.size());
    line(Trim(text.substr(0, end)));
    text.remove_prefix(std::min(end + 1, text.size()));
  }
}

// Without Unity's markup: <color=#38d0fc>, </b>... Other text in <> stays.
std::string WithoutMarkup(std::string_view s) {
  static constexpr std::string_view kTags[] = {"color", "b",   "i",    "size",  "u",       "s",
                                               "sup",   "sub", "font", "alpha", "material", "mark"};
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '<') {
      const size_t end = s.find('>', i);
      if (end != std::string_view::npos) {
        std::string_view tag = s.substr(i + 1, end - i - 1);
        if (tag.starts_with('/')) tag.remove_prefix(1);
        const std::string name = Lower(tag.substr(0, tag.find_first_of("= ")));
        if (std::find(std::begin(kTags), std::end(kTags), name) != std::end(kTags)) {
          i = end;
          continue;
        }
      }
    }
    out += s[i];
  }
  return std::string(Trim(out));
}

// --- What both formats are read into ---

struct Range {
  uint32_t from, to;
  bool Has(uint32_t tick) const { return tick >= from && tick < to; }
};
bool In(const std::vector<Range>& ranges, uint32_t tick) {
  return std::any_of(ranges.begin(), ranges.end(), [&](const Range& r) { return r.Has(tick); });
}

constexpr size_t kOpenLane = 5;
struct Gem {
  uint32_t length = 0;                 // the longest note's
  std::array<uint32_t, 6> lengths{};  // guitar: by lane, the open note's last
  uint8_t lanes = 0;    // guitar: green to orange; drums: kick, red, yellow, blue, green
  uint8_t cymbals = 0;  // drums, by lane
  bool open = false, tap = false;
  bool flip = false;                       // .chart: the other of what the note is by itself
  bool force_hopo = false, force_strum = false;  // .mid
};
using Level = std::map<uint32_t, Gem>;

struct Text {
  uint32_t tick;
  std::string text;
};
struct Event {
  uint32_t tick;
  uint8_t status;
  Bytes data;  // of a meta event: its type, then its bytes

  bool On() const { return status >> 4 == 9 && data[1] != 0; }
  bool Off() const { return status >> 4 == 8 || (status >> 4 == 9 && data[1] == 0); }
  bool IsText() const { return status == 0xFF && (data[0] == 1 || data[0] == 5); }
  std::string_view Words() const { return {reinterpret_cast<const char*>(data.data()) + 1, data.size() - 1}; }
};
using Track = std::vector<Event>;

struct Part {
  Level levels[4];
  std::vector<Range> power, solos, fills;
  std::vector<std::pair<uint8_t, Range>> moves;  // the hands' and the drummer's notes
  std::vector<Text> texts;
  bool there = false;

  bool Empty() const {
    return std::all_of(std::begin(levels), std::end(levels), [](const Level& l) { return l.empty(); });
  }
};

struct Source {
  uint32_t resolution = kDivision;
  std::map<uint32_t, uint32_t> tempo;                       // microseconds a beat
  std::map<uint32_t, std::pair<int, int>> signatures;      // beats a bar, and the beat's note as a power of two
  Part guitar, bass, rhythm, keys, drums;
  bool pro = false, five_lanes = false;
  uint32_t hopo_gap = 0, sustain_from = 0;
  bool chord_stops_hopo = false;  // no hammer-on to a note of the chord before
  Track vocals, venue, beat, face;
  std::vector<Text> events;
  double delay_ms = 0;  // the notes come so much later than the beats say
};

// --- .mid ---

struct Reader {
  std::span<const uint8_t> d;
  size_t at = 0;
  bool bad = false;

  uint8_t Byte() {
    if (at >= d.size()) {
      bad = true;
      return 0;
    }
    return d[at++];
  }
  uint32_t Variable() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const uint8_t b = Byte();
      v = v << 7 | (b & 0x7F);
      if (b < 0x80) break;
    }
    return v;
  }
  Bytes Take(size_t n) {
    if (n > d.size() - at) {
      bad = true;
      n = d.size() - at;
    }
    Bytes out(d.begin() + ptrdiff_t(at), d.begin() + ptrdiff_t(at + n));
    at += n;
    return out;
  }
};

Track ReadTrack(std::span<const uint8_t> d) {
  Reader r{d};
  Track track;
  uint32_t tick = 0;
  uint8_t running = 0;
  while (r.at < d.size() && !r.bad) {
    tick += r.Variable();
    uint8_t status = r.Byte();
    if (status == 0xFF) {
      Bytes data{r.Byte()};
      const Bytes rest = r.Take(r.Variable());
      data.insert(data.end(), rest.begin(), rest.end());
      if (data[0] == 0x2F) break;
      track.push_back({tick, status, std::move(data)});
    } else if (status == 0xF0 || status == 0xF7) {
      track.push_back({tick, 0xF0, r.Take(r.Variable())});
    } else {
      Bytes data;
      if (status & 0x80) {
        running = status;
      } else {
        data.push_back(status);
        status = running;
      }
      if (status < 0x80) break;  // damaged
      const size_t count = status >> 4 == 12 || status >> 4 == 13 ? 1 : 2;
      while (data.size() < count) data.push_back(r.Byte());
      if (r.bad) break;
      track.push_back({tick, status, std::move(data)});
    }
  }
  return track;
}

std::string NameOf(const Track& t) {
  for (const Event& e : t) {
    if (e.status == 0xFF && e.data[0] == 3) return std::string(Trim(e.Words()));
  }
  return {};
}

// The notes of a track by pitch, each from its start to its end.
using Pitches = std::array<std::vector<Range>, 128>;
Pitches NotesOf(const Track& t) {
  Pitches notes;
  std::array<std::optional<uint32_t>, 128> on;
  for (const Event& e : t) {
    if (e.status >> 4 != 8 && e.status >> 4 != 9) continue;
    const uint8_t pitch = e.data[0] & 0x7F;
    if (on[pitch] && (e.Off() || e.tick > *on[pitch])) {
      notes[pitch].push_back({*on[pitch], std::max(e.tick, *on[pitch] + 1)});
      on[pitch].reset();
    }
    if (e.On()) on[pitch] = e.tick;
  }
  for (auto& list : notes) std::sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.from < b.from; });
  return notes;
}

std::string RockBandText(std::string_view s) {
  std::string text(Trim(s));
  if (text.starts_with("[mix_")) std::replace(text.begin(), text.end(), '_', ' ');
  return text;
}

// The texts the game knows within an instrument's track.
bool Known(const std::string& text, bool drums) {
  static constexpr std::string_view kMoods[] = {"[idle]",    "[idle_realtime]", "[idle_intense]", "[play]",
                                                "[mellow]", "[intense]",       "[play_solo]"};
  if (std::find(std::begin(kMoods), std::end(kMoods), text) != std::end(kMoods)) return true;
  if (!drums) return text.starts_with("[map ") && text.ends_with("]");
  if (text == "[ride_side_true]" || text == "[ride_side_false]") return true;
  if (text.size() < 14 || !text.starts_with("[mix ") || !text.ends_with("]")) return false;  // [mix 3 drums0d]
  if (text[5] < '0' || text[5] > '3' || text.compare(6, 6, " drums") != 0 || text[12] < '0' || text[12] > '5') return false;
  const std::string kind = text.substr(13, text.size() - 14);
  return kind.empty() || kind == "d" || kind == "dnoflip" || kind == "easy" || kind == "easynokick";
}

// The start of a note a few ticks off the others of its chord.
uint32_t Joined(const Level& level, uint32_t tick, uint32_t near) {
  auto at = level.upper_bound(tick);
  if (at != level.begin() && tick - std::prev(at)->first <= near) return std::prev(at)->first;
  return tick;
}

void ReadCommon(const Track& t, const Pitches& p, bool drums, const Settings& settings, Part& part) {
  part.there = true;
  const bool old_power = p[116].empty() && settings.Number("multiplier_note", 116) == 103;
  part.power = p[old_power ? 103 : 116];
  if (!old_power) part.solos = p[103];
  for (const Event& e : t) {
    if (!e.IsText()) continue;
    std::string text = RockBandText(e.Words());
    if (Known(text, drums)) part.texts.push_back({e.tick, std::move(text)});
  }
}

// Phase Shift's marks in system exclusive events: "PS" 0, 0, level (255: all), kind, on or off.
std::vector<Range> Marks(const Track& t, int level, uint8_t kind) {
  std::vector<Range> ranges;
  std::map<uint8_t, uint32_t> on;
  for (const Event& e : t) {
    if (e.status != 0xF0 || e.data.size() < 7 || std::memcmp(e.data.data(), "PS\0", 4) != 0) continue;
    if (e.data[3] != 0 || e.data[5] != kind || (e.data[4] != 0xFF && e.data[4] != level)) continue;
    const auto from = on.find(e.data[4]);
    if (e.data[6] != 0) {
      if (from == on.end()) on[e.data[4]] = e.tick;
    } else if (from != on.end()) {
      ranges.push_back({from->second, std::max(e.tick, from->second + 1)});
      on.erase(from);
    }
  }
  return ranges;
}

Part GuitarOf(const Track& t, const Settings& settings, uint32_t resolution) {
  Part part;
  const Pitches p = NotesOf(t);
  ReadCommon(t, p, false, settings, part);
  bool enhanced = false;
  for (const Event& e : t) {
    if (e.IsText()) enhanced |= Trim(e.Words()) == "[ENHANCED_OPENS]" || Trim(e.Words()) == "ENHANCED_OPENS";
  }
  const uint32_t near = resolution / 48;
  for (int l = 0; l < 4; ++l) {
    const size_t base = 60 + size_t(l) * 12;
    std::vector<std::pair<uint32_t, std::pair<int, uint32_t>>> all;  // start, lane (-1: open), length
    for (int lane = enhanced ? -1 : 0; lane < 5; ++lane) {
      for (const Range& r : p[size_t(int(base) + lane)]) all.push_back({r.from, {lane, r.to - r.from}});
    }
    std::sort(all.begin(), all.end());
    const std::vector<Range> open = Marks(t, l, 1), taps = Marks(t, l, 4);
    Level& level = part.levels[l];
    for (const auto& [start, note] : all) {
      Gem& gem = level[Joined(level, start, near)];
      const bool is_open = note.first < 0 || (note.first == 0 && In(open, start));
      if (is_open) {
        gem.open = true;
      } else {
        gem.lanes |= uint8_t(1 << note.first);
      }
      gem.length = std::max(gem.length, note.second);
      uint32_t& own = gem.lengths[is_open ? kOpenLane : size_t(note.first)];
      own = std::max(own, note.second);
      gem.tap |= In(taps, start) || In(p[104], start);
      gem.force_hopo |= In(p[base + 5], start);
      gem.force_strum |= In(p[base + 6], start);
    }
  }
  for (uint8_t pitch = 40; pitch < (enhanced ? 59 : 60); ++pitch) {
    for (const Range& r : p[pitch]) part.moves.push_back({pitch, r});
  }
  return part;
}

// Five lanes (red, yellow cymbal, blue, orange cymbal, green) on Rock Band's four, with their cymbals.
void AddDrum(Gem& gem, int lane, bool cymbal, bool five) {
  if (five && lane == 4) cymbal = true;
  if (five && lane == 5) lane = 4, cymbal = false;
  if (five && lane == 2) cymbal = true;
  if (five && lane == 3) cymbal = false;
  gem.lanes |= uint8_t(1 << lane);
  if (cymbal) gem.cymbals |= uint8_t(1 << lane);
}

void DrumsOf(const Track& t, const Settings& settings, Source& s, int& double_kicks) {
  const Pitches p = NotesOf(t);
  ReadCommon(t, p, true, settings, s.drums);
  s.five_lanes = settings.Number("five_lane_drums", 0) != 0 || !p[101].empty();
  const std::string pro = Lower(settings.Text("pro_drums"));
  s.pro = !p[110].empty() || !p[111].empty() || !p[112].empty() || pro == "true" || pro == "1" || s.five_lanes;
  double_kicks += int(p[95].size());
  for (int l = 0; l < 4; ++l) {
    const size_t base = 60 + size_t(l) * 12;
    std::vector<std::pair<uint32_t, int>> all;
    for (int lane = 0; lane < (s.five_lanes ? 6 : 5); ++lane) {
      for (const Range& r : p[base + size_t(lane)]) all.push_back({r.from, lane});
    }
    std::sort(all.begin(), all.end());
    Level& level = s.drums.levels[l];
    for (const auto& [start, lane] : all) {
      const bool cymbal = s.pro && lane >= 2 && lane <= 4 && !In(p[108 + size_t(lane)], start);
      AddDrum(level[Joined(level, start, s.resolution / 48)], lane, cymbal, s.five_lanes);
    }
  }
  s.drums.fills = p[120];
  for (uint8_t pitch = 24; pitch < 52; ++pitch) {
    for (const Range& r : p[pitch]) s.drums.moves.push_back({pitch, r});
  }
}

bool ReadMid(std::span<const uint8_t> d, const Settings& settings, Source& s, Notes& out) {
  const auto big = [&](size_t at, size_t n) {
    uint32_t v = 0;
    for (size_t i = 0; i < n; ++i) v = v << 8 | d[at + i];
    return v;
  };
  if (d.size() < 22 || std::memcmp(d.data(), "MThd", 4) != 0) {
    out.error = "notes.mid is not a MIDI file";
    return false;
  }
  s.resolution = big(12, 2);
  if (s.resolution == 0 || s.resolution >= 0x8000) {
    out.error = "notes.mid has no beats";
    return false;
  }
  std::set<std::string> seen;
  for (size_t at = 8 + size_t(big(4, 4)); at + 8 <= d.size();) {
    const size_t length = std::min<size_t>(big(at + 4, 4), d.size() - at - 8);
    Track t;
    if (std::memcmp(d.data() + at, "MTrk", 4) == 0) t = ReadTrack(d.subspan(at + 8, length));
    at += 8 + length;
    for (const Event& e : t) {
      if (e.status != 0xFF) continue;
      if (e.data[0] == 0x51 && e.data.size() >= 4) {
        s.tempo[e.tick] = uint32_t(e.data[1]) << 16 | uint32_t(e.data[2]) << 8 | e.data[3];
      } else if (e.data[0] == 0x58 && e.data.size() >= 3) {
        s.signatures[e.tick] = {e.data[1], e.data[2]};
      }
    }
    const std::string name = NameOf(t);
    if (name.empty() || !seen.insert(name).second) continue;
    if (name == "PART GUITAR" || name == "T1 GEMS") {
      if (s.guitar.Empty()) s.guitar = GuitarOf(t, settings, s.resolution);
    } else if (name == "PART BASS") {
      s.bass = GuitarOf(t, settings, s.resolution);
    } else if (name == "PART RHYTHM") {
      s.rhythm = GuitarOf(t, settings, s.resolution);
    } else if (name == "PART KEYS") {
      s.keys = GuitarOf(t, settings, s.resolution);
    } else if (name == "PART DRUMS") {
      DrumsOf(t, settings, s, out.double_kicks);
    } else if (name == "PART VOCALS") {
      s.vocals = std::move(t);
    } else if (name == "LIPSYNC1") {
      s.face = std::move(t);
    } else if (name == "VENUE") {
      s.venue = std::move(t);
    } else if (name == "BEAT") {
      s.beat = std::move(t);
    } else if (name == "EVENTS") {
      for (const Event& e : t) {
        if (e.IsText()) s.events.push_back({e.tick, std::string(Trim(e.Words()))});
      }
    }
  }
  // Clone Hero's and YARG's: a third of a beat, unless the song says otherwise.
  const int gap = settings.Number("hopo_frequency", 0);
  const std::string eighths = Lower(settings.Text("eighthnote_hopo"));
  s.hopo_gap = gap > 0 ? uint32_t(gap) : eighths == "1" || eighths == "true" ? s.resolution / 2 + 1 : s.resolution / 3 + 1;
  s.sustain_from = uint32_t(std::max(0, settings.Number("sustain_cutoff_threshold", int(s.resolution / 3 + 1))));
  s.chord_stops_hopo = true;
  s.delay_ms = settings.Number("delay", 0);
  return true;
}

// --- .chart ---

bool ReadChart(std::span<const uint8_t> d, const Settings& settings, Source& s, Notes& out) {
  const std::string text = rb3::ToUtf8({reinterpret_cast<const char*>(d.data()), d.size()});
  static constexpr std::string_view kLevels[] = {"Easy", "Medium", "Hard", "Expert"};
  s.resolution = 192;
  double offset = 0;
  std::string section;
  Part* part = nullptr;
  Level* level = nullptr;
  bool drums = false, cymbals = false, first_level = false;
  std::map<uint32_t, std::vector<std::pair<int, uint32_t>>> rows;  // the section's notes
  std::optional<uint32_t> solo;

  const auto finish = [&] {
    if (!level) return;
    if (drums && std::any_of(rows.begin(), rows.end(), [](auto& row) {
          return std::any_of(row.second.begin(), row.second.end(), [](auto& n) { return n.first == 5; });
        })) {
      s.five_lanes = true;
    }
    for (const auto& [tick, row] : rows) {
      const auto has = [&](int kind) {
        return std::any_of(row.begin(), row.end(), [&](auto& n) { return n.first == kind; });
      };
      Gem gem;
      for (const auto& [kind, length] : row) {
        if (drums) {
          if (kind == 32) ++out.double_kicks;
          if (kind > 5) continue;
          AddDrum(gem, kind, kind >= 2 && kind <= 4 && has(64 + kind), s.five_lanes);
        } else {
          if (kind == 7) gem.open = true;
          if (kind <= 4) gem.lanes |= uint8_t(1 << kind);
          if (kind > 4 && kind != 7) continue;
          gem.length = std::max(gem.length, length);
          gem.lengths[kind == 7 ? kOpenLane : size_t(kind)] = length;
        }
      }
      if (gem.lanes == 0 && !gem.open) continue;
      gem.flip = !drums && has(5);
      gem.tap = !drums && has(6);
      (*level)[tick] = gem;
    }
    if (drums) s.pro |= cymbals || s.five_lanes;
    rows.clear();
    level = nullptr;
    part = nullptr;
  };

  EachLine(text, [&](std::string_view line) {
    if (line.starts_with('[') && line.ends_with(']')) {
      finish();
      section = std::string(line.substr(1, line.size() - 2));
      solo.reset();
      for (int l = 0; l < 4; ++l) {
        if (!section.starts_with(kLevels[l])) continue;
        const std::string_view name = std::string_view(section).substr(kLevels[l].size());
        drums = name == "Drums";
        part = name == "Single"         ? &s.guitar
               : name == "DoubleBass"   ? &s.bass
               : name == "DoubleRhythm" ? &s.rhythm
               : name == "Keyboard"     ? &s.keys
               : drums                  ? &s.drums
                                        : nullptr;
        if (!part || !part->levels[l].empty()) {
          part = nullptr;
          break;
        }
        // The phrases are the hardest level's, whatever the order in the file.
        first_level = !part->there || l == kExpert;
        if (first_level) part->power.clear(), part->solos.clear(), part->fills.clear(), part->texts.clear();
        part->there = true;
        level = &part->levels[l];
      }
      return;
    }
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) return;
    const std::string_view name = Trim(line.substr(0, equals)), value = Trim(line.substr(equals + 1));
    if (section == "Song") {
      if (name == "Resolution") s.resolution = uint32_t(std::max(1.0, Real(Unquoted(value)).value_or(192)));
      if (name == "Offset") offset = Real(Unquoted(value)).value_or(0);
      return;
    }
    const auto at = Real(name);
    if (!at || *at < 0 || *at > 1e9) return;
    const uint32_t tick = uint32_t(*at);
    const auto words = Words(value);
    if (words.empty()) return;
    const auto number = [&](size_t i) { return i < words.size() ? Real(words[i]).value_or(0) : 0.0; };
    if (section == "SyncTrack") {
      if (words[0] == "B" && number(1) > 0) s.tempo[tick] = uint32_t(std::lround(6e10 / number(1)));
      if (words[0] == "TS" && number(1) > 0) {
        s.signatures[tick] = {int(number(1)), words.size() > 2 ? int(number(2)) : 2};
      }
    } else if (section == "Events") {
      if (words[0] == "E") s.events.push_back({tick, std::string(Unquoted(value.substr(1)))});
    } else if (level) {
      const uint32_t length = uint32_t(std::max(0.0, number(2)));
      if (words[0] == "N" && words.size() > 2) {
        const int kind = int(number(1));
        rows[tick].push_back({kind, length});
        cymbals |= drums && kind >= 66 && kind <= 68;
      } else if (words[0] == "S" && words.size() > 2 && first_level) {
        const Range range{tick, tick + std::max(1u, length)};
        if (number(1) == 2) part->power.push_back(range);
        if (number(1) == 64) part->fills.push_back(range);
      } else if (words[0] == "E" && first_level) {
        const std::string event = RockBandText(Unquoted(value.substr(1)));
        if (event == "solo") solo = tick;
        if (event == "soloend" && solo) {
          part->solos.push_back({*solo, tick + 1});
          solo.reset();
        }
        if (Known(event, drums)) part->texts.push_back({tick, event});
      }
    }
  });
  finish();
  s.hopo_gap = 65 * s.resolution / 192;
  s.delay_ms = settings.values.contains("delay") && settings.Number("delay", 0) != 0 ? settings.Number("delay", 0) : offset * 1000;
  return true;
}

// --- Time ---

class Clock {
 public:
  explicit Clock(const Source& s) : resolution_(s.resolution), tempo_(s.tempo) {}
  double Ms(double tick) const {
    double ms = 0;
    uint32_t from = 0, beat = tempo_.begin()->second;
    for (const auto& [at, value] : tempo_) {
      if (at >= tick) break;
      ms += double(at - from) * beat / resolution_ / 1000;
      from = at;
      beat = value;
    }
    return ms + (tick - from) * beat / resolution_ / 1000;
  }
  uint32_t Tick(double ms) const {
    double at = 0;
    uint32_t from = 0, beat = tempo_.begin()->second;
    for (const auto& [tick, value] : tempo_) {
      const double length = double(tick - from) * beat / resolution_ / 1000;
      if (at + length > ms) break;
      at += length;
      from = tick;
      beat = value;
    }
    return from + uint32_t(std::max(0.0, (ms - at) * 1000 / beat * resolution_));
  }

 private:
  uint32_t resolution_;
  std::map<uint32_t, uint32_t> tempo_;
};

// Moves every note by `ms`, by the tempo of the song's first beats. False: they are too short for it.
bool MoveNotes(Source& s, double ms) {
  uint32_t until = s.resolution * 4;
  if (const auto next = s.tempo.upper_bound(0); next != s.tempo.end()) until = std::min(until, next->first);
  const uint32_t beat = s.tempo.begin()->second;
  const double beats = double(until) / s.resolution, wanted = beat + ms * 1000 / beats;
  if (wanted < 20000 || wanted > 0xFFFFFF) return false;
  s.tempo.try_emplace(until, beat);
  s.tempo[0] = uint32_t(std::lround(wanted));
  return true;
}

// --- Writing ---

class Writer {
 public:
  Writer(std::string_view name, uint32_t resolution) : resolution_(resolution) { Meta(0, 3, name); }

  uint32_t At(uint32_t tick) const { return uint32_t((uint64_t(tick) * kDivision * 2 + resolution_) / (2 * resolution_)); }
  void Meta(uint32_t at, uint8_t kind, std::string_view text) {
    Bytes b{0xFF, kind};
    Variable(b, uint32_t(text.size()));
    b.insert(b.end(), text.begin(), text.end());
    events_.push_back({at, 1, std::move(b)});
  }
  void Say(uint32_t at, std::string_view text) { Meta(at, 1, text); }
  void Note(uint8_t pitch, uint32_t from, uint32_t length) {
    events_.push_back({from, 2, {0x90, pitch, 100}});
    events_.push_back({from + std::max(1u, length), 0, {0x80, pitch, 0}});
  }
  void Notes(uint8_t pitch, const Range& r) { Note(pitch, At(r.from), At(r.to) - At(r.from)); }
  // Ranges that touch or overlap as one: a second start within a note would be lost.
  void Joined(uint8_t pitch, std::vector<Range> ranges) {
    std::sort(ranges.begin(), ranges.end(), [](auto& a, auto& b) { return a.from < b.from; });
    for (size_t i = 0; i < ranges.size(); ++i) {
      Range r = ranges[i];
      while (i + 1 < ranges.size() && ranges[i + 1].from < r.to) r.to = std::max(r.to, ranges[++i].to);
      Notes(pitch, r);
    }
  }
  void Raw(const Event& e) {
    if (e.status == 0xFF) {
      Meta(At(e.tick), e.data[0], e.Words());
    } else {
      Bytes b{e.status};
      b.insert(b.end(), e.data.begin(), e.data.end());
      events_.push_back({At(e.tick), e.Off() ? 0 : 2, std::move(b)});
    }
  }
  void Append(Bytes& out) {
    std::stable_sort(events_.begin(), events_.end(), [](const Item& a, const Item& b) {
      return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
    });
    Bytes body;
    uint32_t last = 0;
    for (const Item& e : events_) {
      Variable(body, e.tick - last);
      last = e.tick;
      body.insert(body.end(), e.bytes.begin(), e.bytes.end());
    }
    for (const uint8_t b : {0x00, 0xFF, 0x2F, 0x00}) body.push_back(b);
    for (const char c : std::string_view("MTrk")) out.push_back(uint8_t(c));
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(body.size() >> shift));
    out.insert(out.end(), body.begin(), body.end());
  }

 private:
  struct Item {
    uint32_t tick;
    int order;  // at one time: ends, then texts, then starts
    Bytes bytes;
  };
  static void Variable(Bytes& out, uint32_t v) {
    for (int shift = 21; shift > 0; shift -= 7) {
      if (v >> shift) out.push_back(uint8_t(v >> shift & 0x7F) | 0x80);
    }
    out.push_back(uint8_t(v & 0x7F));
  }

  uint32_t resolution_;
  std::vector<Item> events_;
};

// --- The band's movements ---
// Rock Band's charts have notes for the drummer's strokes and the places of the guitarists' hands; Clone Hero's have not.

const Level& Hardest(const Part& part) {
  for (int l = kExpert; l > 0; --l) {
    if (!part.levels[l].empty()) return part.levels[l];
  }
  return part.levels[0];
}

using Moves = std::vector<std::pair<uint8_t, Range>>;

// Each hit of the hardest level by a hand, as Harmonix's own charts mostly have it: the snare by the left, the rest by the
// right, by turns when they come fast, and of two hits the left one by the left.
Moves DrummerMoves(const Source& s) {
  struct Piece {
    uint8_t left, right;
    double alone;  // one hand plays it as often as every so many ms
  };
  constexpr Piece kSnare{26, 27, 160}, kHat{30, 31, 105}, kRide{43, 42, 105}, kCrash{34, 38, 160};
  constexpr Piece kToms[] = {{46, 47, 160}, {48, 49, 160}, {50, 51, 160}};
  const Clock clock(s);
  const Level& level = Hardest(s.drums);
  Moves moves;
  double last[2] = {-1000, -1000};  // when each hand hit
  for (auto at = level.begin(); at != level.end(); ++at) {
    const auto next = std::next(at);
    uint32_t to = at->first + std::max(1u, s.resolution / 8);
    if (next != level.end()) to = std::min(to, next->first);
    const Range range{at->first, to};
    if (at->second.lanes & 1) moves.push_back({24, range});
    std::vector<Piece> hits;
    for (int lane = 1; lane < 5; ++lane) {
      if (!(at->second.lanes & 1 << lane)) continue;
      const bool cymbal = lane > 1 && (!s.pro || at->second.cymbals & 1 << lane);
      hits.push_back(lane == 1 ? kSnare : !cymbal ? kToms[lane - 2] : lane == 2 ? kHat : lane == 3 ? kRide : kCrash);
    }
    if (hits.empty()) continue;
    const double now = clock.Ms(at->first);
    if (hits.size() == 1) {
      const Piece& piece = hits[0];
      int hand = piece.left == kSnare.left ? 0 : 1;
      if (now - last[hand] < piece.alone && last[1 - hand] < last[hand]) hand = 1 - hand;
      moves.push_back({hand ? piece.right : piece.left, range});
      last[hand] = now;
    } else {
      moves.push_back({hits.front().left, range});
      moves.push_back({hits.back().right, range});
      last[0] = last[1] = now;
    }
  }
  return moves;
}

// Where the left hand is on the neck: the lower the lowest fret of a few notes, the closer to the head, about where
// Harmonix's charts have it. In a solo it is further up.
Moves HandMoves(const Source& s, const Part& part, bool bass) {
  constexpr uint8_t kGuitar[] = {43, 45, 48, 50, 52}, kBass[] = {42, 44, 46, 47, 49};
  const Level& level = Hardest(part);
  Moves moves;
  for (auto at = level.begin(); at != level.end();) {
    const uint32_t from = at->first;
    uint32_t to = from + 1;
    uint8_t lanes = 0;
    for (; at != level.end() && at->first < from + 4 * s.resolution && at->first < to + s.resolution; ++at) {
      lanes |= at->second.lanes;
      to = std::max(to, at->first + std::max(at->second.length, s.resolution / 8));
    }
    if (at != level.end()) to = std::min(to, at->first);
    if (lanes == 0) continue;  // open notes only: the hand stays
    int lowest = 0;
    while (!(lanes & 1 << lowest)) ++lowest;
    const int place = (bass ? kBass : kGuitar)[lowest] + (In(part.solos, from) ? 5 : 0);
    moves.push_back({uint8_t(place), {from, std::max(to, from + 1)}});
  }
  return moves;
}

// What the player does over the song, for a chart that does not say: plays, rests in long breaks, shows off in solos.
void SayMoods(const Source& s, const Part& part, Writer& w, bool guitar) {
  const Level& level = Hardest(part);
  const auto play = [&](uint32_t tick) {
    const uint32_t start = w.At(tick);
    w.Say(start > 2 * kDivision ? start - 2 * kDivision : 0, "[play]");
  };
  uint32_t end = 0;
  for (auto at = level.begin(); at != level.end(); ++at) {
    if (at == level.begin()) {
      play(at->first);
    } else if (at->first > end + 16 * s.resolution) {
      w.Say(w.At(end) + kDivision, "[idle]");
      play(at->first);
    }
    end = std::max(end, at->first + at->second.length);
  }
  w.Say(w.At(end) + 2 * kDivision, "[idle]");
  if (!guitar) return;
  for (const Range& solo : part.solos) {
    const auto from = level.lower_bound(solo.from), to = level.lower_bound(solo.to);
    if (from == to) continue;
    w.Say(w.At(from->first), "[play_solo]");
    w.Say(w.At(std::prev(to)->first) + 1, "[play]");
  }
}

void WriteCommon(const Source& s, const Part& part, Writer& w, const Moves& made, bool guitar, bool opens = false) {
  w.Joined(116, part.power);
  w.Joined(103, part.solos);
  for (const auto& [pitch, range] : part.moves.empty() ? made : part.moves) {
    if (!opens || pitch != 59) w.Notes(pitch, range);  // the highest place of the hand is Easy's open note then
  }
  bool moods = false;
  for (const Text& t : part.texts) {
    w.Say(w.At(t.tick), t.text);
    moods |= !t.text.starts_with("[mix") && !t.text.starts_with("[map") && !t.text.starts_with("[ride");
  }
  if (!moods) SayMoods(s, part, w, guitar);
}

std::pair<uint32_t, uint32_t> Reach(const Part& part) {
  uint32_t first = UINT32_MAX, last = 0;
  for (const Level& level : part.levels) {
    if (level.empty()) continue;
    first = std::min(first, level.begin()->first);
    last = std::max(last, level.rbegin()->first + level.rbegin()->second.length);
  }
  return {first, last};
}

void WriteGuitar(const Source& s, const Part& part, std::string_view name, Bytes& mid, PartInfo& info, Notes& out) {
  Writer w(name, s.resolution);
  bool opens = false;
  std::set<uint32_t> taps;
  // Whether notes have lengths of their own, which src/open_notes.cpp gives a chord's. A note held on while others start is
  // written in pieces, one with each of them, and each starts at the tick where the one before ends: that says it is held on
  // and not played again. So any other note ends a tick before the next one at the latest.
  bool own_lengths = false;
  for (int l = 0; l < 4; ++l) {
    const uint8_t base = uint8_t(60 + l * 12);
    const Gem* before = nullptr;
    uint32_t before_at = 0;
    std::array<uint32_t, 5> held{};  // where each lane's sustain ends
    for (auto at = part.levels[l].begin(); at != part.levels[l].end(); ++at) {
      Gem gem = at->second;
      if (gem.open && gem.lanes) {  // Rock Band cannot judge an open note within a chord
        gem.open = false;
        ++out.open_in_chord;
      }
      const bool chord = (gem.lanes & (gem.lanes - 1)) != 0;
      bool hopo = before && !chord && at->first - before_at <= s.hopo_gap;
      if (hopo) {
        const uint8_t was = before->lanes;
        const bool was_open = before->open && !was, was_chord = (was & (was - 1)) != 0;
        if (was == gem.lanes && was_open == gem.open) hopo = false;
        if (s.chord_stops_hopo && was_chord && (was & gem.lanes) != 0) hopo = false;
      }
      if (gem.flip) hopo = !hopo;
      if (gem.force_hopo) hopo = true;
      if (gem.force_strum) hopo = false;
      if (gem.tap) hopo = true;

      const uint32_t start = w.At(at->first);
      const auto next = std::next(at);
      const uint32_t room = next == part.levels[l].end() ? UINT32_MAX : std::max(1u, w.At(next->first) - start);
      if (gem.tap) taps.insert(start);
      const auto sustain = [&](size_t lane) {
        return gem.lengths[lane] > s.sustain_from ? w.At(at->first + gem.lengths[lane]) - start : 0;
      };
      if (gem.open) {
        const uint32_t length = sustain(kOpenLane);
        w.Note(base - 1, start, std::min(std::max(length, kShort), room));
        opens = true;
        for (uint32_t& end : held) {
          if (l == kExpert) out.cut_short += end > start + kShort;
          end = 0;
        }
        if (l == kExpert) out.cut_short += length > room + kShort;
      } else {
        std::array<uint32_t, 5> lengths{};  // of the lanes in the chord, 0: without a sustain
        uint8_t lanes = gem.lanes;
        for (size_t lane = 0; lane < lengths.size(); ++lane) {
          if (gem.lanes & 1 << lane) {
            lengths[lane] = sustain(lane);
          } else if (held[lane] > start + kShort) {
            lengths[lane] = held[lane] - start;
            lanes |= uint8_t(1 << lane);
          }
        }
        const uint32_t longest = *std::max_element(lengths.begin(), lengths.end());
        bool uneven = false;
        for (size_t lane = 0; lane < lengths.size(); ++lane) {
          if (!(lanes & 1 << lane)) continue;
          if (lengths[lane] + kShort >= longest && longest > 0) lengths[lane] = longest;  // hardly different: the same
          held[lane] = start + lengths[lane];
          uneven |= lengths[lane] != longest;
        }
        // A note without a sustain ends before the ones with one.
        const uint32_t shortest = uneven ? std::max(1u, std::min(kShort, std::min(longest, room) / 2)) : std::min(kShort, room);
        for (size_t lane = 0; lane < lengths.size(); ++lane) {
          if (!(lanes & 1 << lane)) continue;
          const bool goes_on = next != part.levels[l].end() && !(next->second.open && !next->second.lanes) &&
                               !(next->second.lanes & 1 << lane) && held[lane] > start + room + kShort;
          w.Note(uint8_t(base + lane), start,
                 goes_on ? room : std::max(1u, std::min(std::max(lengths[lane], shortest), room - 1)));
        }
        own_lengths |= uneven || lanes != gem.lanes;
        if (l == kExpert) {
          out.held_over += lanes != gem.lanes;
          out.uneven_chords += uneven && lanes == gem.lanes;
        }
      }
      if (l == kExpert) out.taps += gem.tap;
      if (l >= 2) w.Note(uint8_t(base + (hopo ? 5 : 6)), start, room > 1 ? std::min(kShort, room - 1) : 1);
      ++info.gems[l];
      before = &at->second;
      before_at = at->first;
    }
  }
  if (opens) w.Say(0, "[ENHANCED_OPENS]");
  if (own_lengths) w.Say(0, "[NOTE_LENGTHS]");
  for (const uint32_t tap : taps) w.Note(kTapNote, tap, 1);
  const bool bass = name == "PART BASS";
  WriteCommon(s, part, w, HandMoves(s, part, bass), !bass, opens);
  w.Append(mid);
}

void WriteDrums(const Source& s, bool apart, Bytes& mid, PartInfo& info) {
  Writer w("PART DRUMS", s.resolution);
  Part drums = s.drums;
  if (apart) {  // the texts say how the channels are divided: 0, one pair for the whole kit
    for (char level = '0'; level < '4'; ++level) {
      bool said = false;
      for (Text& t : drums.texts) {
        if (!t.text.starts_with("[mix ") || t.text[5] != level) continue;
        t.text[12] = '0';
        said = true;
      }
      if (!said) drums.texts.push_back({0, std::string("[mix ") + level + " drums0]"});
    }
  }
  std::map<uint32_t, uint8_t> toms;  // one set of marks for all levels: the hardest's
  for (int l = 0; l < 4; ++l) {
    const Level& level = s.drums.levels[l];
    for (auto at = level.begin(); at != level.end(); ++at) {
      const uint32_t start = w.At(at->first);
      const auto next = std::next(at);
      const uint32_t room = next == level.end() ? kShort : std::max(1u, w.At(next->first) - start);
      uint8_t& marks = toms[start];
      for (int lane = 0; lane < 5; ++lane) {
        if (!(at->second.lanes & 1 << lane)) continue;
        w.Note(uint8_t(60 + l * 12 + lane), start, std::min(kShort, room));
        ++info.gems[l];
        marks = uint8_t((marks & ~(1 << lane)) | (at->second.cymbals & 1 << lane ? 0 : 1 << lane));
      }
    }
  }
  for (auto at = toms.begin(); at != toms.end(); ++at) {
    const auto next = std::next(at);
    const uint32_t room = next == toms.end() ? kShort : std::min(kShort, next->first - at->first);
    for (int lane = 2; lane < 5; ++lane) {
      if (at->second & 1 << lane) w.Note(uint8_t(108 + lane), at->first, room);
    }
  }
  for (uint8_t pitch = 120; pitch < 125; ++pitch) w.Joined(pitch, s.drums.fills);
  WriteCommon(s, drums, w, DrummerMoves(s), false);
  w.Append(mid);
}

// --- The band of a song without some of the parts ---
// Nobody plays them, but their musicians are on stage: they get tracks of their own (MOVES ..., src/band_moves.cpp) that move
// them with what there is.

// A simpler line along another part, one note at a time, that goes on in quarters where that part rests.
Part Along(const Source& s, const Part& other, bool bass) {
  Part part;
  const Clock clock(s);
  Level& level = part.levels[kExpert];
  double last_ms = -1000;
  uint32_t end = 0;
  int lane = 0;
  const auto add = [&](uint32_t tick, uint32_t length) {
    Gem gem;
    gem.lanes = uint8_t(1 << lane);
    gem.length = gem.lengths[size_t(lane)] = length;
    level[tick] = gem;
    last_ms = clock.Ms(tick);
    end = tick + length;
  };
  for (const auto& [tick, gem] : Hardest(other)) {
    while (!level.empty() && tick > end + 4 * s.resolution) add((end / s.resolution + 1) * s.resolution, s.resolution / 4);
    if (clock.Ms(tick) - last_ms < 120) continue;
    if (gem.lanes) {
      lane = 0;
      while (!(gem.lanes & 1 << lane)) ++lane;
      if (bass) lane = std::min(lane, 3);
    }
    add(tick, std::max(gem.length, s.resolution / 8));
  }
  return part;
}

// A plain beat: the kick and the snare by turns, the hi-hat in eighths unless they are too fast, a crash every eight bars.
Part Beat(const Source& s, uint32_t first, uint32_t last) {
  Part part;
  const Clock clock(s);
  Level& level = part.levels[kExpert];
  int bars = 0;
  for (auto at = s.signatures.begin(); at != s.signatures.end() && at->first <= last; ++at) {
    const auto next = std::next(at);
    const uint32_t until = next == s.signatures.end() ? last + 1 : std::min(last + 1, next->first);
    const uint32_t step = std::max(1u, (4 * s.resolution) >> std::clamp(at->second.second, 0, 5));
    const int beats = std::max(1, at->second.first);
    int n = 0;
    for (uint32_t tick = at->first; tick < until; tick += step, ++n) {
      const int beat = n % beats;
      if (beat == 0) ++bars;
      if (tick < first) continue;
      const double ms = clock.Ms(tick + step) - clock.Ms(tick);
      const int half = ms < 270 ? 2 : 1;  // half time when it is fast
      const bool crash = beat == 0 && (bars % 8 == 1 || level.empty());
      Gem gem;
      if (beat % (2 * half) == 0) gem.lanes |= 1;
      if (beat % (2 * half) == half) gem.lanes |= 2;
      if (crash || beat % half == 0) gem.lanes |= crash ? 16 : 4;
      gem.cymbals = gem.lanes & 20;
      if (gem.lanes) level[tick] = gem;
      if (ms < 400 || step < 2) continue;
      Gem hat;
      hat.lanes = hat.cymbals = 4;
      level[tick + step / 2] = hat;
    }
  }
  return part;
}

void WriteStrings(const Source& s, std::string_view name, const Part& part, bool bass, Bytes& mid) {
  Writer w(name, s.resolution);
  const Level& level = Hardest(part);
  for (auto at = level.begin(); at != level.end(); ++at) {
    const auto next = std::next(at);
    uint32_t to = at->first + std::max(1u, at->second.length);
    if (next != level.end()) to = std::min(to, next->first);
    for (int lane = 0; lane < 5; ++lane) {
      if (at->second.lanes & 1 << lane) w.Notes(uint8_t(96 + lane), {at->first, to});
    }
  }
  WriteCommon(s, part, w, HandMoves(s, part, bass), false);
  w.Append(mid);
}

// The lyrics in the song's events, "lyric U-" between "phrase_start" and "phrase_end": words with a time and no pitch.
struct Word {
  Range range;
  std::string text;
};
std::vector<Word> WordsOf(const Source& s) {
  std::vector<Word> words;
  std::vector<Text> events = s.events;
  std::stable_sort(events.begin(), events.end(), [](const Text& a, const Text& b) { return a.tick < b.tick; });
  bool open = false;  // the last word goes on
  for (const Text& e : events) {
    const bool lyric = e.text.starts_with("lyric ");
    if (!lyric && e.text != "phrase_start" && e.text != "phrase_end") continue;
    if (open) words.back().range.to = std::clamp(e.tick, words.back().range.from + 1, words.back().range.from + 8 * s.resolution);
    open = false;
    if (!lyric) continue;
    std::string text = WithoutMarkup(std::string_view(e.text).substr(6));
    if (text.empty()) continue;
    if (text.ends_with('=')) text.back() = '-';
    words.push_back({{e.tick, e.tick + s.resolution}, std::move(text)});
    open = true;
  }
  return words;
}

// The singer of a song that is not to be sung: sings the words there are, with none plays the tambourine and claps.
void WriteSinger(const Source& s, const std::vector<Word>& words, uint32_t first, uint32_t last, Bytes& mid) {
  Writer w("MOVES VOCALS", s.resolution);
  if (words.empty()) {
    w.Say(w.At(first), "[play]");
    const uint32_t bar = 4 * s.resolution;
    std::string_view playing;
    for (uint32_t tick = first, n = 0; tick < last; tick += 8 * bar, ++n) {
      const std::string_view now = n % 3 == 2 ? "clap" : "tambourine";
      if (now == playing) continue;
      if (!playing.empty()) w.Say(w.At(tick), "[" + std::string(playing) + "_end]");
      w.Say(w.At(tick) + 1, "[" + std::string(now) + "_start]");
      playing = now;
    }
    if (!playing.empty()) w.Say(w.At(last) + 2, "[" + std::string(playing) + "_end]");
    w.Say(w.At(last) + kDivision, "[idle]");
  } else {
    uint32_t end = 0;
    for (size_t i = 0; i < words.size(); ++i) {
      const Range& range = words[i].range;
      if (i == 0 || range.from > end + 16 * s.resolution) {
        if (i != 0) w.Say(w.At(end) + kDivision, "[idle]");
        const uint32_t at = w.At(range.from);
        w.Say(at > 2 * kDivision ? at - 2 * kDivision : 0, "[play]");
      }
      w.Notes(60, range);
      end = range.to;
    }
    w.Say(w.At(end) + 2 * kDivision, "[idle]");
  }
  w.Append(mid);
}

// A syllable as the game reads it: its marks for spoken ones (# and ^) come last, after the hyphen, and it knows no tie
// (U+00A7 in Rock Band 3's lyrics) between two words sung as one.
std::string Syllable(std::string_view s) {
  std::string out(Trim(s));
  for (size_t at; (at = out.find("\xC2\xA7")) != std::string::npos;) out.replace(at, 2, " ");
  for (size_t at; (at = out.find("--")) != std::string::npos;) out.erase(at, 1);
  if (out.ends_with("#-") || out.ends_with("^-")) std::swap(out[out.size() - 1], out[out.size() - 2]);
  return out;
}

// The singer's track as it is, without what other games add. False: nothing to sing.
bool WriteVocals(const Source& s, Bytes& mid, PartInfo& info, uint32_t& first, uint32_t& last) {
  int phrases = 0;
  Writer w("PART VOCALS", s.resolution);
  for (const Event& e : s.vocals) {
    if (e.IsText() && !e.Words().starts_with('[')) {
      w.Meta(w.At(e.tick), e.data[0], Syllable(rb3::ToUtf8(e.Words())));
    } else if (e.IsText()) {
      w.Raw(e);
    } else if (e.On() || e.Off()) {
      const uint8_t pitch = e.data[0];
      const bool sung = pitch >= 36 && pitch <= 84;
      if (!sung && pitch != 96 && pitch != 97 && pitch != 105 && pitch != 106 && pitch != 116) continue;
      w.Raw(e);
      if (e.On() && sung) {
        ++info.gems[kExpert];
        first = std::min(first, e.tick);
      }
      if (sung) last = std::max(last, e.tick);
      phrases += e.On() && pitch == 105;
    }
  }
  if (phrases == 0 || info.gems[kExpert] == 0) return false;
  std::fill(std::begin(info.gems), std::end(info.gems), info.gems[kExpert]);
  w.Append(mid);
  return true;
}

// "[Ox_hi 140 hold]": a pose, its weight up to 255, and how it goes on to its next one.
std::vector<FaceKey> FaceKeys(const Source& s, const Clock& clock) {
  std::vector<FaceKey> keys;
  for (const Event& e : s.face) {
    if (!e.IsText()) continue;
    std::string_view words = Trim(e.Words());
    if (!words.starts_with('[') || !words.ends_with(']')) continue;
    words = words.substr(1, words.size() - 2);
    const size_t space = words.find(' ');
    if (space == 0 || space > 40) continue;
    const std::string_view pose = words.substr(0, space), rest = words.substr(space + 1);
    if (pose.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos) continue;
    int weight = 0;
    const auto [end, failed] = std::from_chars(rest.data(), rest.data() + rest.size(), weight);
    if (failed != std::errc() || weight < 0 || weight > 255) continue;
    const std::string_view way = Trim(rest.substr(size_t(end - rest.data())));
    keys.push_back({clock.Ms(e.tick), std::string(pose), uint8_t(weight), way == "hold" ? 'h' : way == "ease" ? 'e' : 'l'});
  }
  return keys;
}

// The lyrics with their notes; a note without a word goes on with the one before.
std::vector<Sung> Syllables(const Source& s, const Clock& clock) {
  std::map<uint32_t, std::string> words;
  for (const Event& e : s.vocals) {
    if (e.IsText() && !e.Words().starts_with('[')) words[e.tick] = std::string(Trim(rb3::ToUtf8(e.Words())));
  }
  std::vector<Sung> sung;
  std::map<uint8_t, uint32_t> on;
  for (const Event& e : s.vocals) {
    if ((!e.On() && !e.Off()) || e.data[0] < 36 || e.data[0] > 84) continue;
    if (e.On()) {
      on[e.data[0]] = e.tick;
    } else if (const auto from = on.find(e.data[0]); from != on.end()) {
      const auto word = words.find(from->second);
      sung.push_back({clock.Ms(from->second), clock.Ms(e.tick), e.data[0], word == words.end() ? "+" : word->second});
      on.erase(from);
    }
  }
  std::stable_sort(sung.begin(), sung.end(), [](const Sung& a, const Sung& b) { return a.from < b.from; });
  return sung;
}

void Put(Bytes& out, uint32_t v, int bytes) {
  for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8) out.push_back(uint8_t(v >> shift));
}
void PutLittle(Bytes& out, uint32_t v) {
  for (int shift = 0; shift < 32; shift += 8) out.push_back(uint8_t(v >> shift));
}

uint32_t Crc(std::span<const uint8_t> d, uint32_t crc = 0) {
  crc = ~crc;
  for (const uint8_t b : d) {
    crc ^= b;
    for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
  }
  return ~crc;
}
std::span<const uint8_t> AsBytes(std::string_view s) { return {reinterpret_cast<const uint8_t*>(s.data()), s.size()}; }

}  // namespace

std::string Settings::Text(const std::string& name) const {
  const auto at = values.find(name);
  return at == values.end() ? std::string() : at->second;
}

int Settings::Number(const std::string& name, int otherwise) const {
  const auto value = Real(Text(name));
  return value && std::abs(*value) < 2e9 ? int(*value) : otherwise;
}

Settings ReadSettings(std::string_view ini) {
  Settings settings;
  const std::string text = rb3::ToUtf8(ini);
  EachLine(text, [&](std::string_view line) {
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos || line.starts_with(';')) return;
    settings.values[Lower(Trim(line.substr(0, equals)))] = WithoutMarkup(line.substr(equals + 1));
  });
  return settings;
}

Notes ReadNotes(std::span<const uint8_t> file, bool chart, const Settings& settings, double audio_ms,
                bool drums_apart, const rb3::TextFor& text) {
  Notes out;
  Source s;
  if (!(chart ? ReadChart(file, settings, s, out) : ReadMid(file, settings, s, out))) return out;
  if (s.tempo.empty() || s.tempo.begin()->first != 0) s.tempo[0] = s.tempo.empty() ? 500000 : s.tempo.begin()->second;
  if (s.signatures.empty() || s.signatures.begin()->first != 0) s.signatures[0] = {4, 2};
  if (s.delay_ms != 0) {
    if (MoveNotes(s, s.delay_ms)) {
      out.remarks.push_back("notes moved by " + std::to_string(int(s.delay_ms)) + " ms (delay)");
    } else {
      out.remarks.push_back("delay of " + std::to_string(int(s.delay_ms)) + " ms not applied");
    }
  }
  if (s.guitar.Empty() && !s.keys.Empty()) {
    s.guitar = std::move(s.keys);
    out.guitar_is_keys = true;
    out.remarks.push_back("keys on guitar");
  }
  if (s.bass.Empty() && !s.rhythm.Empty()) {
    s.bass = std::move(s.rhythm);
    out.remarks.push_back("rhythm guitar on bass");
  }

  // The game pairs the tracks with the entry's list of instruments by their order: drum, bass, guitar, vocals.
  Bytes tracks;
  uint16_t count = 1;
  uint32_t first = UINT32_MAX, last = 0;
  const auto reach = [&](const Part& part) {
    const auto [a, b] = Reach(part);
    first = std::min(first, a);
    last = std::max(last, b);
    ++count;
  };
  if (!s.drums.Empty()) {
    WriteDrums(s, drums_apart, tracks, out.parts["drum"]);
    reach(s.drums);
    out.pro_drums = s.pro;
  }
  if (!s.bass.Empty()) {
    WriteGuitar(s, s.bass, "PART BASS", tracks, out.parts["bass"], out);
    reach(s.bass);
  }
  if (!s.guitar.Empty()) {
    WriteGuitar(s, s.guitar, "PART GUITAR", tracks, out.parts["guitar"], out);
    reach(s.guitar);
  }
  if (PartInfo sung; !s.vocals.empty()) {
    if (WriteVocals(s, tracks, sung, first, last)) {
      out.parts["vocals"] = sung;
      ++count;
    }
  }
  if (out.parts.empty()) {
    out.error = "no notes for guitar, bass, drums or a singer";
    return out;
  }

  const Clock clock(s);
  if (!out.parts.contains("drum")) {
    Source made = s;
    made.drums = Beat(s, first, last);
    made.pro = true;
    Writer w("MOVES DRUMS", s.resolution);
    WriteCommon(made, made.drums, w, DrummerMoves(made), false);
    w.Append(tracks);
    ++count;
  }
  const bool guitar = out.parts.contains("guitar"), bass = out.parts.contains("bass");
  if (!guitar || !bass) {
    const Part& leads = guitar ? s.guitar : bass ? s.bass : s.drums;
    const Part along = Along(s, leads.Empty() ? Beat(s, first, last) : leads, !bass);
    if (!bass) WriteStrings(s, "MOVES BASS", along, true, tracks), ++count;
    if (!guitar) WriteStrings(s, "MOVES GUITAR", along, false, tracks), ++count;
  }
  if (out.parts.contains("vocals")) {
    out.sung = Syllables(s, clock);
  } else {
    const std::vector<Word> words = WordsOf(s);
    for (const Word& word : words) out.sung.push_back({clock.Ms(word.range.from), clock.Ms(word.range.to), 60, word.text});
    if (!words.empty()) out.remarks.push_back("lip sync from " + std::to_string(words.size()) + " lyrics without notes");
    WriteSinger(s, words, first, last, tracks);
    ++count;
  }
  out.face = FaceKeys(s, clock);
  Writer events("EVENTS", s.resolution), beat("BEAT", s.resolution);
  // The end: the chart's own, else the audio's, but after the last note.
  uint32_t end = 0, music_start = UINT32_MAX, music_end = 0;
  for (const Text& e : s.events) {
    if (e.text == "[end]") end = events.At(e.tick);
    if (e.text == "[music_start]") music_start = events.At(e.tick);
    if (e.text == "[music_end]") music_end = events.At(e.tick);
  }
  const uint32_t least = events.At(last) + 2 * kDivision;
  if (end < least) {
    end = audio_ms > 200 ? events.At(clock.Tick(audio_ms - 200)) : 0;
    if (end < least) end = least;
    music_end = 0;
  }
  if (music_end == 0 || music_end >= end) music_end = end - kDivision;
  if (music_start >= music_end) music_start = std::min(events.At(clock.Tick(100)), music_end - 1);
  for (const Text& e : s.events) {
    std::string_view event = e.text;
    if (event.starts_with('[') && event.ends_with(']')) event = event.substr(1, event.size() - 2);
    std::string said;
    if (event.starts_with("section ") || event.starts_with("section_")) {
      said = "[section " + text(WithoutMarkup(event.substr(8))) + "]";
    } else if (event.starts_with("prc_") || event == "coda" || event.starts_with("crowd_")) {
      said = "[" + std::string(event) + "]";
    }
    if (!said.empty() && events.At(e.tick) < end) events.Say(events.At(e.tick), said);
  }
  events.Say(music_start, "[music_start]");
  events.Say(music_end, "[music_end]");
  events.Say(end, "[end]");
  events.Append(tracks);
  ++count;

  // The beats: the chart's own if they go through to the end without a hole.
  uint32_t last_beat = 0;
  bool whole = true;
  for (const Event& e : s.beat) {
    if (!e.On()) continue;
    whole &= beat.At(e.tick) - last_beat <= 8 * kDivision;
    last_beat = beat.At(e.tick);
  }
  if (whole && last_beat + 8 * kDivision >= end) {
    for (const Event& e : s.beat) {
      if (e.On() || e.Off()) beat.Raw(e);
    }
  } else {
    for (auto at = s.signatures.begin(); at != s.signatures.end(); ++at) {
      const auto next = std::next(at);
      const uint32_t until = next == s.signatures.end() ? end : std::min(end, beat.At(next->first));
      const uint32_t step = std::max(1u, (4 * kDivision) >> std::clamp(at->second.second, 0, 5));
      int n = 0;
      for (uint32_t t = beat.At(at->first); t < until; t += step, ++n) {
        beat.Note(n % std::max(1, at->second.first) == 0 ? 12 : 13, t, std::min(kShort, step - 1));
      }
    }
  }
  beat.Append(tracks);
  ++count;
  if (!s.venue.empty()) {
    Writer venue("VENUE", s.resolution);
    for (const Event& e : s.venue) {
      if (e.IsText() || e.On() || e.Off()) venue.Raw(e);
    }
    venue.Append(tracks);
    ++count;
  }

  Writer time("song", s.resolution);
  for (const auto& [tick, value] : s.tempo) {
    const char b[] = {char(value >> 16), char(value >> 8), char(value)};
    time.Meta(time.At(tick), 0x51, {b, 3});
  }
  for (const auto& [tick, value] : s.signatures) {
    const char b[] = {char(value.first), char(value.second), 24, 8};
    time.Meta(time.At(tick), 0x58, {b, 4});
  }
  for (const char c : std::string_view("MThd")) out.mid.push_back(uint8_t(c));
  Put(out.mid, 6, 4);
  Put(out.mid, 1, 2);
  Put(out.mid, count, 2);
  Put(out.mid, kDivision, 2);
  time.Append(out.mid);
  out.mid.insert(out.mid.end(), tracks.begin(), tracks.end());

  out.first_ms = clock.Ms(first);
  out.last_ms = clock.Ms(last);
  if (out.last_ms > out.first_ms) out.tempo = double(last - first) / s.resolution * 60000 / (out.last_ms - out.first_ms);
  out.end_ms = clock.Ms(double(end) * s.resolution / kDivision);
  if (audio_ms > 0 && out.last_ms > audio_ms + 1000) out.remarks.push_back("notes after the audio's end");
  return out;
}

Audio WrapVorbis(std::span<const uint8_t> ogg) {
  constexpr size_t kBlock = 0x8000;
  constexpr uint32_t kStep = 20000;  // samples between the table's entries
  struct Page {
    size_t at;
    uint64_t start;
  };
  Audio audio;
  std::vector<Page> pages;
  uint64_t samples = 0;
  uint32_t serial = 0, half = 0;
  const auto little = [&](size_t at, int bytes) {
    uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i) v = v << 8 | ogg[at + size_t(i)];
    return v;
  };
  for (size_t at = 0; at + 27 <= ogg.size();) {
    if (std::memcmp(ogg.data() + at, "OggS", 4) != 0) {
      if (pages.empty()) return {};
      break;  // something after the audio
    }
    const size_t segments = ogg[at + 26];
    if (at + 27 + segments > ogg.size()) break;
    size_t body = 0;
    for (size_t i = 0; i < segments; ++i) body += ogg[at + 27 + i];
    if (pages.empty()) {
      const size_t head = at + 27 + segments;
      if (head + 30 > ogg.size() || std::memcmp(ogg.data() + head, "\x01vorbis", 7) != 0) return {};
      serial = uint32_t(little(at + 14, 4));
      audio.channels = ogg[head + 11];
      audio.rate = int(little(head + 12, 4));
      half = (1u << (ogg[head + 28] >> 4)) / 2;  // after a jump the first packet gives no samples
    } else if (little(at + 14, 4) != serial) {
      return {};
    }
    pages.push_back({at, samples});
    if (const uint64_t end = little(at + 6, 8); end != UINT64_MAX && end < 1ull << 40) samples = std::max(samples, end);
    at += 27 + segments + body;
  }
  if (pages.empty() || audio.rate <= 0 || audio.channels <= 0 || samples == 0) return {};
  audio.ms = double(samples) * 1000 / audio.rate;

  // For every kStep samples the last block whose first page starts no later.
  std::vector<std::pair<uint32_t, uint32_t>> blocks;
  size_t page = 0;
  for (size_t at = 0; at < ogg.size(); at += kBlock) {
    while (page < pages.size() && pages[page].at < at) ++page;
    if (page == pages.size()) break;
    blocks.push_back({uint32_t(at), uint32_t(pages[page].start + (at ? half : 0))});
  }
  const uint32_t entries = uint32_t((samples + kStep - 1) / kStep);
  PutLittle(audio.header, 10);
  PutLittle(audio.header, 20 + entries * 8);
  PutLittle(audio.header, 16);
  PutLittle(audio.header, kStep);
  PutLittle(audio.header, entries);
  size_t block = 0;
  for (uint32_t i = 0; i < entries; ++i) {
    while (block + 1 < blocks.size() && blocks[block + 1].second <= uint64_t(i) * kStep) ++block;
    PutLittle(audio.header, blocks[block].first);
    PutLittle(audio.header, blocks[block].second);
  }
  return audio;
}

namespace {

// A block's transparency as DXT5 has it: two ends and 3 bits a pixel, in the console's order of bytes.
template <typename Color>
void PutAlpha(Bytes& out, const Color (&block)[16]) {
  int low = 255, high = 0;
  for (const Color& p : block) low = std::min(low, p[3]), high = std::max(high, p[3]);
  uint64_t bits = 0;
  if (high > low) {
    for (size_t i = 0; i < 16; ++i) {
      const int step = ((high - block[i][3]) * 7 + (high - low) / 2) / (high - low);  // 0: the high end, 7: the low one
      bits |= uint64_t(step == 0 ? 0 : step == 7 ? 1 : step + 1) << (3 * i);
    }
  }
  const uint8_t bytes[8] = {uint8_t(high),       uint8_t(low),        uint8_t(bits),       uint8_t(bits >> 8),
                            uint8_t(bits >> 16), uint8_t(bits >> 24), uint8_t(bits >> 32), uint8_t(bits >> 40)};
  for (size_t i = 0; i < 8; ++i) out.push_back(bytes[i ^ 1]);
}

// `size` x `size` RGBA with its smaller copies: DXT1, or DXT5 with the transparency.
Bytes TextureFile(std::span<const uint8_t> rgba, size_t size, bool transparent) {
  if (rgba.size() != size * size * 4) return {};
  using Color = std::array<int, 4>;
  std::vector<Color> image(size * size);
  for (size_t i = 0; i < image.size(); ++i) image[i] = {rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]};
  uint8_t copies = 0;
  for (size_t s = size; s > 4; s /= 2) ++copies;
  const uint8_t high_byte = uint8_t(size >> 8), low_byte = uint8_t(size);
  const size_t row = transparent ? size : size / 2;
  Bytes out{1, uint8_t(transparent ? 8 : 4), uint8_t(transparent ? 24 : 8), 0, 0, 0, transparent ? copies : uint8_t(4),
            low_byte, high_byte, low_byte, high_byte, uint8_t(row), uint8_t(row >> 8)};
  out.resize(32);
  const auto packed = [](const Color& c) {
    return uint32_t((c[0] * 31 + 127) / 255) << 11 | uint32_t((c[1] * 63 + 127) / 255) << 5 | uint32_t((c[2] * 31 + 127) / 255);
  };
  const auto unpacked = [](uint32_t v) {
    return Color{int(v >> 11) * 255 / 31, int(v >> 5 & 63) * 255 / 63, int(v & 31) * 255 / 31};
  };
  for (; size >= 4; size /= 2) {
    for (size_t y = 0; y < size; y += 4) {
      for (size_t x = 0; x < size; x += 4) {
        Color block[16], low{255, 255, 255, 0}, high{};
        for (size_t i = 0; i < 16; ++i) {
          block[i] = image[(y + i / 4) * size + x + i % 4];
          for (size_t c = 0; c < 3; ++c) low[c] = std::min(low[c], block[i][c]), high[c] = std::max(high[c], block[i][c]);
        }
        if (transparent) PutAlpha(out, block);
        // The two ends: the diagonal of the colors' box along which they lie.
        size_t widest = 0;
        for (size_t c = 1; c < 3; ++c) {
          if (high[c] - low[c] > high[widest] - low[widest]) widest = c;
        }
        for (size_t c = 0; c < 3; ++c) {
          int together = 0;
          for (const Color& p : block) {
            together += (2 * p[c] - low[c] - high[c]) * (2 * p[widest] - low[widest] - high[widest]) / 4;
          }
          if (c != widest && together < 0) std::swap(low[c], high[c]);
        }
        uint32_t a = packed(high), b = packed(low), indices = 0;
        if (a < b) std::swap(a, b);
        if (a > b) {
          Color palette[4] = {unpacked(a), unpacked(b), {}, {}};
          for (size_t c = 0; c < 3; ++c) {
            palette[2][c] = (2 * palette[0][c] + palette[1][c]) / 3;
            palette[3][c] = (palette[0][c] + 2 * palette[1][c]) / 3;
          }
          for (uint32_t i = 0; i < 16; ++i) {
            uint32_t best = 0;
            int least = INT32_MAX;
            for (uint32_t k = 0; k < 4; ++k) {
              int far = 0;
              for (size_t c = 0; c < 3; ++c) far += (block[i][c] - palette[k][c]) * (block[i][c] - palette[k][c]);
              if (far < least) least = far, best = k;
            }
            indices |= best << (2 * i);
          }
        }
        for (const uint32_t word : {a, b, indices & 0xFFFF, indices >> 16}) Put(out, word, 2);
      }
    }
    const size_t half = size / 2;
    std::vector<Color> smaller(half * half);
    for (size_t y = 0; y < half; ++y) {
      for (size_t x = 0; x < half; ++x) {
        for (size_t c = 0; c < 4; ++c) {
          smaller[y * half + x][c] = (image[2 * y * size + 2 * x][c] + image[2 * y * size + 2 * x + 1][c] +
                                      image[(2 * y + 1) * size + 2 * x][c] + image[(2 * y + 1) * size + 2 * x + 1][c]) / 4;
        }
      }
    }
    image = std::move(smaller);
  }
  return out;
}

}  // namespace

Bytes PictureFile(std::span<const uint8_t> rgba) { return TextureFile(rgba, 256, false); }
Bytes IconFile(std::span<const uint8_t> rgba) { return TextureFile(rgba, 128, true); }

std::string KeyFor(const Settings& settings, std::span<const uint8_t> notes) {
  std::string name;
  for (const char c : Lower(settings.Text("name"))) {
    if (name.size() < 18 && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) name += c;
  }
  uint32_t crc = Crc(notes);
  for (const char* part : {"artist", "name", "charter"}) crc = Crc(AsBytes(settings.Text(part)), crc);
  char number[12];
  std::snprintf(number, sizeof(number), "_%08x", crc);
  return "ch_" + name + number;
}

namespace {

// Rock Band 2's genres by the words of Clone Hero's; the first that fits.
std::string_view GenreFor(const std::string& genre) {
  static constexpr std::pair<std::string_view, std::string_view> kGenres[] = {
      {"southern rock", "southernrock"}, {"classic rock", "classicrock"}, {"indie", "indierock"}, {"nu metal", "numetal"},
      {"nu-metal", "numetal"}, {"numetal", "numetal"}, {"grunge", "grunge"}, {"glam", "glam"}, {"emo", "emo"},
      {"prog", "prog"}, {"metal", "metal"}, {"core", "metal"}, {"djent", "metal"}, {"punk", "punk"}, {"new wave", "new_wave"},
      {"pop rock", "poprock"}, {"pop/rock", "poprock"}, {"pop-rock", "poprock"}, {"electro", "popdanceelectronic"},
      {"dance", "popdanceelectronic"}, {"techno", "popdanceelectronic"}, {"house", "popdanceelectronic"},
      {"trance", "popdanceelectronic"}, {"dubstep", "popdanceelectronic"}, {"synth", "popdanceelectronic"},
      {"pop", "popdanceelectronic"}, {"hip hop", "hiphoprap"}, {"hip-hop", "hiphoprap"}, {"rap", "hiphoprap"},
      {"reggae", "reggaeska"}, {"ska", "reggaeska"}, {"r&b", "rbsoulfunk"}, {"soul", "rbsoulfunk"}, {"funk", "rbsoulfunk"},
      {"country", "country"}, {"jazz", "jazz"}, {"blues", "blues"}, {"novelty", "novelty"}, {"comedy", "novelty"},
      {"meme", "novelty"}, {"alternative", "alternative"}, {"rock", "rock"}};
  for (const auto& [words, name] : kGenres) {
    if (genre.find(words) != std::string::npos) return name;
  }
  return "other";
}

std::string Quoted(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') {
      out += "\\q";
    } else {
      out += c == '\\' ? '/' : uint8_t(c) < ' ' ? ' ' : c;
    }
  }
  return out + '"';
}

}  // namespace

std::string Entry(const std::string& key, const Settings& settings, const Notes& notes, const Audio& audio, bool picture) {
  struct Instrument {
    const char* name;
    const char* setting;
    std::array<int, 7> ranks;  // the middle of each of the game's difficulties, no dot to devils
  };
  static constexpr Instrument kInstruments[] = {{"drum", "diff_drums", {116, 151, 189, 253, 324, 376, 482}},
                                                {"bass", "diff_bass", {132, 195, 240, 279, 324, 376, 506}},
                                                {"guitar", "diff_guitar", {122, 170, 221, 275, 329, 381, 459}},
                                                {"vocals", "diff_vocals", {119, 160, 201, 240, 279, 336, 414}}};
  static constexpr std::array<int, 7> kBand = {129, 190, 248, 302, 357, 419, 505};
  // Old song.ini files, Guitar Hero's songs for example, have only the song's difficulty: it is that of the instruments
  // that say nothing about theirs.
  const int band = settings.Number("diff_band", -1);
  std::string tracks, ranks;
  int hardest = 0;
  for (const Instrument& i : kInstruments) {
    const bool there = notes.parts.contains(i.name);
    int level = settings.Number(i.setting, -1);
    if (level < 0) level = band;
    level = std::clamp(level, 0, 6);
    if (there) {
      tracks += std::string("(") + i.name + " (";
      if (const auto own = audio.parts.find(i.name); own != audio.parts.end()) {
        for (const int c : own->second) tracks += std::to_string(c) + " ";
      }
      tracks += "))";
      hardest = std::max(hardest, level);
    }
    ranks += std::string("(") + i.name + " " + std::to_string(there ? i.ranks[size_t(level)] : 0) + ")";
  }
  ranks += "(band " + std::to_string(kBand[size_t(std::clamp(band > 0 ? band : hardest, 0, 6))]) + ")";

  std::string pans, vols, cores;
  char volume[16];
  std::snprintf(volume, sizeof(volume), "%.1f ", audio.volume);
  const auto guitar = audio.parts.find("guitar");
  for (int c = 0; c < audio.channels; ++c) {
    pans += audio.channels % 2 == 0 ? c % 2 == 0 ? "-1.0 " : "1.0 " : "0.0 ";
    vols += volume;
    const bool effects = guitar != audio.parts.end() && std::ranges::contains(guitar->second, c);
    cores += effects ? "1 " : "-1 ";  // the guitar's effects switch works on its own channels only
  }
  const int ms = int(audio.ms > 0 ? audio.ms : notes.end_ms);
  int preview = settings.Number("preview_start_time", -1);
  if (preview <= 0 || preview > ms - 5000) preview = ms / 3;
  int year = 0;
  const std::string written = settings.Text("year");
  for (size_t i = 0; i + 4 <= written.size() && year == 0; ++i) {
    if (std::all_of(written.begin() + ptrdiff_t(i), written.begin() + ptrdiff_t(i + 4), [](char c) { return c >= '0' && c <= '9'; })) {
      year = int(Real(std::string_view(written).substr(i, 4)).value_or(0));
    }
  }
  if (year < 1900 || year > 2099) year = 2010;
  const std::string artist = settings.Text("artist"), name = settings.Text("name"), album = settings.Text("album");
  std::string out = "(" + key + " (name " + Quoted(name.empty() ? "Unknown song" : name) + ") (artist " +
                    Quoted(artist.empty() ? "Unknown artist" : artist) + ") (master TRUE) (song_id " +
                    std::to_string(1000000000u + Crc(AsBytes(key)) % 900000000u) + ") (song (name \"songs/" + key + "/" + key +
                    "\") (tracks (" + tracks + ")) (pans (" + pans + ")) (vols (" + vols + ")) (cores (" + cores +
                    ")) (drum_solo (seqs (kick.cue snare.cue tom1.cue tom2.cue crash.cue)))"
                    " (drum_freestyle (seqs (kick.cue snare.cue hat.cue ride.cue crash.cue))))"
                    " (bank \"sfx/tambourine_bank.milo\") (anim_tempo " +
                    std::string(notes.tempo < 100 ? "kTempoSlow" : notes.tempo > 160 ? "kTempoFast" : "kTempoMedium") + ") (song_length " +
                    std::to_string(ms) + ") (preview " + std::to_string(preview) + " " + std::to_string(std::min(ms, preview + 30000)) +
                    ") (rank " + ranks + ") (genre " + std::string(GenreFor(Lower(settings.Text("genre")))) +
                    ") (vocal_gender male) (year_released " + std::to_string(year) + ") (rating 4) (game_origin ugc_plus)";
  if (picture) out += " (album_art TRUE)";
  if (!album.empty()) {
    out += " (album_name " + Quoted(album) + ") (album_track_number " +
           std::to_string(std::max(1, settings.Number("album_track", settings.Number("track", 1)))) + ")";
  }
  return out + ")\n";
}

}  // namespace rb2::import
