// rb2 - a singer's lip sync (docs/song-import.md): the chart's own, at the end, or for songs without one from the lyrics.
//
// The game's faces know poses named by a word that has the sound (Bump: b, m, p; Oat: oh), each in a low and a high
// form. A CharLipSync tells for 30 frames a second the poses' weights, of a frame only those that changed. The sounds
// come from the syllables' spelling, by rules for romanized Japanese, English and Polish.
//
// How a face moves is measured from the 84 songs of the game's disc, which have theirs made by hand: the mouth runs ahead
// of the voice, a consonant has its pose 115 ms before the note and the vowel at its start; it opens a third of a second
// before a phrase and closes as slowly after it, but not in gaps of less than half a second; a pose is four parts low and one part
// high, however high the note; brows and lids move with the phrases.

#include "song_import.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <string>
#include <utility>

namespace rb2::import {
namespace {

enum Viseme : uint8_t { kBump, kCage, kChurch, kEarth, kEat, kFave, kIf, kNew, kOat, kOx, kRoar, kSize, kThough, kTold, kWet, kMouths };
constexpr const char* kNames[] = {"Bump", "Cage", "Church", "Earth", "Eat",  "Fave", "If", "New",
                                  "Oat",  "Ox",   "Roar",   "Size", "Though", "Told", "Wet"};
// After the mouth's low forms and the high ones, the eyes and brows.
enum Look : uint8_t { kBlink, kSquint, kBrowDown, kBrowPouty, kBrowAggressive, kBrowUp, kBrowDramatic, kLooks };
constexpr const char* kLookNames[] = {"Blink", "Squint", "Brow_down", "Brow_pouty", "Brow_aggressive", "Brow_up", "Brow_dramatic"};
constexpr size_t kEyes = kMouths * 2, kAll = kEyes + kLooks;

using Mouth = std::array<float, kMouths>;
constexpr double kFrame = 1000.0 / 30;

Mouth Pose(std::initializer_list<std::pair<Viseme, float>> parts) {
  Mouth m{};
  for (const auto& [viseme, weight] : parts) m[viseme] = weight;
  return m;
}
const Mouth kAh = Pose({{kOx, 0.95f}}), kEh = Pose({{kIf, 0.75f}, {kEarth, 0.3f}}), kEe = Pose({{kEat, 0.85f}, {kIf, 0.25f}}),
            kOh = Pose({{kOat, 0.5f}, {kWet, 0.45f}, {kOx, 0.15f}}), kOo = Pose({{kWet, 0.55f}, {kOat, 0.45f}}),
            kUh = Pose({{kIf, 0.8f}, {kOx, 0.15f}});

struct Sounds {
  std::vector<Mouth> before, vowel, after;
};

// Small letters without their accents; what is no letter is left out.
std::string Plain(std::string_view s) {
  static constexpr std::pair<std::string_view, std::string_view> kLetters[] = {
      {"ą", "on"}, {"ę", "en"}, {"Ą", "on"}, {"Ę", "en"}, {"ó", "u"}, {"Ó", "u"}, {"ł", "w"}, {"Ł", "w"}, {"ś", "sh"},
      {"Ś", "sh"}, {"ć", "ch"}, {"Ć", "ch"}, {"ż", "sh"}, {"Ż", "sh"}, {"ź", "sh"}, {"Ź", "sh"}, {"ń", "n"}, {"Ń", "n"},
      {"ü", "u"}, {"ö", "o"}, {"ä", "e"}, {"é", "e"}, {"è", "e"}, {"ê", "e"}, {"á", "a"}, {"à", "a"}, {"â", "a"}, {"í", "i"},
      {"ú", "u"}, {"ñ", "n"}, {"ç", "s"}, {"ū", "u"}, {"ō", "o"}, {"ā", "a"}, {"ē", "e"}, {"ī", "i"}};
  std::string out;
  for (size_t i = 0; i < s.size();) {
    const char c = s[i];
    if (uint8_t(c) < 0x80) {
      if (c >= 'A' && c <= 'Z') out += char(c + 32);
      if (c >= 'a' && c <= 'z') out += c;
      ++i;
      continue;
    }
    size_t length = 1;
    for (const auto& [letter, plain] : kLetters) {
      if (!s.substr(i).starts_with(letter)) continue;
      out += plain;
      length = letter.size();
      break;
    }
    i += length;
  }
  return out;
}

bool Vowel(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }

void Consonants(std::string_view s, std::vector<Mouth>& out) {
  static constexpr std::pair<std::string_view, Viseme> kPairs[] = {
      {"sch", kChurch}, {"tch", kChurch}, {"sh", kChurch}, {"ch", kChurch}, {"sz", kChurch}, {"cz", kChurch},
      {"rz", kChurch},  {"th", kThough},  {"ph", kFave},   {"wh", kWet},    {"ck", kCage},   {"ng", kNew}};
  const auto add = [&](Viseme viseme, float weight) {
    const Mouth pose = viseme == kCage ? Pose({{kCage, weight}, {kIf, 0.35f}}) : Pose({{viseme, weight}});
    if (out.empty() || out.back() != pose) out.push_back(pose);
  };
  while (!s.empty()) {
    const auto two = std::find_if(std::begin(kPairs), std::end(kPairs), [&](const auto& p) { return s.starts_with(p.first); });
    if (two != std::end(kPairs)) {
      add(two->second, two->second == kCage ? 0.5f : 0.8f);
      s.remove_prefix(two->first.size());
      continue;
    }
    switch (s.front()) {
      case 'b': case 'm': case 'p': add(kBump, 1.0f); break;
      case 'f': case 'v': add(kFave, 0.9f); break;
      case 'w': add(kWet, 0.9f); break;
      case 's': case 'z': case 'c': case 'x': add(kSize, 0.8f); break;
      case 'j': add(kChurch, 0.8f); break;
      case 'd': case 'l': case 't': add(kTold, 0.8f); break;
      case 'n': add(kNew, 0.7f); break;
      case 'r': add(kRoar, 0.85f); break;
      case 'y': add(kEat, 0.6f); break;
      case 'g': case 'k': case 'q': add(kCage, 0.5f); break;
      default: break;  // h: the vowel's own
    }
    s.remove_prefix(1);
  }
  if (out.size() > 2) out.erase(out.begin() + 1, out.end() - 1);  // no mouth makes more of them in time
}

enum class Language { kEnglish, kJapanese, kPolish };

// Japanese and Polish vowels, which are spoken as they are written; at most the last two of them.
std::vector<Mouth> PlainVowels(std::string_view v, Language language) {
  std::vector<Mouth> out;
  if (language == Language::kJapanese && v == "ou") return {kOh};
  for (const char c : v) {
    const Mouth& mouth = c == 'a' ? kAh : c == 'e' ? kEh : c == 'i' ? kEe : c == 'o' ? kOh : c == 'y' ? kUh : kOo;
    if (out.empty() || out.back() != mouth) out.push_back(mouth);
  }
  if (out.size() > 2) out.erase(out.begin(), out.end() - 2);
  return out;
}

// English: the vowel's letters and what comes after them, `last` being the syllable's end.
std::vector<Mouth> Vowels(std::string_view v, std::string_view after, bool long_by_e) {
  if (v == "y") return {after.empty() ? kEe : kUh};
  static const std::pair<std::string_view, std::vector<Mouth>> kGroups[] = {
      {"ee", {kEe}},      {"ea", {kEe}},      {"ie", {kEe}},      {"ii", {kEe}},      {"oo", {kOo}},      {"uu", {kOo}},
      {"ai", {kAh, kEe}}, {"ay", {kAh, kEe}}, {"ei", {kEh, kEe}}, {"ey", {kEh, kEe}}, {"oi", {kOh, kEe}}, {"oy", {kOh, kEe}},
      {"ou", {kAh, kOh}}, {"ow", {kAh, kOo}}, {"au", {kAh, kOo}}, {"aw", {kAh}},      {"ue", {kOo}},      {"ew", {kOo}},
      {"oa", {kOh}},      {"ia", {kEe, kAh}}, {"io", {kEe, kOh}}, {"iu", {kEe, kOo}}, {"ae", {kAh, kEh}}, {"ao", {kAh, kOh}},
      {"ui", {kOo, kEe}}, {"oe", {kOh, kEh}}, {"ua", {kOo, kAh}}, {"uo", {kOo, kOh}}, {"eo", {kEh, kOh}}, {"eu", {kEh, kOo}}};
  if (v == "i" && after.starts_with("gh")) return {kAh, kEe};
  for (const auto& [letters, mouths] : kGroups) {
    if (v.starts_with(letters)) return mouths;
  }
  const bool closed = !after.empty();
  switch (v.empty() ? ' ' : v.front()) {
    case 'a': return long_by_e ? std::vector<Mouth>{kEh, kEe} : std::vector<Mouth>{kAh};
    case 'e': return {kEh};
    case 'i': return long_by_e ? std::vector<Mouth>{kAh, kEe} : std::vector<Mouth>{closed ? kUh : kEe};
    case 'o': return closed ? std::vector<Mouth>{kAh} : std::vector<Mouth>{kAh, kOh};
    case 'u': return {closed && !long_by_e ? kUh : kOo};
    default: return {kUh};
  }
}

// One of Japanese's syllables: ka, shi, tsu, ryo, n, wo.
bool Romaji(std::string_view s) {
  static constexpr std::string_view kStarts[] = {"",  "k", "g",  "s",  "z",  "t",  "d",  "n",  "h",  "b",  "p",  "m",  "y", "r", "w",
                                                 "j", "f", "sh", "ch", "ts", "ky", "gy", "ny", "hy", "by", "py", "my", "ry"};
  if (s.size() > 1 && s.ends_with('n')) s.remove_suffix(1);
  if (s == "n") return true;
  size_t from = 0;
  while (from < s.size() && !Vowel(s[from])) ++from;
  if (from == s.size() || s.size() - from > 2) return false;
  for (const char c : s.substr(from)) {
    if (!Vowel(c)) return false;
  }
  return std::find(std::begin(kStarts), std::end(kStarts), s.substr(0, from)) != std::end(kStarts);
}

// Whether the lyrics have Polish's own letters.
bool Polish(const std::vector<Sung>& sung) {
  size_t found = 0;
  for (const Sung& s : sung) {
    for (const std::string_view letter : {"ą", "ę", "ł", "ś", "ć", "ż", "ź", "ń"}) found += s.text.find(letter) != std::string::npos;
  }
  return found > 2;
}

Sounds SoundsOf(std::string_view syllable, Language language) {
  static constexpr std::pair<std::string_view, std::string_view> kWords[] = {  // what the rules get wrong most often
      {"the", "thuh"}, {"my", "mai"},   {"by", "bai"},   {"why", "wai"},  {"fly", "flai"}, {"cry", "krai"}, {"try", "trai"},
      {"sky", "skai"}, {"eye", "ai"},   {"bye", "bai"},  {"die", "dai"},  {"lie", "lai"},  {"tie", "tai"},  {"im", "aim"},
      {"love", "luv"}, {"come", "kum"}, {"some", "sum"}, {"one", "wun"},  {"done", "dun"}, {"two", "tuu"},  {"to", "tuu"},
      {"do", "duu"},   {"you", "yuu"},  {"who", "huu"},  {"through", "thruu"}, {"are", "ar"}, {"was", "wuz"}, {"what", "wut"},
      {"of", "uv"},    {"she", "shii"}, {"he", "hii"},   {"we", "wii"},   {"be", "bii"},   {"me", "mii"},   {"your", "yor"},
      {"yeah", "yea"}, {"day", "dei"},  {"way", "wei"},  {"say", "sei"},  {"they", "thei"}, {"have", "hev"},
      {"give", "giv"}, {"live", "liv"}, {"i", "ai"},     {"tion", "shun"}, {"a", "uh"},    {"and", "end"},  {"that", "thet"},
      {"can", "ken"},  {"back", "bek"}, {"man", "men"},  {"hand", "hend"}, {"last", "lest"}, {"at", "et"},  {"as", "ez"},
      {"had", "hed"},  {"bad", "bed"},  {"now", "nau"},  {"down", "daun"}, {"how", "hau"}, {"out", "aut"},  {"all", "ol"},
      {"know", "nou"}, {"go", "gou"},   {"no", "nou"},   {"so", "sou"},   {"night", "nait"}, {"right", "rait"}, {"youre", "yor"},
      {"woah", "wou"}, {"whoa", "wou"}, {"oh", "ou"},    {"were", "wur"}, {"there", "ther"}, {"where", "wer"}, {"been", "bin"}};
  std::string s = Plain(syllable);
  const bool english = language == Language::kEnglish;
  bool known = false;
  for (const auto& [word, sound] : kWords) {
    if (s != word) continue;
    if (english && (!syllable.ends_with('-') || s.size() > 2)) s = sound, known = true;
    break;
  }
  Sounds out;
  size_t from = 0;
  while (from < s.size() && !Vowel(s[from]) && !(s[from] == 'y' && (from + 1 == s.size() || !Vowel(s[from + 1])))) ++from;
  if (from == s.size()) {  // n, mm, shh
    Consonants(s, out.vowel);
    return out;
  }
  size_t to = from + 1;
  while (to < s.size() && (Vowel(s[to]) || ((s[to] == 'y' || s[to] == 'w') && (to + 1 == s.size() || !Vowel(s[to + 1]))))) ++to;
  const std::string_view text = s, vowel = text.substr(from, to - from);
  std::string_view after = text.substr(to);
  const bool long_by_e = english && !known && after.size() == 2 && after[1] == 'e' && !Vowel(after[0]);  // make, time
  if (after.size() > 1 && after.ends_with('e')) after.remove_suffix(1);
  Consonants(text.substr(0, from), out.before);
  out.vowel = english ? Vowels(vowel, after, long_by_e) : PlainVowels(vowel, language);
  if (after != "h") Consonants(after, out.after);
  return out;
}

struct Key {
  double ms;
  Mouth mouth;
};

// The mouth's keys for all syllables, in order; between two it changes evenly, slower at both ends.
std::vector<Key> Keys(const std::vector<Sung>& sung) {
  constexpr double kLead = 115, kStep = 75, kOpening = 330, kClosing = 330, kStaysOpen = 540;
  std::vector<bool> romaji;
  for (const Sung& s : sung) romaji.push_back(Romaji(Plain(s.text)));
  const bool polish = Polish(sung);
  std::vector<Sounds> sounds;
  for (size_t i = 0; i < sung.size(); ++i) {
    const size_t from = i < 6 ? 0 : i - 6, to = std::min(sung.size(), i + 7);
    const auto count = std::count(romaji.begin() + ptrdiff_t(from), romaji.begin() + ptrdiff_t(to), true);
    const bool japanese = romaji[i] && size_t(count) * 5 >= (to - from) * 4;
    sounds.push_back(SoundsOf(sung[i].text, polish ? Language::kPolish : japanese ? Language::kJapanese : Language::kEnglish));
  }
  // How long before its note a syllable's last consonant is, and the first: sooner when the one before is short.
  const auto lead = [&](size_t i) {
    return i == 0 ? kLead : std::clamp((sung[i].from - sung[i - 1].from) * 0.6, 40.0, kLead);
  };
  const auto starts = [&](size_t i) {
    const double count = double(sounds[i].before.size());
    return sung[i].from - (count > 0 ? lead(i) + (count - 1) * std::min(kStep, lead(i) * 0.5) : 0);
  };

  std::vector<Key> keys{{0, {}}};
  const auto add = [&](double ms, const Mouth& mouth) { keys.push_back({std::max(ms, keys.back().ms + 1), mouth}); };
  const auto scaled = [](Mouth m, float by) {
    for (float& weight : m) weight *= by;
    return m;
  };
  for (size_t i = 0; i < sung.size(); ++i) {
    const Sung& now = sung[i];
    const Sounds& sound = sounds[i];
    const bool opens = i == 0 || now.from - sung[i - 1].to >= kStaysOpen;
    const bool closes = i + 1 == sung.size() || sung[i + 1].from - now.to >= kStaysOpen;
    if (opens) add(now.from - kOpening, {});
    double at = starts(i);
    for (const Mouth& mouth : sound.before) add(at, mouth), at += std::min(kStep, lead(i) * 0.5);

    // The vowel, from a little before the note to the consonants after it, which come before the next syllable's.
    const double step = std::min(kStep, (now.to - now.from) * 0.3), after = double(sound.after.size());
    double end = std::max(now.from + 40, now.to - 35);
    if (!closes) end = std::max(now.from + 20, std::min(end, starts(i + 1) - (sounds[i + 1].before.empty() ? 130 : 115)));
    const double last = after > 0 ? end - (after - 1) * step : end;
    const double from = now.from - 10, change = after > 0 ? std::min(700.0, (last - from) * 0.6) : 0, to = std::max(from + 5, last - change);
    const size_t count = sound.vowel.size();
    if (count > 1) {
      // The first of two sounds is short, the second is held.
      add(from - 15, sound.vowel[0]);
      const double second = from + std::min(500.0, (to - from) * 0.6);
      for (size_t n = 1; n < count; ++n) add(second, sound.vowel[n]);
      if (to - second > 80) add(to, scaled(sound.vowel[count - 1], 0.93f));
    } else if (count == 1) {
      add(from, sound.vowel[0]);
      if (to - from > 80) add(to, scaled(sound.vowel[0], 0.93f));
    }
    at = last;
    for (const Mouth& mouth : sound.after) add(at, mouth), at += step;
    if (closes) add(std::max(now.to, keys.back().ms) + kClosing, {});
  }
  return keys;
}

// What the eyes and brows do: up to 255.
std::vector<std::array<uint8_t, kLooks>> Looks(const std::vector<Sung>& sung, size_t frames) {
  std::vector<std::array<uint8_t, kLooks>> face(frames);
  uint32_t state = uint32_t(sung.size()) * 2654435761u + uint32_t(sung[0].from);
  const auto random = [&](double low, double high) {
    state = state * 1664525u + 1013904223u;
    return low + (high - low) * double(state >> 16) / 65536;
  };
  // While singing one or two brows are up, and change every few seconds, with a syllable.
  std::array<double, kLooks> goal{}, value{};
  goal[kSquint] = value[kSquint] = random(35, 75);
  size_t next = 0;
  double changes = 0, shut_until = -1;
  for (size_t f = 0; f < frames; ++f) {
    const double ms = double(f) * kFrame;
    bool starts = false;
    while (next < sung.size() && sung[next].from - 250 <= ms) starts = true, ++next;
    if (starts && ms >= changes) {
      for (size_t l = kBrowDown; l < kLooks; ++l) goal[l] = 0;
      const double strong = random(100, 210), kind = random(0, 1);
      if (kind < 0.45) {
        goal[kBrowDown] = strong, goal[kBrowPouty] = strong * random(0.7, 1);
      } else if (kind < 0.65) {
        goal[kBrowAggressive] = strong * 0.8, goal[kBrowDown] = strong * 0.6;
      } else if (kind < 0.8) {
        goal[kBrowPouty] = strong, goal[kBrowDramatic] = strong * 0.5;
      } else {
        goal[kBrowUp] = strong * 0.7, goal[kBrowPouty] = strong * 0.4;
      }
      changes = ms + random(1300, 4500);
      // On a long note the eyes may close.
      const Sung& now = sung[next - 1];
      if (now.to - now.from > 900 && random(0, 1) < 0.4) shut_until = now.to;
    }
    if (next > 0 && ms > sung[next - 1].to + 700 && (next == sung.size() || sung[next].from - ms > 700)) {
      for (size_t l = kBrowDown; l < kLooks; ++l) goal[l] = std::min(goal[l], 45.0);
      changes = 0;
    }
    goal[kBlink] = ms < shut_until ? 235 : 0;
    for (size_t l = 0; l < kLooks; ++l) {
      value[l] += std::clamp(goal[l] - value[l], -20.0, l == kBlink ? 30.0 : 20.0);
      face[f][l] = uint8_t(std::lround(value[l]));
    }
  }
  // The blinks themselves, wherever the eyes are open.
  for (size_t blink = 40; blink < frames; blink += size_t(random(50, 165))) {
    static constexpr uint8_t kLids[] = {65, 172, 249, 227, 121, 20};
    for (size_t i = 0; i < std::size(kLids) && blink + i < frames; ++i) {
      uint8_t& lid = face[blink + i][kBlink];
      lid = std::max(lid, kLids[i]);
    }
  }
  return face;
}

void PutBig(Bytes& out, uint32_t v) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(v >> shift));
}
void PutText(Bytes& out, std::string_view s) {
  PutBig(out, uint32_t(s.size()));
  out.insert(out.end(), s.begin(), s.end());
}

