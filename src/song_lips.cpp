// rb2 - a singer's lip sync (docs/song-import.md): the chart's own, at the end, or for songs without one from the lyrics.
//
// The game's faces know poses named by a word that has the sound (Bump: b, m, p; Oat: oh), each in a low and a high
// form. A CharLipSync tells for 30 frames a second the poses' weights, of a frame only those that changed. The sounds
// come from the syllables' spelling, by rules that fit romanized Japanese, English and Polish well enough for a mouth
// seen from the crowd; when each is made comes from the syllable's note.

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

enum Viseme : uint8_t { kBump, kCage, kChurch, kEat, kFave, kIf, kNew, kOat, kOx, kRoar, kSize, kThough, kTold, kWet, kMouths };
constexpr const char* kNames[] = {"Bump", "Cage", "Church", "Eat",  "Fave",   "If",   "New",
                                  "Oat",  "Ox",   "Roar",   "Size", "Though", "Told", "Wet"};
constexpr size_t kBlink = kMouths * 2, kBrows = kBlink + 1, kAll = kBlink + 2;  // the low forms, the high ones, the eyes

using Mouth = std::array<float, kMouths>;
constexpr double kFrame = 1000.0 / 30;

Mouth Pose(std::initializer_list<std::pair<Viseme, float>> parts) {
  Mouth m{};
  for (const auto& [viseme, weight] : parts) m[viseme] = weight;
  return m;
}
const Mouth kAh = Pose({{kOx, 0.95f}, {kEat, 0.25f}}), kEh = Pose({{kCage, 0.8f}, {kIf, 0.2f}}), kEe = Pose({{kEat, 0.9f}}),
            kOh = Pose({{kOat, 0.65f}, {kWet, 0.6f}}), kOo = Pose({{kWet, 0.95f}}), kUh = Pose({{kIf, 0.9f}});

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
      {"rz", kChurch},  {"th", kThough},  {"ph", kFave},   {"wh", kWet},    {"ck", kIf},     {"ng", kIf}};
  const auto add = [&](Viseme viseme, float weight) {
    const Mouth pose = Pose({{viseme, weight}});
    if (out.empty() || out.back() != pose) out.push_back(pose);
  };
  while (!s.empty()) {
    const auto two = std::find_if(std::begin(kPairs), std::end(kPairs), [&](const auto& p) { return s.starts_with(p.first); });
    if (two != std::end(kPairs)) {
      add(two->second, two->second == kIf ? 0.4f : 0.9f);
      s.remove_prefix(two->first.size());
      continue;
    }
    switch (s.front()) {
      case 'b': case 'm': case 'p': add(kBump, 1.0f); break;
      case 'f': case 'v': add(kFave, 0.9f); break;
      case 'w': add(kWet, 0.8f); break;
      case 's': case 'z': case 'c': case 'x': add(kSize, 0.85f); break;
      case 'j': add(kChurch, 0.8f); break;
      case 'd': case 'l': case 't': add(kTold, 0.9f); break;
      case 'n': add(kNew, 0.8f); break;
      case 'r': add(kRoar, 0.75f); break;
      case 'y': add(kEat, 0.6f); break;
      case 'g': case 'k': case 'q': add(kIf, 0.4f); break;
      default: break;  // h: the vowel's own
    }
    s.remove_prefix(1);
  }
  if (out.size() > 2) out.erase(out.begin() + 1, out.end() - 1);  // no mouth makes more of them in time
}

