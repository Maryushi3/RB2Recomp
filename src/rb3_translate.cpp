// rb2 - Rock Band 3's songs as Rock Band 2's (docs/rb3-packages.md).
//
// - songs.dta: the fields Rock Band 2 does not know are left out, its own are added (midi_file, format, decade...).
// - the notes (.mid): the tracks Rock Band 2 plays, as they are, tom markers included (pro drums).
// - cameras, lights and screen effects: Rock Band 3 names them in texts, in the .mid's VENUE track (the community's
//   songs) or in the .milo's song.anim (Harmonix's); Rock Band 2's VENUE has notes and other texts.
// - the lip sync (.milo): the same data in Rock Band 2's container, an empty directory with one object.

#include "rb3_translate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <utility>

namespace rb2::rb3 {
namespace {

// --- Texts ---

bool IsUtf8(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    const uint8_t lead = uint8_t(s[i]);
    const size_t length = lead < 0x80 ? 1 : lead >= 0xC2 && lead < 0xE0 ? 2 : lead >= 0xE0 && lead < 0xF0 ? 3
                          : lead >= 0xF0 && lead < 0xF5 ? 4 : 0;
    if (length == 0 || i + length > s.size()) return false;
    for (size_t k = 1; k < length; ++k) {
      if ((uint8_t(s[i + k]) & 0xC0) != 0x80) return false;
    }
    i += length;
  }
  return true;
}

void AppendUtf8(std::string& out, uint32_t c) {
  if (c < 0x80) {
    out += char(c);
  } else if (c < 0x800) {
    out += char(0xC0 | c >> 6);
    out += char(0x80 | (c & 0x3F));
  } else {
    out += char(0xE0 | c >> 12);
    out += char(0x80 | (c >> 6 & 0x3F));
    out += char(0x80 | (c & 0x3F));
  }
}

// Windows-1252's 0x80 to 0x9F.
constexpr uint16_t kWindows[32] = {0x20AC, '?', 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                   0x2039, 0x0152, '?', 0x017D, '?', '?', 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                   0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, '?', 0x017E, 0x0178};

bool Plain(std::string_view s) {
  return std::none_of(s.begin(), s.end(), [](char c) { return uint8_t(c) >= 0x80; });
}

std::string Lower(std::string_view s) {
  std::string lower(s);
  for (char& c : lower) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
  return lower;
}

// --- songs.dta ---

struct Node {
  char open = 0;             // '(', '{' or '[': a list; 0: a word, as written
  std::string text;
  std::vector<Node> items;
  bool Is(std::string_view name) const {  // a list that starts with this word
    if (open != '(' || items.empty() || items[0].open) return false;
    std::string_view t = items[0].text;
    if (t.size() >= 2 && t.front() == '\'' && t.back() == '\'') t = t.substr(1, t.size() - 2);
    return t == name;
  }
};

std::string_view Bare(std::string_view t) {
  if (t.size() >= 2 && (t.front() == '\'' || t.front() == '"') && t.back() == t.front()) return t.substr(1, t.size() - 2);
  return t;
}

// The items up to the closing bracket or the end. Deeper than any song's: false.
bool Parse(std::string_view s, size_t& at, char close, int depth, std::vector<Node>& out) {
  if (depth > 40) return false;
  while (at < s.size()) {
    const char c = s[at];
    if (uint8_t(c) <= ' ') {
      ++at;
    } else if (c == ';') {
      while (at < s.size() && s[at] != '\n') ++at;
    } else if (c == '(' || c == '{' || c == '[') {
      ++at;
      Node list;
      list.open = c;
      if (!Parse(s, at, c == '(' ? ')' : c == '{' ? '}' : ']', depth + 1, list.items)) return false;
      out.push_back(std::move(list));
    } else if (c == ')' || c == '}' || c == ']') {
      ++at;
      if (c == close) return true;
      return false;
    } else {
      const size_t from = at;
      if (c == '"' || c == '\'') {
        // Some converters write \' or \" for a quote in it: that is not its end if the line has another.
        size_t end = s.find(c, at + 1);
        while (end != std::string_view::npos && s[end - 1] == '\\') {
          const size_t next = s.find_first_of(c == '"' ? "\"\n" : "'\n", end + 1);
          if (next == std::string_view::npos || s[next] == '\n') break;
          end = next;
        }
        if (end == std::string_view::npos) return false;
        at = end + 1;
      } else {
        while (at < s.size() && uint8_t(s[at]) > ' ' && !std::strchr("(){}[]\"';", s[at])) ++at;
      }
      Node word;
      word.text = s.substr(from, at - from);
      for (size_t i = 1; (c == '"' || c == '\'') && i + 2 < word.text.size(); ++i) {
        if (word.text[i] == '\\' && word.text[i + 1] == c) word.text.replace(i, 2, c == '"' ? "\\q" : "");
      }
      out.push_back(std::move(word));
    }
  }
  return close == 0;
}

void Write(const Node& node, const TextFor& text, std::string& out) {
  if (!node.open) {
    out += Plain(node.text) || node.text[0] != '"' ? node.text : text(node.text);
    return;
  }
  out += node.open;
  for (size_t i = 0; i < node.items.size(); ++i) {
    if (i) out += ' ';
    Write(node.items[i], text, out);
  }
  out += node.open == '(' ? ')' : node.open == '{' ? '}' : ']';
}

Node* Find(Node& list, std::string_view name) {
  for (Node& item : list.items) {
    if (item.Is(name)) return &item;
  }
  return nullptr;
}

void Remove(Node& list, const std::function<bool(const Node&)>& which) { std::erase_if(list.items, which); }

int Number(Node* list) {
  return list && list->items.size() > 1 && !list->items[1].open ? std::atoi(std::string(Bare(list->items[1].text)).c_str())
                                                                : 0;
}

// Not known by Rock Band 2, or given again below.
constexpr std::string_view kDropped[] = {
    "drum_bank", "version", "format", "short_version", "vocal_tonic_note", "song_tonality", "song_key",
    "real_guitar_tuning", "real_bass_tuning", "solo", "extra_authoring", "band_fail_cue", "vocal_parts",
    "tuning_offset_cents", "guide_pitch_volume", "encoding", "song_scroll_speed", "context", "decade", "downloaded",
    "base_points", "fake", "ugc", "alternate_path", "has_discs", "extra_authoring_flags"};

Node Made(std::string_view text) {
  size_t at = 0;
  std::vector<Node> items;
  Parse(text, at, 0, 0, items);
  return items.empty() ? Node{} : std::move(items[0]);
}

bool IsKeys(const Node& n) {
  return n.Is("keys") || n.Is("real_keys") || n.Is("real_guitar") || n.Is("real_bass") || n.Is("real_drum");
}

}  // namespace