// A CharLipSync of `weight(frame, pose)`.
Bytes File(const std::vector<std::string>& poses, size_t frames, const auto& weight) {
  Bytes out;
  PutBig(out, 0);  // the versions: this one's, then its base's
  PutBig(out, 2);
  PutText(out, "");
  out.push_back(0);
  PutBig(out, 0);
  PutBig(out, uint32_t(poses.size()));
  for (const std::string& pose : poses) PutText(out, pose);
  Bytes data;
  for (size_t f = 0; f < frames; ++f) {
    const size_t count = data.size();
    data.push_back(0);
    for (size_t v = 0; v < poses.size(); ++v) {
      const uint8_t now = weight(f, v), one = f > 0 ? weight(f - 1, v) : 0, two = f > 1 ? weight(f - 2, v) : 0;
      if (now == one && one == two) continue;  // as Harmonix's: told again in the frame after a change
      data.push_back(uint8_t(v));
      data.push_back(now);
      ++data[count];
    }
  }
  PutBig(out, uint32_t(frames));
  PutBig(out, uint32_t(data.size()));
  out.insert(out.end(), data.begin(), data.end());
  return out;
}

}  // namespace

Bytes LipSync(const std::vector<Sung>& all, double song_ms) {
  // What goes on on another note is the same syllable.
  std::vector<Sung> sung;
  for (const Sung& s : all) {
    if (s.text.starts_with('+') && !sung.empty()) {
      sung.back().to = std::max(sung.back().to, s.to);
      sung.back().pitch = std::max(sung.back().pitch, s.pitch);
    } else {
      sung.push_back(s);
    }
  }
  if (sung.empty() || !(song_ms > 0)) return {};

  constexpr double kComes = 0.8, kGoes = 0.9;
  const std::vector<Key> keys = Keys(sung);
  const size_t frames = size_t(std::min(song_ms, 3.6e6) / kFrame) + 1;
  const std::vector<std::array<uint8_t, kLooks>> looks = Looks(sung, frames);
  std::vector<std::array<uint8_t, kAll>> face(frames);
  size_t key = 0;
  for (size_t f = 0; f < frames; ++f) {
    const double ms = double(f) * kFrame;
    while (key + 1 < keys.size() && keys[key + 1].ms <= ms) ++key;
    Mouth mouth = keys[key].mouth;
    if (key + 1 < keys.size()) {
      const double part = std::max(0.0, (ms - keys[key].ms) / (keys[key + 1].ms - keys[key].ms));
      // The next pose comes before this one has gone.
      const auto ease = [](double x) { return float(x * x * (3 - 2 * x)); };
      const float comes = ease(std::min(1.0, part / kComes)), goes = ease(std::max(0.0, 1 - (1 - part) / kGoes));
      for (size_t v = 0; v < kMouths; ++v) {
        const float to = keys[key + 1].mouth[v];
        mouth[v] += (to - mouth[v]) * (to > mouth[v] ? comes : goes);
      }
    }
    for (size_t v = 0; v < kMouths; ++v) {
      face[f][v] = uint8_t(std::lround(255 * 0.8f * std::min(1.0f, mouth[v])));
      face[f][kMouths + v] = uint8_t(std::lround(255 * 0.2f * std::min(1.0f, mouth[v])));
    }
    std::copy(looks[f].begin(), looks[f].end(), face[f].begin() + ptrdiff_t(kEyes));
  }

  std::vector<std::string> poses;
  for (const char* form : {"_lo", "_hi"}) {
    for (const char* name : kNames) poses.push_back(std::string(name) + form);
  }
  poses.insert(poses.end(), std::begin(kLookNames), std::end(kLookNames));
  return File(poses, frames, [&](size_t f, size_t v) { return face[f][v]; });
}