// The vowel's letters and what comes after them, `last` being the syllable's end.
std::vector<Mouth> Vowels(std::string_view v, std::string_view after, bool long_by_e) {
  if (v == "y") return {after.empty() ? kEe : kUh};
  static const std::pair<std::string_view, std::vector<Mouth>> kGroups[] = {
      {"ee", {kEe}},      {"ea", {kEe}},      {"ie", {kEe}},      {"ii", {kEe}},      {"oo", {kOo}},      {"uu", {kOo}},
      {"ai", {kAh, kEe}}, {"ay", {kAh, kEe}}, {"ei", {kEh, kEe}}, {"ey", {kEh, kEe}}, {"oi", {kOh, kEe}}, {"oy", {kOh, kEe}},
      {"ou", {kOh, kOo}}, {"ow", {kAh, kOo}}, {"au", {kAh, kOo}}, {"aw", {kAh}},      {"ue", {kOo}},      {"ew", {kOo}},
      {"oa", {kOh}},      {"ia", {kEe, kAh}}, {"io", {kEe, kOh}}, {"iu", {kEe, kOo}}, {"ae", {kAh, kEh}}, {"ao", {kAh, kOh}},
      {"ui", {kOo, kEe}}, {"oe", {kOh, kEh}}, {"ua", {kOo, kAh}}, {"uo", {kOo, kOh}}, {"eo", {kEh, kOh}}, {"eu", {kEh, kOo}}};
  if (v == "i" && after.starts_with("gh")) return {kAh, kEe};
  for (const auto& [letters, mouths] : kGroups) {
    if (v.starts_with(letters)) return mouths;
  }
  const bool closed = !after.empty() && !after.starts_with('n');
  switch (v.empty() ? ' ' : v.front()) {
    case 'a': return long_by_e ? std::vector<Mouth>{kEh, kEe} : std::vector<Mouth>{kAh};
    case 'e': return {kEh};
    case 'i': return long_by_e ? std::vector<Mouth>{kAh, kEe} : std::vector<Mouth>{closed ? kUh : kEe};
    case 'o': return {kOh};
    case 'u': return {closed && !long_by_e ? kUh : kOo};
    default: return {kUh};
  }
}