std::string ToUtf8(std::string_view s) {
  if (IsUtf8(s)) return std::string(s);
  std::string out;
  for (const char c : s) {
    const uint8_t b = uint8_t(c);
    AppendUtf8(out, b >= 0x80 && b < 0xA0 ? kWindows[b - 0x80] : b);
  }
  return out;
}

std::string TranslateSongs(std::string_view dta, const TextFor& text, const std::function<bool(const Song&)>& keep,
                           std::vector<Song>& songs, std::string_view origin) {
  std::vector<Node> entries;
  size_t at = dta.starts_with("\xEF\xBB\xBF") ? 3 : 0;
  while (at < dta.size()) {
    if (dta[at] == ';') {
      at = std::min(dta.find('\n', at), dta.size());
    } else if (dta[at] != '(') {
      ++at;
    } else {
      Node entry;
      entry.open = '(';
      size_t end = at + 1;
      if (Parse(dta, end, ')', 1, entry.items)) {
        entries.push_back(std::move(entry));
        at = end;
      } else {  // a damaged song: on with the next that starts a line
        const size_t next = dta.find("\n(", at);
        at = next == std::string_view::npos ? dta.size() : next + 1;
      }
    }
  }
  std::string out;
  for (Node& entry : entries) {
    if (entry.open != '(' || entry.items.empty() || entry.items[0].open) continue;
    Node* info = Find(entry, "song");
    Node* name = info ? Find(*info, "name") : nullptr;
    if (!name || name->items.size() < 2 || name->items[1].open) continue;
    Song song;
    song.key = Bare(entry.items[0].text);
    song.path = Bare(name->items[1].text);
    song.own = Find(*info, "midi_file") != nullptr;
    Node* tracks = Find(*info, "tracks");
    Node* ranks = Find(entry, "rank");
    Node* lists = tracks && tracks->items.size() > 1 && tracks->items[1].open ? &tracks->items[1] : tracks;
    if (!song.own) {
      const int guitar = Number(ranks ? Find(*ranks, "guitar") : nullptr);
      const int keys = Number(ranks ? Find(*ranks, "keys") : nullptr);
      song.keys = keys > 0 && (guitar <= 0 || !lists || !Find(*lists, "guitar"));
    }
    if (!keep(song)) continue;
    if (!song.own) {
      if (song.keys) {
        const auto is_guitar = [](const Node& n) { return n.Is("guitar"); };
        for (Node* list : {lists, ranks}) {
          if (!list) continue;
          if (Node* played = Find(*list, "keys")) {
            Node as_guitar = *played;
            as_guitar.items[0].text = "guitar";
            Remove(*list, is_guitar);
            list->items.push_back(std::move(as_guitar));
          }
        }
      }
      if (lists) Remove(*lists, IsKeys);
      if (ranks) Remove(*ranks, IsKeys);
      const int year = Number(Find(entry, "year_released"));
      Remove(entry, [](const Node& n) {
        return std::any_of(std::begin(kDropped), std::end(kDropped), [&](std::string_view d) { return n.Is(d); });
      });
      Remove(*Find(entry, "song"), [](const Node& n) { return n.Is("vocal_parts") || n.Is("hopo_threshold_keys"); });
      Find(entry, "song")->items.push_back(Made("(midi_file \"" + song.path + ".mid\")"));
      const int decade = year > 1900 && year < 2100 ? year / 10 * 10 : 2010;
      const std::string named = decade < 2000 ? std::to_string(decade % 100) : std::to_string(decade);
      for (const std::string& field :
           {std::string("(song_scroll_speed 2300)"), std::string("(format 4)"), std::string("(version 0)"),
            std::string("(context 2000)"), "(decade the" + named + "s)", std::string("(downloaded TRUE)"),
            std::string("(base_points 0)")}) {
        entry.items.push_back(Made(field));
      }
    }
    // Deluxe sorts and names the songs by their source; the songs it knows itself have its spelling.
    if (Node* source = Find(entry, "game_origin")) {
      for (Node& item : source->items) {
        if (!item.open && Bare(item.text) == "rb3_dlc") item.text = "rb3dlc";
        if (!item.open && Bare(item.text) == "lanebreakersdlc") item.text = "lanebreakers";
      }
    } else if (!origin.empty()) {
      entry.items.push_back(Made("(game_origin " + std::string(origin) + ")"));
    }
    Write(entry, text, out);
    out += '\n';
    songs.push_back(std::move(song));
  }
  return out;
}