Bytes LipSync(const std::vector<FaceKey>& keys, double song_ms) {
  std::map<std::string, std::vector<FaceKey>> by_pose;
  for (const FaceKey& key : keys) {
    if (by_pose.size() < 100 || by_pose.contains(key.pose)) by_pose[key.pose].push_back(key);  // a frame counts them in a byte
  }
  if (by_pose.empty() || !(song_ms > 0)) return {};
  const size_t frames = size_t(std::min(song_ms, 3.6e6) / kFrame) + 1;
  std::vector<std::string> poses;
  std::vector<Bytes> weights;
  for (const auto& [pose, own] : by_pose) {
    poses.push_back(pose);
    Bytes& row = weights.emplace_back(frames);
    size_t next = 0;  // the first key still to come
    for (size_t f = 0; f < frames; ++f) {
      const double ms = double(f) * kFrame;
      while (next < own.size() && own[next].ms <= ms) ++next;
      if (next == 0) continue;
      const FaceKey& last = own[next - 1];
      double weight = last.weight;
      if (next < own.size() && last.way != 'h') {
        double part = (ms - last.ms) / (own[next].ms - last.ms);
        if (last.way == 'e') part = part * part * (3 - 2 * part);
        weight += (own[next].weight - weight) * part;
      }
      row[f] = uint8_t(std::lround(weight));
    }
  }
  return File(poses, frames, [&](size_t f, size_t v) { return weights[v][f]; });
}

}  // namespace rb2::import