Sounds SoundsOf(std::string_view syllable) {
  static constexpr std::pair<std::string_view, std::string_view> kWords[] = {  // what the rules get wrong most often
      {"the", "tha"}, {"my", "mai"},   {"by", "bai"},   {"why", "wai"},  {"fly", "flai"}, {"cry", "krai"}, {"try", "trai"},
      {"sky", "skai"}, {"eye", "ai"},  {"bye", "bai"},  {"die", "dai"},  {"lie", "lai"},  {"tie", "tai"},  {"im", "aim"},
      {"love", "lav"}, {"come", "kam"}, {"some", "sam"}, {"one", "wan"}, {"done", "dan"}, {"two", "tuu"},  {"to", "tuu"},
      {"do", "duu"},   {"you", "yuu"}, {"who", "huu"},  {"through", "thruu"}, {"are", "ar"}, {"was", "waz"}, {"what", "wat"},
      {"of", "av"},    {"she", "shii"}, {"he", "hii"},  {"we", "wii"},   {"be", "bii"},   {"your", "yor"}, {"yeah", "yea"},
      {"know", "noo"}, {"day", "dei"}, {"way", "wei"},  {"say", "sei"},  {"they", "thei"}, {"have", "hav"}, {"give", "giv"},
      {"live", "liv"}, {"i", "ai"},    {"tion", "shan"}, {"ing", "ing"}, {"woah", "woa"}, {"whoa", "woa"}};
  std::string s = Plain(syllable);
  bool english = false;
  for (const auto& [word, sound] : kWords) {
    if (s != word) continue;
    // Japanese has these too, as parts of words: there a hyphen follows or the vowel is the letter's.
    english = !syllable.ends_with('-') || s.size() > 2;
    if (english) s = sound;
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
  const bool long_by_e = !english && after.size() == 2 && after[1] == 'e' && !Vowel(after[0]);  // make, time
  if (after.size() > 1 && after.ends_with('e')) after.remove_suffix(1);
  Consonants(text.substr(0, from), out.before);
  out.vowel = Vowels(vowel, after, long_by_e);
  if (after != "h") Consonants(after, out.after);
  return out;
}

struct Key {
  double ms;
  Mouth mouth;
};

// The mouth's keys for all syllables, in order; between two it changes evenly, slower at both ends.
std::vector<Key> Keys(const std::vector<Sung>& sung) {
  constexpr double kConsonant = 75, kOpen = 60, kClose = 130;
  std::vector<Key> keys{{0, {}}};
  const auto add = [&](double ms, const Mouth& mouth) { keys.push_back({std::max(ms, keys.back().ms + 1), mouth}); };
  for (size_t i = 0; i < sung.size(); ++i) {
    const Sung& now = sung[i];
    const double length = std::max(60.0, now.to - now.from);
    const Sounds sounds = SoundsOf(now.text);
    // The consonants before the vowel are over soon after the note starts.
    const double before = std::min(kConsonant, length * 0.4);
    double at = now.from + before * 0.4 - before * double(sounds.before.size());
    if (keys.back().ms < at - kOpen && !(i > 0 && now.from - sung[i - 1].to < kClose)) add(at - kOpen, {});
    for (const Mouth& mouth : sounds.before) add(at, mouth), at += before;
    const double end = now.from + length, after = std::min(kConsonant, length * 0.25);
    const double last = std::max(at, end - after * double(sounds.after.size()));
    const size_t count = sounds.vowel.size();
    for (size_t n = 0; n < count; ++n) {
      // The first of two sounds takes most of the time.
      const double start = n == 0 ? at + 20 : last - (last - at) * 0.3, stop = n + 1 < count ? last - (last - at) * 0.45 : last;
      add(start, sounds.vowel[n]);
      if (stop - start > 150) {
        Mouth held = sounds.vowel[n];
        for (float& weight : held) weight *= stop - start > 500 ? 0.75f : 0.9f;
        add(stop, held);
      }
    }
    at = last + after * 0.5;
    for (const Mouth& mouth : sounds.after) add(at, mouth), at += after;
    const bool goes_on = i + 1 < sung.size() && sung[i + 1].from - now.to < kClose;
    if (!goes_on) add(std::max(end, keys.back().ms) + kClose, {});
  }
  return keys;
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
  std::vector<int> pitches;
  for (const Sung& s : sung) {
    if (s.pitch > 0) pitches.push_back(s.pitch);
  }
  std::sort(pitches.begin(), pitches.end());
  const int high = pitches.empty() ? 1000 : pitches[pitches.size() / 2] + 5;

  const std::vector<Key> keys = Keys(sung);
  const size_t frames = size_t(std::min(song_ms, 3.6e6) / kFrame) + 1;
  using Frame = std::array<uint8_t, kAll>;
  std::vector<Frame> face(frames, Frame{});
  size_t key = 0, syllable = 0;
  float strong = 0, brows = 0;
  uint32_t random = uint32_t(sung.size()) * 2654435761u + uint32_t(sung[0].from);
  size_t blink = 45;
  for (size_t f = 0; f < frames; ++f) {
    const double ms = double(f) * kFrame;
    while (key + 1 < keys.size() && keys[key + 1].ms <= ms) ++key;
    while (syllable + 1 < sung.size() && sung[syllable + 1].from - 60 <= ms) ++syllable;
    const Sung& now = sung[syllable];
    const bool singing = ms >= now.from - 60 && ms <= now.to;
    // Loud, high notes open the mouth wider; the brows go with them and with long notes. Both move slowly.
    const auto approach = [](float& value, float to, float step) { value += std::clamp(to - value, -step, step); };
    approach(strong, singing && now.pitch >= high ? 1.0f : 0.0f, 0.2f);
    approach(brows, singing && (now.pitch >= high || now.to - now.from > 900) ? 1.0f : 0.0f, 0.08f);
    Mouth mouth = keys[key].mouth;
    if (key + 1 < keys.size()) {
      const double part = (ms - keys[key].ms) / (keys[key + 1].ms - keys[key].ms);
      const float x = float(part * part * (3 - 2 * part));
      for (size_t v = 0; v < kMouths; ++v) mouth[v] += (keys[key + 1].mouth[v] - mouth[v]) * x;
    }
    for (size_t v = 0; v < kMouths; ++v) {
      face[f][v] = uint8_t(std::lround(255 * mouth[v] * (1 - strong)));
      face[f][kMouths + v] = uint8_t(std::lround(255 * mouth[v] * strong));
    }
    face[f][kBrows] = uint8_t(std::lround(130 * brows));
    if (f == blink) {
      static constexpr uint8_t kLids[] = {110, 255, 255, 140, 40};
      for (size_t i = 0; i < std::size(kLids) && f + i < frames; ++i) face[f + i][kBlink] = kLids[i];
      random = random * 1664525u + 1013904223u;
      blink = f + 60 + (random >> 16) % 110;
    }
  }

  std::vector<std::string> poses;
  for (const char* form : {"_lo", "_hi"}) {
    for (const char* name : kNames) poses.push_back(std::string(name) + form);
  }
  poses.push_back("Blink");
  poses.push_back("Brow_up");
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