namespace {

// --- Inflate (RFC 1951), for the .milo's blocks ---

class Inflate {
 public:
  Inflate(std::span<const uint8_t> in, Bytes& out, size_t limit) : in_(in), out_(out), limit_(out.size() + limit) {}
  bool Run() {
    for (bool last = false; !last;) {
      last = Bits(1) != 0;
      const uint32_t kind = Bits(2);
      if (bad_) return false;
      if (kind == 0) {
        count_ = 0;
        bits_ = 0;
        if (at_ + 4 > in_.size()) return false;
        const size_t length = in_[at_] | size_t(in_[at_ + 1]) << 8;
        at_ += 4;
        if (at_ + length > in_.size() || out_.size() + length > limit_) return false;
        out_.insert(out_.end(), in_.begin() + ptrdiff_t(at_), in_.begin() + ptrdiff_t(at_ + length));
        at_ += length;
      } else if (kind == 1) {
        uint8_t lengths[320];
        for (int i = 0; i < 288; ++i) lengths[i] = uint8_t(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
        std::fill(lengths + 288, lengths + 320, uint8_t(5));
        if (!Codes(Table(lengths, 288), Table(lengths + 288, 30))) return false;
      } else if (kind == 2) {
        if (!Dynamic()) return false;
      } else {
        return false;
      }
    }
    return true;
  }

 private:
  struct Table {
    uint16_t count[16] = {}, symbol[288] = {};
    Table(const uint8_t* lengths, int n) {
      for (int i = 0; i < n; ++i) ++count[lengths[i]];
      count[0] = 0;
      uint16_t offset[16] = {};
      for (int i = 1; i < 15; ++i) offset[i + 1] = uint16_t(offset[i] + count[i]);
      for (int i = 0; i < n; ++i) {
        if (lengths[i]) symbol[offset[lengths[i]]++] = uint16_t(i);
      }
    }
  };
  uint32_t Bits(int n) {
    while (count_ < n) {
      if (at_ >= in_.size()) {
        bad_ = true;
        return 0;
      }
      bits_ |= uint32_t(in_[at_++]) << count_;
      count_ += 8;
    }
    const uint32_t value = bits_ & ((1u << n) - 1);
    bits_ >>= n;
    count_ -= n;
    return value;
  }
  int Symbol(const Table& t) {
    int code = 0, first = 0, index = 0;
    for (int length = 1; length <= 15; ++length) {
      code |= int(Bits(1));
      if (bad_) return -1;
      const int count = t.count[length];
      if (code - count < first) return t.symbol[index + (code - first)];
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    return -1;
  }
  bool Codes(const Table& lengths, const Table& distances) {
    static constexpr uint16_t kLength[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                           31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr uint8_t kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr uint16_t kDistance[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                             193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    for (;;) {
      const int symbol = Symbol(lengths);
      if (symbol < 0) return false;
      if (symbol < 256) {
        if (out_.size() >= limit_) return false;
        out_.push_back(uint8_t(symbol));
      } else if (symbol == 256) {
        return true;
      } else {
        if (symbol > 285) return false;
        size_t length = kLength[symbol - 257];
        length += Bits(kLengthBits[symbol - 257]);
        const int d = Symbol(distances);
        if (d < 0 || d > 29) return false;
        const size_t distance = kDistance[d] + Bits(d < 2 ? 0 : d / 2 - 1);
        if (bad_ || distance > out_.size() || out_.size() + length > limit_) return false;
        for (; length; --length) out_.push_back(out_[out_.size() - distance]);
      }
    }
  }
  bool Dynamic() {
    static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int literals = int(Bits(5)) + 257, distances = int(Bits(5)) + 1, codes = int(Bits(4)) + 4;
    if (bad_ || literals > 286 || distances > 30) return false;
    uint8_t lengths[320] = {};
    for (int i = 0; i < codes; ++i) lengths[kOrder[i]] = uint8_t(Bits(3));
    const Table table(lengths, 19);
    std::fill(std::begin(lengths), std::end(lengths), uint8_t(0));
    for (int i = 0; i < literals + distances;) {
      const int symbol = Symbol(table);
      if (symbol < 0) return false;
      if (symbol < 16) {
        lengths[i++] = uint8_t(symbol);
        continue;
      }
      if (symbol == 16 && i == 0) return false;
      const uint8_t value = symbol == 16 ? lengths[i - 1] : uint8_t(0);
      int times = symbol == 16 ? 3 + int(Bits(2)) : symbol == 17 ? 3 + int(Bits(3)) : 11 + int(Bits(7));
      if (bad_ || i + times > literals + distances) return false;
      while (times--) lengths[i++] = value;
    }
    return Codes(Table(lengths, literals), Table(lengths + literals, distances));
  }

  std::span<const uint8_t> in_;
  Bytes& out_;
  size_t limit_, at_ = 0;
  uint32_t bits_ = 0;
  int count_ = 0;
  bool bad_ = false;
};

// --- The .milo ---

uint32_t Little(std::span<const uint8_t> d, size_t at) {
  return uint32_t(d[at]) | uint32_t(d[at + 1]) << 8 | uint32_t(d[at + 2]) << 16 | uint32_t(d[at + 3]) << 24;
}
uint32_t Big(std::span<const uint8_t> d, size_t at) {
  return uint32_t(d[at]) << 24 | uint32_t(d[at + 1]) << 16 | uint32_t(d[at + 2]) << 8 | uint32_t(d[at + 3]);
}
void PutBig(Bytes& out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(v >> shift));
}
void PutText(Bytes& out, std::string_view s) {
  PutBig(out, uint32_t(s.size()));
  out.insert(out.end(), s.begin(), s.end());
}

constexpr uint32_t kMiloPlain = 0xCABEDEAF, kMiloDeflate = 0xCBBEDEAF, kMiloDeflateSized = 0xCDBEDEAF;
constexpr size_t kMostMilo = 32u << 20;

bool Unpack(std::span<const uint8_t> d, Bytes& out) {
  if (d.size() < 16) return false;
  const uint32_t magic = Little(d, 0), start = Little(d, 4), count = Little(d, 8);
  if (count > 4096 || d.size() < 16 + size_t(count) * 4) return false;
  size_t at = start;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t word = Little(d, 16 + size_t(i) * 4);
    const size_t size = word & 0xFFFFFF;
    if (at > d.size() || size > d.size() - at) return false;
    const auto block = d.subspan(at, size);
    at += size;
    const bool stored = magic == kMiloPlain || (magic == kMiloDeflateSized && (word & 0x1000000));
    if (stored) {
      out.insert(out.end(), block.begin(), block.end());
    } else if (magic == kMiloDeflate || magic == kMiloDeflateSized) {
      const size_t skip = magic == kMiloDeflateSized ? 4 : 0;
      if (size < skip || !Inflate(block.subspan(skip), out, 4u << 20).Run()) return false;
    } else {
      return false;
    }
    if (out.size() > kMostMilo) return false;
  }
  return true;
}

constexpr uint8_t kEnd[4] = {0xAD, 0xDE, 0xAD, 0xDE};

std::vector<std::span<const uint8_t>> Parts(std::span<const uint8_t> d) {
  std::vector<std::span<const uint8_t>> parts;
  auto from = d.begin();
  for (;;) {
    const auto end = std::search(from, d.end(), std::begin(kEnd), std::end(kEnd));
    parts.emplace_back(from, end);
    if (end == d.end()) return parts;
    from = end + 4;
  }
}

// A CharLipSync: its versions, no script, its visemes' names, then the frames.
bool IsLipSync(std::span<const uint8_t> d) {
  if (d.size() < 25 || Big(d, 0) > 1 || Big(d, 4) != 2 || Big(d, 8) > 64) return false;
  size_t at = 12 + Big(d, 8);
  if (at + 9 > d.size() || d[at] != 0) return false;
  const uint32_t visemes = Big(d, at + 5);
  at += 9;
  if (visemes > 200) return false;
  for (uint32_t i = 0; i < visemes; ++i) {
    if (at + 4 > d.size()) return false;
    const uint32_t length = Big(d, at);
    if (length > 64 || length > d.size() - at - 4) return false;
    at += 4 + length;
  }
  return at + 8 <= d.size() && Big(d, at + 4) <= d.size() - at - 8;
}

// The directory Rock Band 2's songs have: 7 cameras' places (a turn, then where it is), and one object.
Bytes MiloWith(std::span<const uint8_t> lip_sync) {
  Bytes out;
  PutBig(out, 25);
  PutText(out, "ObjectDir");
  PutText(out, "lipsync");
  PutBig(out, 4);
  PutBig(out, 21);
  PutBig(out, 1);
  PutText(out, "CharLipSync");
  PutText(out, "song.lipsync");
  PutBig(out, 20);
  PutBig(out, 7);
  constexpr uint32_t k0 = 0, k1 = 0x3F800000, kM1 = 0xBF800000, kFar = 0x44400000, kMFar = 0xC4400000;
  constexpr uint32_t kPlaces[7][12] = {
      {0x3F3504F3, 0xBF3504F3, k0, 0x3F13CD3A, 0x3F13CD3A, 0xBF13CD3A, 0x3ED105EB, 0x3ED105EB, 0x3F5105EB, 0xC3DDB3D7,
       0xC3DDB3D7, 0x43DDB3D7},
      {k0, kM1, k0, k1, k0, k0, k0, k0, k1, kMFar, k0, k0},
      {k0, k1, k0, kM1, k0, k0, k0, k0, k1, kFar, k0, k0},
      {k1, k0, k0, k0, k0, kM1, k0, k1, k0, k0, k0, kFar},
      {k1, k0, k0, k0, k0, k1, k0, kM1, k0, k0, k0, kMFar},
      {k1, k0, k0, k0, k1, k0, k0, k0, k1, k0, kMFar, k0},
      {kM1, k0, k0, k0, kM1, k0, k0, k0, k1, k0, kFar, k0}};
  for (const auto& place : kPlaces) {
    for (const uint32_t word : place) PutBig(out, word);
  }
  PutBig(out, 0);
  out.push_back(1);
  PutBig(out, 0);
  PutBig(out, 0);
  PutBig(out, 0);
  PutBig(out, 0);
  PutBig(out, 2);
  PutBig(out, 0);
  PutBig(out, 0);
  out.push_back(0);
  out.insert(out.end(), std::begin(kEnd), std::end(kEnd));
  if (lip_sync.empty()) {
    for (const uint32_t word : {0u, 2u, 0u}) PutBig(out, word);
    out.push_back(0);
    for (int i = 0; i < 5; ++i) PutBig(out, 0);
  } else {
    const size_t at = out.size();
    out.insert(out.end(), lip_sync.begin(), lip_sync.end());
    std::fill_n(out.begin() + ptrdiff_t(at), 4, uint8_t(0));  // Rock Band 2's version
  }
  out.insert(out.end(), std::begin(kEnd), std::end(kEnd));

  constexpr uint32_t kStart = 2064;
  Bytes file(kStart);
  const uint32_t header[5] = {kMiloPlain, kStart, 1, uint32_t(out.size()), uint32_t(out.size())};
  for (int i = 0; i < 5; ++i) {
    for (int b = 0; b < 4; ++b) file[size_t(i * 4 + b)] = uint8_t(header[i] >> (8 * b));
  }
  file.insert(file.end(), out.begin(), out.end());
  return file;
}

// --- The .mid ---

struct Event {
  uint32_t tick;
  uint8_t status;  // 0xFF: `data` is the kind and its bytes
  Bytes data;
  bool IsText() const { return status == 0xFF && !data.empty() && (data[0] == 1 || data[0] == 5); }
  std::string_view Text() const { return {reinterpret_cast<const char*>(data.data()) + 1, data.size() - 1}; }
  bool On() const { return status >> 4 == 9 && data[1] != 0; }
  bool Off() const { return status >> 4 == 8 || (status >> 4 == 9 && data[1] == 0); }
};
using Track = std::vector<Event>;

Track ReadTrack(std::span<const uint8_t> d) {
  Track track;
  size_t at = 0;
  uint32_t tick = 0;
  uint8_t status = 0;
  auto number = [&] {
    uint32_t v = 0;
    while (at < d.size()) {
      const uint8_t b = d[at++];
      v = v << 7 | (b & 0x7F);
      if (b < 0x80) break;
    }
    return v;
  };
  while (at < d.size()) {
    tick += number();
    if (at >= d.size()) break;
    if (d[at] == 0xFF) {
      if (at + 1 >= d.size()) break;
      const uint8_t kind = d[at + 1];
      at += 2;
      const size_t length = std::min<size_t>(number(), d.size() - at);
      if (kind == 0x2F) break;
      Event e{tick, 0xFF, {kind}};
      e.data.insert(e.data.end(), d.begin() + ptrdiff_t(at), d.begin() + ptrdiff_t(at + length));
      track.push_back(std::move(e));
      at += length;
    } else if (d[at] == 0xF0 || d[at] == 0xF7) {
      ++at;
      const size_t length = std::min<size_t>(number(), d.size() - at);
      at += length;
    } else {
      if (d[at] & 0x80) status = d[at++];
      const uint8_t kind = status >> 4;
      const size_t length = kind == 12 || kind == 13 ? 1 : 2;
      if (kind < 8 || kind == 15 || at + length > d.size()) break;
      track.push_back({tick, status, Bytes(d.begin() + ptrdiff_t(at), d.begin() + ptrdiff_t(at + length))});
      at += length;
    }
  }
  return track;
}

void WriteTrack(const Track& track, Bytes& out) {
  Bytes d;
  auto number = [&](uint32_t v) {
    uint8_t b[5];
    int n = 0;
    do {
      b[n++] = uint8_t(v & 0x7F);
      v >>= 7;
    } while (v);
    while (n--) d.push_back(uint8_t(b[n] | (n ? 0x80 : 0)));
  };
  uint32_t tick = 0;
  for (const Event& e : track) {
    number(e.tick - tick);
    tick = e.tick;
    d.push_back(e.status);
    if (e.status == 0xFF) {
      d.push_back(e.data[0]);
      number(uint32_t(e.data.size() - 1));
      d.insert(d.end(), e.data.begin() + 1, e.data.end());
    } else {
      d.insert(d.end(), e.data.begin(), e.data.end());
    }
  }
  for (const uint8_t b : {0x00, 0xFF, 0x2F, 0x00}) d.push_back(b);
  for (const char c : std::string_view("MTrk")) out.push_back(uint8_t(c));
  PutBig(out, uint32_t(d.size()));
  out.insert(out.end(), d.begin(), d.end());
}

std::string NameOf(const Track& track) {
  for (const Event& e : track) {
    if (e.status == 0xFF && e.data[0] == 3) return std::string(e.Text());
  }
  return {};
}

Event TextEvent(uint32_t tick, std::string_view text, uint8_t kind = 1) {
  Event e{tick, 0xFF, {kind}};
  e.data.insert(e.data.end(), text.begin(), text.end());
  return e;
}

class Tempo {
 public:
  Tempo(const Track& track, uint32_t division) : division_(division ? division : 480) {
    points_.push_back({0.0, 0, 500000});
    for (const Event& e : track) {
      if (e.status != 0xFF || e.data[0] != 0x51 || e.data.size() < 4) continue;
      const uint32_t value = uint32_t(e.data[1]) << 16 | uint32_t(e.data[2]) << 8 | e.data[3];
      if (e.tick == points_.back().tick) {
        points_.back().value = value;
      } else {
        points_.push_back({Seconds(e.tick), e.tick, value});
      }
    }
  }
  double Seconds(uint32_t tick) const {
    const Point& p = *(std::upper_bound(points_.begin(), points_.end(), tick,
                                        [](uint32_t t, const Point& q) { return t < q.tick; }) - 1);
    return p.seconds + double(tick - p.tick) * p.value / division_ / 1e6;
  }
  uint32_t Tick(double seconds) const {
    const Point& p = *(std::upper_bound(points_.begin() + 1, points_.end(), seconds,
                                        [](double s, const Point& q) { return s < q.seconds; }) - 1);
    return p.tick + uint32_t(std::max(0.0, (seconds - p.seconds) * 1e6 * division_ / std::max(1u, p.value)));
  }

 private:
  struct Point {
    double seconds;
    uint32_t tick, value;
  };
  uint32_t division_;
  std::vector<Point> points_;
};

// --- Cameras, lights and effects ---

struct Key {
  uint32_t tick;
  std::string value;
};
struct Span {
  uint32_t from, to;
  uint8_t note;
};
struct Venue {
  std::vector<Key> shots, lights, steps, effects, others;
  std::vector<Span> spots;
};

// The notes of Rock Band 2's VENUE.
constexpr uint8_t kNextLight = 48, kPreviousLight = 49, kFirstLight = 50, kCut = 60, kOnBass = 61, kOnDrums = 62,
                  kOnGuitar = 63, kOnVocals = 64, kNoBehind = 70, kOnlyFar = 71, kOnlyClose = 72, kNoClose = 73;
constexpr uint8_t kSpotBass = 37, kSpotDrums = 38, kSpotGuitar = 39, kSpotVocals = 40, kSingBass = 85, kSingDrums = 86,
                  kSingGuitar = 87;

constexpr std::pair<std::string_view, uint8_t> kEffects[] = {
    {"profilm_a", 96},          {"profilm_b", 104},     {"video_a", 107},
    {"film_16mm", 98},          {"shitty_tv", 109},     {"bloom", 96},
    {"film_sepia_ink", 99},     {"film_silvertone", 100}, {"film_b+w", 100},
    {"video_bw", 108},          {"contrast_a", 97},     {"photocopy", 102},
    {"film_blue_filter", 106},  {"desat_blue", 106},    {"video_security", 109},
    {"bright", 103},            {"posterize", 97},      {"clean_trails", 110},
    {"video_trails", 110},      {"flicker_trails", 110}, {"desat_posterize_trails", 110},
    {"film_contrast", 97},      {"film_contrast_blue", 106}, {"film_contrast_green", 97},
    {"film_contrast_red", 97},  {"horror_movie_special", 101}, {"photo_negative", 101},
    {"profilm_mirror_a", 105},  {"profilm_psychedelic_blue_red", 105}, {"space_woosh", 110}};

constexpr std::string_view kLights[] = {
    "blackout_fast", "blackout_slow", "bre", "dischord", "flare_fast", "flare_slow", "frenzy", "harmony", "loop_cool",
    "loop_warm", "manual_cool", "manual_warm", "searchlights", "silhouettes", "silhouettes_spot", "stomp", "strobe_fast",
    "strobe_slow", "sweep"};

constexpr std::string_view kDirected[] = {
    "all", "all_cam", "all_lt", "all_yeah", "bass", "bass_cam", "bass_cls", "bass_np", "bre", "brej", "crowd_b", "crowd_g",
    "crowdsurf", "drums", "drums_kd", "drums_lt", "drums_np", "drums_pnt", "duo_bass", "duo_drums", "duo_gb", "duo_guitar",
    "guitar", "guitar_cam", "guitar_cls", "guitar_np", "stagedive", "vocals", "vocals_cam", "vocals_cls", "vocals_np"};

template <size_t N>
bool Has(const std::string_view (&list)[N], std::string_view s) {
  return std::find(std::begin(list), std::end(list), s) != std::end(list);
}

// The community's songs: the VENUE track of the .mid.
Venue VenueOf(const Track& track) {
  Venue v;
  std::map<uint8_t, uint32_t> held;
  for (const Event& e : track) {
    if (e.IsText()) {
      std::string s = Lower(e.Text());
      while (!s.empty() && uint8_t(s.back()) <= ' ') s.pop_back();
      if (s.size() < 3 || s.front() != '[' || s.back() != ']') continue;
      s = s.substr(1, s.size() - 2);
      if (s.starts_with("coop_") || s.starts_with("directed_")) {
        v.shots.push_back({e.tick, s});
      } else if (s.starts_with("lighting")) {
        const size_t open = s.find('('), close = s.find(')');
        if (open != std::string::npos && close != std::string::npos && close > open) {
          v.lights.push_back({e.tick, s.substr(open + 1, close - open - 1)});
        }
      } else if (s == "verse" || s == "chorus") {
        v.lights.push_back({e.tick, s});
      } else if (s == "next" || s == "prev" || s == "first") {
        v.steps.push_back({e.tick, s});
      } else if (s.ends_with(".pp")) {
        v.effects.push_back({e.tick, s.substr(0, s.size() - 3)});
      } else if (s == "fogon" || s == "fogoff" || s.starts_with("bonusfx")) {
        v.others.push_back({e.tick, s == "fogon" ? "[FogOn]" : s == "fogoff" ? "[FogOff]" : "[" + s + "]"});
      }
    } else if (e.On()) {
      held[e.data[0]] = e.tick;
    } else if (e.Off()) {
      const auto on = held.find(e.data[0]);
      if (on == held.end()) continue;
      const uint8_t n = on->first;
      if ((n >= kSpotBass && n <= kSpotVocals) || (n >= kSingBass && n <= kSingGuitar)) {
        v.spots.push_back({on->second, e.tick, n});
      }
      held.erase(on);
    }
  }
  return v;
}

// Harmonix's songs: the keys of the .milo's song.anim, a property of the band's director after another.
Venue VenueOf(std::span<const uint8_t> anim, const Tempo& tempo, uint32_t end) {
  static constexpr uint8_t kProperty[] = {0, 0, 0, 12, 'B', 'a', 'n', 'd', 'D', 'i', 'r', 'e', 'c', 't', 'o', 'r', 1, 0, 1,
                                          0, 0, 0, 0,  0,   0,   0,   5};
  std::map<std::string, std::vector<Key>> all;
  auto from = anim.begin();
  for (;;) {
    from = std::search(from, anim.end(), std::begin(kProperty), std::end(kProperty));
    if (from == anim.end()) break;
    from += sizeof(kProperty);
    size_t at = size_t(from - anim.begin());
    bool ok = true;
    auto text = [&]() -> std::string {
      if (!ok || at + 4 > anim.size()) return ok = false, std::string();
      const uint32_t length = Big(anim, at);
      if (length > 256 || length > anim.size() - at - 4) return ok = false, std::string();
      at += 4 + length;
      return {reinterpret_cast<const char*>(anim.data()) + at - length, length};
    };
    const std::string property = text();
    at += 4;
    text();
    at += 5;
    if (!ok || at + 4 > anim.size()) continue;
    const uint32_t count = Big(anim, at);
    at += 4;
    std::vector<Key> keys;
    for (uint32_t i = 0; i < count && ok; ++i) {
      std::string value = text();
      if (property == "postproc") value = text();
      if (!ok || at + 4 > anim.size()) break;
      const uint32_t bits = Big(anim, at);
      float frame;
      std::memcpy(&frame, &bits, 4);
      at += 4;
      if (std::isfinite(frame)) keys.push_back({tempo.Tick(std::max(0.0, double(frame) / 30.0)), Lower(value)});
    }
    all[property] = std::move(keys);
  }
  Venue v;
  // The cameras are there once for each line-up; Rock Band 2's is the one without keys.
  size_t most = 0;
  for (const char* name : {"shot_bg", "shot_5", "shot_gk", "shot_bk"}) {
    const auto& keys = all[name];
    if (keys.size() > most) {
      most = keys.size();
      v.shots = keys;
    }
    if (most >= 20) break;
  }
  v.lights = all["lightpreset"];
  v.steps = all["lightpreset_keyframe"];
  for (const Key& k : all["postproc"]) {
    v.effects.push_back({k.tick, k.value.ends_with(".pp") ? k.value.substr(0, k.value.size() - 3) : k.value});
  }
  for (const Key& k : all["stagekit_fog"]) v.others.push_back({k.tick, k.value == "on" ? "[FogOn]" : "[FogOff]"});
  for (const Key& k : all["world_event"]) {
    if (k.value.starts_with("bonusfx")) v.others.push_back({k.tick, "[" + k.value + "]"});
  }
  constexpr std::pair<const char*, uint8_t> kSpots[] = {
      {"spot_bass", kSpotBass},   {"spot_drums", kSpotDrums}, {"spot_guitar", kSpotGuitar}, {"spot_vocal", kSpotVocals},
      {"part2_sing", kSingGuitar}, {"part3_sing", kSingBass}, {"part4_sing", kSingDrums}};
  for (const auto& [name, note] : kSpots) {
    const auto& keys = all[name];
    for (size_t i = 0; i < keys.size(); ++i) {
      if (keys[i].value != "on" && keys[i].value != "singalong_on") continue;
      v.spots.push_back({keys[i].tick, i + 1 < keys.size() ? keys[i + 1].tick : end, note});
    }
  }
  return v;
}

// One cut: a text, or the cut's note with those that say whom and from where.
void Cut(const std::string& shot, uint32_t tick, Track& texts, std::vector<Span>& notes, uint32_t length) {
  if (shot.starts_with("directed_")) {
    std::string name = shot.substr(9);
    if (name.ends_with("_pt") || name.ends_with("_pr")) name.resize(name.size() - 3);
    if (name == "duo_kv") name = "vocals";
    if (name == "duo_kg") name = "duo_guitar";
    if (name == "duo_kb") name = "duo_bass";
    if (name == "crowd") name = "crowd_g";
    if (!Has(kDirected, name)) name = name == "keys_cam" ? "all_cam" : "all";
    texts.push_back(TextEvent(tick, "[do_directed_cut directed_" + name + "]"));
    return;
  }
  auto note = [&](uint8_t n) { notes.push_back({tick, tick + length, n}); };
  note(kCut);
  std::string_view rest = std::string_view(shot).substr(5);  // after "coop_"
  const std::string_view who = rest.substr(0, rest.find('_'));
  const std::string_view how = who.size() < rest.size() ? rest.substr(who.size() + 1) : std::string_view();
  const bool all = who == "all", front = who == "front";
  bool any = false;
  for (const auto& [letter, n] : {std::pair{'b', kOnBass}, {'d', kOnDrums}, {'g', kOnGuitar}, {'v', kOnVocals}}) {
    if (all || (front && letter != 'd') || (!all && !front && who.find(letter) != std::string_view::npos)) {
      note(n);
      any = true;
    }
  }
  if (!any) {  // the keys alone
    for (const uint8_t n : {kOnBass, kOnDrums, kOnGuitar, kOnVocals}) note(n);
  }
  if (how == "far") {
    note(kOnlyFar);
  } else if (how == "near") {
    note(kNoBehind);
  } else if (how.starts_with("closeup")) {
    note(kNoBehind);
    note(kOnlyClose);
  } else if (how == "behind") {
    note(kNoClose);
  }
}

Track VenueTrack(Venue v, const Tempo& tempo, uint32_t division, uint32_t end, bool& made_up, int& cuts) {
  made_up = v.shots.size() < 20;
  if (made_up) {
    // A song that leaves it to the game: Rock Band 2 has no director of its own. The same every time.
    static constexpr const char* kShots[] = {"coop_all_far",    "coop_v_near",  "coop_g_near",      "coop_v_closeup",
                                             "coop_d_near",     "coop_bg_near", "coop_b_near",      "coop_all_behind",
                                             "coop_front_near", "coop_g_closeup", "coop_gv_near"};
    static constexpr const char* kLighting[] = {"verse", "chorus", "loop_cool", "sweep", "loop_warm"};
    std::minstd_rand random(end | 1);
    v.shots.clear();
    size_t last = std::size(kShots);
    double at = 0.0;
    for (uint32_t tick = 0; tick < end; tick = tempo.Tick(at)) {
      size_t shot = random() % std::size(kShots);
      if (shot == last) shot = (shot + 1) % std::size(kShots);
      last = shot;
      v.shots.push_back({tick, kShots[shot]});
      at += 2.5 + double(random() % 1000) / 400.0;
    }
    if (v.lights.size() < 4) {
      v.lights.clear();
      v.steps.clear();
      v.effects.clear();
      size_t i = 0;
      for (double s = 0.0; tempo.Tick(s) < end; s += 20.0) v.lights.push_back({tempo.Tick(s), kLighting[i++ % 5]});
      for (const Key& k : v.shots) v.steps.push_back({k.tick, "next"});
    }
  }
  const uint32_t blip = std::max(1u, division / 8);
  Track texts;
  std::vector<Span> notes;
  for (const Key& k : v.shots) {
    if (k.tick >= end) continue;
    Cut(k.value.starts_with("coop_") || k.value.starts_with("directed_") ? k.value : "coop_all_far", k.tick, texts, notes,
        blip);
    ++cuts;
  }
  for (const Key& k : v.lights) {
    if (k.tick >= end) continue;
    if (k.value == "verse" || k.value == "chorus") {
      // Rock Band 2 tells the part of the song, and which lights those of the part are.
      texts.push_back(TextEvent(k.tick, "[" + k.value + "]"));
      texts.push_back(TextEvent(k.tick, "[lighting ()]"));
    } else {
      const std::string_view name = k.value == "blackout_spot" ? "silhouettes_spot" : k.value == "intro" ? "manual_cool"
                                    : Has(kLights, k.value) ? std::string_view(k.value) : std::string_view();
      texts.push_back(TextEvent(k.tick, "[lighting (" + std::string(name) + ")]"));
    }
  }
  for (const Key& k : v.others) {
    if (k.tick < end) texts.push_back(TextEvent(k.tick, k.value));
  }
  for (const Key& k : v.steps) {
    const uint8_t n = k.value == "next" ? kNextLight : k.value == "prev" ? kPreviousLight : k.value == "first" ? kFirstLight : 0;
    if (n && k.tick < end) notes.push_back({k.tick, k.tick + blip, n});
  }
  for (const Key& k : v.effects) {
    if (k.tick >= end) continue;
    const auto known = std::find_if(std::begin(kEffects), std::end(kEffects), [&](const auto& e) { return e.first == k.value; });
    notes.push_back({k.tick, k.tick + blip, known == std::end(kEffects) ? uint8_t(96) : known->second});
  }
  for (const Span& s : v.spots) {
    if (s.from < end && s.to > s.from) notes.push_back({s.from, std::min(s.to, end), s.note});
  }
  // One note at a time of each: two at once are one, and one ends before the next.
  std::stable_sort(notes.begin(), notes.end(), [](const Span& a, const Span& b) {
    return a.note != b.note ? a.note < b.note : a.from < b.from;
  });
  Track track = std::move(texts);
  for (size_t i = 0; i < notes.size(); ++i) {
    const bool more = i + 1 < notes.size() && notes[i + 1].note == notes[i].note;
    if (more && notes[i + 1].from == notes[i].from) continue;
    const uint32_t to = more ? std::min(notes[i].to, notes[i + 1].from) : notes[i].to;
    track.push_back({notes[i].from, 0x90, {notes[i].note, 96}});
    track.push_back({to, 0x80, {notes[i].note, 0}});
  }
  std::stable_sort(track.begin(), track.end(), [](const Event& a, const Event& b) {
    return a.tick != b.tick ? a.tick < b.tick : (a.status == 0x90) < (b.status == 0x90);
  });
  track.insert(track.begin(), TextEvent(0, "VENUE", 3));
  return track;
}

// Rock Band 2's own VENUE: the community's packs have some of its songs.
bool IsRb2Venue(const Track& track) {
  bool cut = false;
  for (const Event& e : track) {
    if (e.IsText() && (e.Text().starts_with("[coop_") || e.Text().starts_with("[directed_"))) return false;
    cut |= e.On() && e.data[0] == kCut;
  }
  return cut;
}

// MOVES: for the band on stage only (src/band_moves.cpp).
constexpr std::string_view kTracks[] = {"PART DRUMS",  "PART BASS",  "PART GUITAR",  "PART VOCALS",  "EVENTS",
                                        "MOVES DRUMS", "MOVES BASS", "MOVES GUITAR", "MOVES VOCALS", "BEAT"};

}  // namespace

Bytes LipSyncFile(std::span<const uint8_t> lip_sync) { return MiloWith(lip_sync); }

bool TranslateSong(const Song& song, std::span<const uint8_t> mid, std::span<const uint8_t> milo, const TextFor& text,
                   Translated& out) {
  if (mid.size() < 22 || std::memcmp(mid.data(), "MThd", 4) != 0) return false;
  const uint32_t division = uint32_t(mid[12]) << 8 | mid[13];
  std::vector<Track> tracks;
  for (size_t at = 8 + size_t(Big(mid, 4)); at + 8 <= mid.size();) {
    const size_t length = std::min<size_t>(Big(mid, at + 4), mid.size() - at - 8);
    if (std::memcmp(mid.data() + at, "MTrk", 4) == 0) tracks.push_back(ReadTrack(mid.subspan(at + 8, length)));
    at += 8 + length;
  }
  if (tracks.size() < 2) return false;
  const Tempo tempo(tracks[0], division);

  std::vector<const Track*> kept{&tracks[0]};
  Track guitar;
  const Track* venue = nullptr;
  std::set<std::string> seen;
  uint32_t end = 0, last = 0;
  bool has_keys = false;
  for (const Track& t : tracks) has_keys |= song.keys && NameOf(t) == "PART KEYS";
  for (size_t i = 1; i < tracks.size(); ++i) {
    Track& t = tracks[i];
    const std::string name = NameOf(t);
    if (!t.empty()) last = std::max(last, t.back().tick);
    if (name == "VENUE") {
      venue = &t;
      continue;
    }
    if (has_keys && name == "PART KEYS") {
      guitar.push_back(TextEvent(0, "PART GUITAR", 3));
      for (Event& e : t) {
        if (e.status == 0xFF && e.data[0] == 3) continue;
        if (e.status != 0xFF && (e.data[0] < 60 || e.data[0] == 104)) continue;
        guitar.push_back(std::move(e));
      }
      kept.push_back(&guitar);
      continue;
    }
    if (!Has(kTracks, name) || (has_keys && name == "PART GUITAR") || !seen.insert(name).second) continue;
    if (name == "EVENTS") {
      for (Event& e : t) {
        if (!e.IsText()) continue;
        if (e.Text() == "[end]") end = e.tick;
        if (e.Text().starts_with("[prc_")) e = TextEvent(e.tick, "[section " + std::string(e.Text().substr(5)));
      }
    } else if (name == "PART VOCALS") {
      std::erase_if(t, [](const Event& e) { return (e.On() || e.Off()) && e.data[0] < 2; });  // the lyrics' shifts
      for (Event& e : t) {
        if (e.IsText() && !Plain(e.Text())) {
          const uint8_t kind = e.data[0];
          e = TextEvent(e.tick, text(e.Text()), kind);
        }
      }
    }
    kept.push_back(&t);
  }
  if (end == 0) end = last;

  // The singer's weights: where the voice is, 60 a second.
  out.weights.assign(size_t(tempo.Seconds(std::max(end, last)) * 60.0) + 8, 0);
  for (const Track* t : kept) {
    if (NameOf(*t) != "PART VOCALS" && NameOf(*t) != "MOVES VOCALS") continue;
    std::map<uint8_t, uint32_t> on;
    for (const Event& e : *t) {
      if (!e.On() && !e.Off()) continue;
      if (e.data[0] < 36 || e.data[0] > 84) continue;
      if (e.On()) {
        on[e.data[0]] = e.tick;
      } else if (const auto from = on.find(e.data[0]); from != on.end()) {
        const size_t a = size_t(tempo.Seconds(from->second) * 60.0), b = size_t(tempo.Seconds(e.tick) * 60.0);
        for (size_t i = a; i <= b && i < out.weights.size(); ++i) out.weights[i] = 254;
        on.erase(from);
      }
    }
  }

  // The lip sync, the lead's: the one named so among those there are.
  Bytes body;
  std::span<const uint8_t> lead, anim;
  if (Unpack(milo, body)) {
    std::vector<std::span<const uint8_t>> lips;
    static constexpr std::string_view kDirector = "BandDirector";
    for (const auto part : Parts(body)) {
      if (IsLipSync(part)) {
        lips.push_back(part);
      } else if (part.size() > anim.size() &&
                 std::search(part.begin(), part.end(), kDirector.begin(), kDirector.end()) != part.end()) {
        anim = part;
      }
    }
    std::vector<std::string> names;
    static constexpr std::string_view kClass = "CharLipSync";
    for (auto at = body.begin();;) {
      at = std::search(at, body.end(), kClass.begin(), kClass.end());
      if (at == body.end()) break;
      at += ptrdiff_t(kClass.size());
      const size_t p = size_t(at - body.begin());
      if (p + 4 > body.size()) break;
      const uint32_t length = Big(body, p);
      if (length < 9 || length > 64 || p + 4 + length > body.size()) continue;
      names.emplace_back(reinterpret_cast<const char*>(body.data()) + p + 4, length);
    }
    const auto named = std::find(names.begin(), names.end(), "song.lipsync");
    if (!lips.empty()) {
      lead = lips[names.size() == lips.size() && named != names.end() ? size_t(named - names.begin()) : 0];
    }
  }
  out.milo = MiloWith(lead);

  Track own_venue;
  if (venue && IsRb2Venue(*venue)) {
    kept.push_back(venue);
    out.cuts = -1;
  } else {
    Venue v = venue ? VenueOf(*venue) : Venue{};
    if (v.shots.empty() && !anim.empty()) {
      v = VenueOf(anim, tempo, end);
      out.from_milo = true;
    }
    own_venue = VenueTrack(std::move(v), tempo, division, end, out.made_up, out.cuts);
    kept.push_back(&own_venue);
  }

  out.mid.clear();
  for (const char c : std::string_view("MThd")) out.mid.push_back(uint8_t(c));
  PutBig(out.mid, 6);
  for (const uint32_t v : {1u, uint32_t(kept.size()), division}) {
    out.mid.push_back(uint8_t(v >> 8));
    out.mid.push_back(uint8_t(v));
  }
  for (const Track* t : kept) WriteTrack(*t, out.mid);
  return true;
}

}  // namespace rb2::rb3
