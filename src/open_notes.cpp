// rb2 - open notes for guitar and bass: strummed with no fret held (docs/open-notes.md). Rock Band has none.
//
// In the chart: as Clone Hero and YARG write them in a .mid, notes 59, 71, 83 and 95 (one below green) of PART GUITAR and
// PART BASS, once the track has the text event [ENHANCED_OPENS]. Without it those notes mean what they do in Rock Band.
//
// In the game an open note is a green one with a mark, in the byte of a GameGem that the game leaves unused (+15): what does
// not know the mark (scores, autoplay, a controller's own button layout) has a green note. What knows it:
// - the parser (sub_82681A98 note on, sub_82682180 note off, sub_82682220 text) hands the note on as green, and the note's
//   list (sub_82675CE8) learns that it is open. In a chord the open note is left out;
// - IsHopo (sub_82674CD0): green after open, and open after green, are different notes;
// - the guitar's watcher (GuitarTrackWatcherImpl): a strum, a strum waiting for the right frets and a hammer-on ask for no
//   fret held; letting the last fret go is a pull-off to an open HOPO. A held open note does not end when a fret is pressed;
// - the look (GemRep): the drums' kick bar (gem_kick.wid, star_kick.wid, kick_miss.wid), which the guitar's highway has too
//   but in the drums' group, in the middle lane. A HOPO is the bar with silver front and back edges and the glow only
//   between them: a shape made here, given to the drums' yellow, star and missed gems, which a guitar's highway never
//   shows. A sustain is two tails in the bar's orange, along the highway's edges, where no lane's tail goes;
// - the hit: the highway bounces, by the effect the game has for the drums' kick (kick_drummer.trig: every instrument's
//   highway has one), or, with rb2_open_note_smashers, all five smashers show a hit.
//
// Tap notes (docs/tap-notes.md) share the parser's and the look's hooks. In the chart: note 104 of PART GUITAR and
// PART BASS over them, as Clone Hero writes them. A tap is a HOPO with a mark of its own:
// - it can be hammered whatever came before it, a missed note or an overstrum too (sub_8269BBF0), and a wrong fret does
//   not lock it;
// - its two ends are purple instead of silver: a second widget over the note, the drums' green gem (blue for the open
//   note's bar), which a guitar's highway never shows, with a shape and a material made here.
//
// Chords whose notes have lengths of their own, and notes held under others (docs/held-chords.md) share them too. A GameGem
// has one length for all its lanes, and the parser takes the first note's that ends. In a track with [NOTE_LENGTHS]:
// - the ends of a chord's notes wait for the last one, so that the gem has the longest length; each lane's is kept here;
// - a lane that starts at the very tick where it ended is held over from the chord before: no note, but a tail that goes on
//   beside this chord's. The gem's own lanes are the new ones only, so its heads, points, HOPO and autoplay are theirs;
// - a sustain shorter than a third of a beat is one too, so that a held note goes on from chord to chord;
// - each lane's tail has its own length and shape (sub_82A20D80, sub_82A24628), and its own points (sub_826268A8). A held
//   note's whole tail is drawn by the piece that is played, which stays until the next one is hit or missed (sub_82A20C30,
//   sub_82A0C560);
// - the frets of held lanes are left out when a strum, a waiting strum or a hammer-on asks for the right ones (Judged);
// - a fret let go ends its own note only (Release), as do a missed first note (sub_8268A920) and an overstrum; pressing one
//   ends none (sub_8268B000). The game's own sustain ends when no lane is left;
// - a held lane's smasher goes on burning when the next note is hit, without another hit's effect.

#include "open_notes.h"

#include "scripts.h"
#include "song_times.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_open_notes, true, "RB2",
                    "Open notes in the charts of guitar and bass ([ENHANCED_OPENS]), strummed with no fret held; false = "
                    "those notes are not read, as on the console");
REXCVAR_DEFINE_BOOL(rb2_tap_notes, true, "RB2",
                    "Tap notes in the charts of guitar and bass (note 104): no strum needed even after a miss, with purple "
                    "ends; false = those notes are not read, as on the console");
REXCVAR_DEFINE_BOOL(rb2_note_lengths, true, "RB2",
                    "Chords of guitar and bass whose notes have lengths of their own, where the chart says so "
                    "([NOTE_LENGTHS]); false = one length for a chord, the shortest, as on the console");
REXCVAR_DEFINE_BOOL(rb2_open_note_smashers, false, "RB2",
                    "Hitting an open note shows a hit on all five frets; false = the highway bounces, as on the drums' kick");

namespace {

constexpr uint32_t kGemSize = 16;     // GameGem: +0 the time, +4 the tick, +12 the mask of lanes, +13 flags, +15 unused
constexpr uint32_t kGemMask = 12;
constexpr uint32_t kGemFlags = 13;
constexpr uint32_t kGemMark = 15;
constexpr uint32_t kGemTick = 4, kGemTicks = 10;  // +10: 16 bits, its length
constexpr uint8_t kGemHopo = 0x80, kGemShort = 0x40;  // kGemShort: without a sustain
constexpr uint8_t kMarks = 0xA0;                      // +15 when marked: kMarks and which
constexpr uint8_t kMarkOpen = 1, kMarkTap = 2, kMarkLengths = 4, kMarkUneven = 8;  // 4: of a track with [NOTE_LENGTHS]
constexpr uint32_t kTapNote = 104;
constexpr uint32_t kOpenBit = 0x20;   // an open note's lane while two notes are compared
constexpr uint32_t kInfoMask = 4, kInfoTick = 16;  // MultiGemInfo
constexpr uint32_t kWatcherGems = 12, kWatcherFirstPlayable = 32, kWatcherActive = 36, kWatcherEnabled = 53;
constexpr uint32_t kWatcherSustained = 40, kWatcherOffset = 48;
constexpr uint32_t kWatcherCheating = 96, kWatcherFretsHeld = 144;
constexpr uint32_t kSongDb = 0x82B5B41C;
constexpr uint32_t kDirSlots = 596;   // TrackDir: the lanes' places, 8 bytes each (x, z)
constexpr uint32_t kMiddle = 2, kLastLane = 4, kOrange = 4;
constexpr float kEdgeOffset = 0.42f;  // from the outer lanes' middle, in lanes
constexpr uint32_t kRepLanes = 49;    // GemRep: the mask of its lanes, a tail each
constexpr uint32_t kRepFrom = 32, kRepTo = 36, kRepTails = 52;  // its time and its end (seconds), its tails
constexpr uint32_t kScoring = 0x82B5B69C;
constexpr int32_t kNoSustain = 60;    // a note this long (480 a beat) has no sustain
constexpr int kLanes = 5;
constexpr uint32_t kTailMesh = 4, kMeshX = 128;
constexpr uint32_t kTailState = 1256, kTailMissed = 1, kTailLetGo = 3;
constexpr uint32_t kManagerReps = 8, kManagerBurning = 40;  // the highway's gems, and a list of those that burn
constexpr uint32_t kRepHit = 44, kRepMissed = 45, kRepSize = 64;  // whether it is hit; the next gem's follows

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

float LoadFloat(const uint8_t* base, uint32_t address) {
  const uint32_t bits = Load32(base, address);
  float value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  Store32(base, address, bits);
}

std::string_view Text(const uint8_t* base, uint32_t text) {
  if (text == 0) return {};
  const char* chars = reinterpret_cast<const char*>(base + text);
  return std::string_view(chars, strnlen(chars, 64));
}

const uint8_t* GuestBase() {
  auto* kernel = rex::system::kernel_state();
  return kernel && kernel->memory() ? kernel->memory()->virtual_membase() : nullptr;
}

bool On() {
  static const bool on = REXCVAR_GET(rb2_open_notes);
  return on;
}

bool TapsOn() {
  static const bool on = REXCVAR_GET(rb2_tap_notes);
  return on;
}

bool LengthsOn() {
  static const bool on = REXCVAR_GET(rb2_note_lengths);
  return on;
}

bool Marked(const uint8_t* base, uint32_t gem, uint8_t mark) {
  return gem != 0 && (base[gem + kGemMark] & 0xF0) == kMarks && (base[gem + kGemMark] & mark);
}

bool Open(const uint8_t* base, uint32_t gem) { return Marked(base, gem, kMarkOpen) && base[gem + kGemMask] == 1; }
bool Tap(const uint8_t* base, uint32_t gem) { return Marked(base, gem, kMarkTap); }

uint32_t GemAddress(const uint8_t* base, uint32_t watcher, int32_t gem) {
  return Load32(base, Load32(base, watcher + kWatcherGems) + 8) + kGemSize * uint32_t(gem);
}

// --- The chart ---

struct Track {
  bool strings = false;  // PART GUITAR or PART BASS
  bool opens = false;    // it has said [ENHANCED_OPENS]
  std::array<std::set<int32_t>, 4> open, green;  // by difficulty, the ticks where one starts
  std::map<int32_t, int32_t> taps;  // where they start and end
  bool lengths = false;  // it has said [NOTE_LENGTHS]
  bool bass = false;
  struct Lane {
    int32_t start = -1, end = -1;  // of the note that is on, or whose chord's others are
    int32_t ended = -1;            // where the one before did, open ones left out
    int32_t origin = -1;           // where the note that is held over started
    bool over = false, open = false;
  };
  std::array<std::array<Lane, kLanes>, 4> lanes;  // by difficulty
  int count = 0, tap_count = 0, uneven_count = 0;

  bool Tapped(int32_t tick) const {
    auto at = taps.upper_bound(tick);
    return at != taps.begin() && tick < std::prev(at)->second;
  }
};
thread_local Track t_track;
thread_local int t_difficulty = -1;  // of the note that ends
thread_local bool t_open_info = false, t_tap_info = false;

// The difficulty of an open note, -1 for any other.
int OpenDifficulty(uint32_t note) { return note >= 59 && note <= 95 && note % 12 == 11 ? int(note - 59) / 12 : -1; }
int GreenDifficulty(uint32_t note) { return note >= 60 && note <= 96 && note % 12 == 0 ? int(note - 60) / 12 : -1; }

// Notes up to 10 ticks apart are one chord for the game.
bool Near(const std::set<int32_t>& ticks, int32_t tick) {
  const auto at = ticks.lower_bound(tick - 10);
  return at != ticks.end() && *at <= tick + 10;
}

// The lengths of a chord's notes, in ticks, 0 for a lane it does not have.
struct Lengths {
  std::array<int32_t, kLanes> ticks{};
  std::array<int32_t, kLanes> origin{};  // where each lane's note started, some chords before if it is held over
  uint8_t over = 0;                      // the lanes that are
  bool bass = false;
  int8_t level = 0;

  bool operator==(const Lengths&) const = default;
  int32_t Longest() const { return *std::max_element(ticks.begin(), ticks.end()); }
  // The lanes of the notes longer than `than`.
  uint8_t Lanes(int32_t than) const {
    uint8_t lanes = 0;
    for (int lane = 0; lane < kLanes; ++lane) lanes |= uint8_t((ticks[size_t(lane)] > than) << lane);
    return lanes;
  }
  uint8_t Sustained() const { return uint8_t(Lanes(kNoSustain) | over); }
};
thread_local const Lengths* t_lengths = nullptr;  // of the gem that is made

// The song's uneven chords by what their gem says: its tick, lanes and length.
using GemKey = std::tuple<uint32_t, uint8_t, uint16_t>;
std::mutex g_lengths_mutex;
std::map<GemKey, Lengths> g_lengths;

GemKey KeyOf(const uint8_t* base, uint32_t gem) {
  return {Load32(base, gem + kGemTick), base[gem + kGemMask], uint16_t(base[gem + kGemTicks] << 8 | base[gem + kGemTicks + 1])};
}

std::optional<Lengths> LengthsOf(const uint8_t* base, uint32_t gem) {
  if (!Marked(base, gem, kMarkUneven)) return std::nullopt;
  std::lock_guard lock(g_lengths_mutex);
  const auto at = g_lengths.find(KeyOf(base, gem));
  return at == g_lengths.end() ? std::nullopt : std::optional(at->second);
}

// Kept for a new gem; when another part or level has a chord there with the same lanes and end but other lengths, it is made
// a tick shorter than that.
void KeepLengths(uint8_t* base, uint32_t gem, const Lengths& lengths) {
  std::lock_guard lock(g_lengths_mutex);
  GemKey key = KeyOf(base, gem);
  uint16_t& ticks = std::get<2>(key);
  for (; ticks > 1; --ticks) {
    const auto [at, added] = g_lengths.try_emplace(key, lengths);
    if (added || at->second == lengths) break;
  }
  base[gem + kGemTicks] = uint8_t(ticks >> 8);
  base[gem + kGemTicks + 1] = uint8_t(ticks);
  base[gem + kGemMark] |= kMarkUneven;
}

float GemMs(const uint8_t* base, uint32_t gem) { return float(uint16_t(base[gem + 8] << 8 | base[gem + 9])); }

// A note that may go on under others: the part, the level, the lane and the tick where it started.
using NoteKey = std::tuple<bool, int, int, int32_t>;
std::map<NoteKey, float> g_ends;           // with g_lengths_mutex: when each ends, in milliseconds
constexpr float kDropNow = -1.0f, kDropMissed = 0.0f;
std::map<NoteKey, float> g_dropped;        // with g_lengths_mutex: those held no longer, before their end, and since when
                                           // as the highway shows it, in seconds (kDropNow until it has)
std::map<NoteKey, double> g_letting_go;    // the main thread's: let go, and dropped at that time unless pressed again

NoteKey NoteOf(const Lengths& lengths, int lane) { return {lengths.bass, lengths.level, lane, lengths.origin[size_t(lane)]}; }

uint8_t DroppedLanes(const Lengths& lengths) {
  std::lock_guard lock(g_lengths_mutex);
  uint8_t lanes = 0;
  if (g_dropped.empty()) return 0;
  for (int lane = 0; lane < kLanes; ++lane) {
    if (lengths.ticks[size_t(lane)] > 0 && g_dropped.contains(NoteOf(lengths, lane))) lanes |= uint8_t(1 << lane);
  }
  return lanes;
}

// --- The look ---

thread_local uint8_t t_burning = 0, t_not_burning = 0;  // while a hit is shown: held lanes, and ones without a sustain
thread_local int t_smasher = -1;

thread_local uint32_t t_hit_rep = 0;  // the GemRep of the gem whose hit is shown
thread_local bool t_open_look = false;
thread_local const char* t_tap_ends = nullptr;    // a tap's ends are placed: their widget
thread_local bool t_open_tails = false;       // its tails are made
thread_local uint8_t t_tail_lanes = 0;        // an uneven chord's lanes with a sustain, while its tails are made
thread_local bool t_own_shapes = false;       // the tails made have lengths of their own
thread_local float t_edge[2] = {0.0f, 0.0f};  // where they go: the highway's left and right edge

// While a call into the game's code runs.
struct Scope {
  bool& flag;
  bool before;
  Scope(bool& f, bool value) : flag(f), before(f) { flag = value; }
  ~Scope() { flag = before; }
};

// Whether a GemRep (+0 its templates, +4 the GameGem) shows an open note.
bool OpenRep(const uint8_t* base, uint32_t rep) {
  if (!On() || !Open(base, Load32(base, rep + 4))) return false;
  const uint32_t templates = Load32(base, rep), directory = templates ? Load32(base, templates) : 0;
  if (directory == 0) return false;
  const uint32_t slots = Load32(base, directory + kDirSlots);
  const float first = LoadFloat(base, slots), second = LoadFloat(base, slots + 8), last = LoadFloat(base, slots + 8 * kLastLane);
  t_edge[0] = first - kEdgeOffset * (second - first);
  t_edge[1] = last + kEdgeOffset * (second - first);
  return true;
}

}  // namespace

REX_EXTERN(__imp__sub_82681A98);
REX_EXTERN(__imp__sub_82682180);
REX_EXTERN(__imp__sub_82682220);
REX_EXTERN(__imp__sub_82675CE8);
REX_EXTERN(__imp__sub_82674CD0);
REX_EXTERN(__imp__sub_8267B140);
REX_EXTERN(__imp__sub_8268B000);
REX_EXTERN(__imp__sub_8269C1D8);
REX_EXTERN(__imp__sub_82A21458);
REX_EXTERN(__imp__sub_82A21500);
REX_EXTERN(__imp__sub_82A218E0);
REX_EXTERN(__imp__sub_82A23858);
REX_EXTERN(__imp__sub_82A24628);
REX_EXTERN(__imp__sub_822C6670);
REX_EXTERN(__imp__sub_82A21318);
REX_EXTERN(__imp__sub_82A208A8);
REX_EXTERN(__imp__sub_82A0C278);
REX_EXTERN(__imp__sub_8269BBF0);
REX_EXTERN(__imp__sub_82A20D80);
REX_EXTERN(__imp__sub_82A20F30);
REX_EXTERN(__imp__sub_82A20C30);
REX_EXTERN(__imp__sub_82A0C560);
REX_EXTERN(__imp__sub_82A215F0);
REX_EXTERN(sub_82A239D8);  // a tail (r3) burns
REX_EXTERN(sub_82A23A60);  // a tail (r3) is let go: dim
REX_EXTERN(__imp__sub_826268A8);
REX_EXTERN(sub_82A238E0);  // a tail (r3) from f1 to f2 of its length
REX_EXTERN(sub_822C2C20);  // how far ahead the highway's far end is, in seconds (r3 the track's directory)
REX_EXTERN(sub_822C2C40);  // seconds (f1) as a length on the highway (r3 the track's directory)
REX_EXTERN(sub_82609230);  // a sustain's points (r3 the scoring, r4 the track's type, r5 the ticks)
REX_EXTERN(sub_8264FFF0);  // DataArray::Execute (r3 the result's node, r4 the command)
REX_EXTERN(sub_8268B648);  // the watcher's gem closest to a time (f1), the next one if that is played
REX_EXTERN(__imp__sub_8268AD60);
REX_EXTERN(__imp__sub_8268A920);
REX_EXTERN(__imp__sub_8268B060);
REX_EXTERN(__imp__sub_8269C138);
REX_EXTERN(sub_8268B060);  // a sustain (r4 its gem) is dropped
REX_EXTERN(sub_8269C2B0);  // a hammer-on's attempt (f1 now, r5 the fret, r6 whether a wrong one locks the gem)
REX_EXTERN(sub_8269C4D0);  // GuitarTrackWatcherImpl::NonStrumSwing (r4 the fret, r5 whether a wrong one locks the gem)
REX_EXTERN(sub_825FAF10);  // SongDB: a track's GameGem (r3 the SongDB, r4 the track, r5 which)
REX_EXTERN(sub_822F2930);  // Symbol::Symbol(const char*)
REX_EXTERN(sub_82384768);  // the track directory's widget by its name (r3 the directory, r4 the name, r5 fail loudly)
REX_EXTERN(sub_82659340);  // ObjectDir::FindObject
REX_EXTERN(sub_821FD920);  // a reference (r3) is set to an object (r4)
REX_EXTERN(sub_821FEA58);  // the vertices' resize (r3 their array, r4 the count)
REX_EXTERN(sub_822F1B88);  // the vectors' allocator (r3 the size, r4 a name)
REX_EXTERN(sub_82647300);  // DxMesh::Sync (r3 the mesh, r4 what changed)
REX_EXTERN(sub_8263EE30);  // vector<D3DResource*>::push_back (r3 the vector, r4 the value's address)
REX_EXTERN(sub_82254930);  // RndGroup::AddObject (r3 the group, r4 the object, r5 before which one)

namespace {

// A call of the game's own function from a hook, on the stack below the caller's frame; the caller's registers kept.
template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0) {
  PPCContext saved = ctx;
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  function(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

uint32_t MakeSymbol(PPCContext& ctx, uint8_t* base, std::string_view name) {
  const uint32_t at = ctx.r1.u32 - 0x100;
  Store32(base, at, 0);
  std::memcpy(base + at + 8, name.data(), name.size());
  base[at + 8 + name.size()] = 0;
  Call(ctx, base, sub_822F2930, at, at + 8);
  return Load32(base, at);
}

constexpr uint32_t kWidgetMeshes = 52;       // as in pro_drums.cpp
constexpr uint32_t kMeshMaterial = 236;      // a reference: +8 the object
constexpr uint32_t kMeshOwner = 268;        // the mesh whose shape it draws
constexpr uint32_t kObjectName = 24;
constexpr uint32_t kMeshVerts = 216;
constexpr uint32_t kMeshFaces = 224;
constexpr uint32_t kMeshRepeatIndices = 332;
constexpr uint32_t kRenderer = 0x82B5BF58;
constexpr uint32_t kVertexSize = 80;
constexpr uint32_t kVectorName = 0x82036A98;
constexpr uint32_t kGroupObject = 320;

std::vector<uint32_t> Meshes(const uint8_t* base, uint32_t widget) {
  std::vector<uint32_t> meshes;
  for (uint32_t node = Load32(base, widget + kWidgetMeshes); node != 0 && meshes.size() < 8; node = Load32(base, node + 4)) {
    if (const uint32_t mesh = Load32(base, node)) meshes.push_back(mesh);
  }
  return meshes;
}

// An Object's name, by way of its class's virtual base.
std::string_view NameOf(const uint8_t* base, uint32_t mesh) {
  const uint32_t object = mesh + 4 + Load32(base, Load32(base, mesh + 4) + 4);
  return Text(base, Load32(base, object + kObjectName));
}

struct Vertex {
  float x, y, z, nx, ny, nz, u, v;
  float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
};
struct Shape {
  std::vector<Vertex> vertices;
  std::vector<uint16_t> indices;

  // A strip across the highway: at each x a front and a back vertex, which look up and towards the back.
  void Strip(const std::vector<std::pair<Vertex, Vertex>>& pairs) {
    const auto first = uint16_t(vertices.size());
    for (const auto& [front, back] : pairs) {
      vertices.push_back(front);
      vertices.push_back(back);
    }
    for (uint16_t i = 0; i + 1 < pairs.size(); ++i) {
      const auto a = uint16_t(first + 2 * i), b = uint16_t(a + 1), c = uint16_t(a + 2), d = uint16_t(a + 3);
      for (const uint16_t index : {a, c, d, a, d, b}) indices.push_back(index);
    }
  }
};

// Where the kick bar's meshes have their picture in the notes' texture: the bar from its left end to its right one and from
// front to back, and the metal of its ends (inner to outer edge, front to back; 0: none).
struct Picture {
  std::string_view mesh;
  float front, back, lift;  // the bar's reach along the highway, and its height
  float u0, u1, v0, v1;
  float metal_u0, metal_u1, metal_v0, metal_v1;
};
constexpr Picture kPictures[] = {
    {"prism_gem_kick.mesh", -1.0f, 2.83f, 0.0f, 0.706f, 0.545f, 0.192f, 0.156f, 0.712f, 0.749f, 0.046f, 0.193f},
    {"prism_gem_kick_glow.mesh", -0.85f, 2.79f, 0.01f, 0.962f, 0.780f, 0.144f, 0.107f, 0, 0, 0, 0},
    {"prism_gem_kick_style.mesh", -0.9f, 2.93f, 0.0f, 0.689f, 0.563f, 0.552f, 0.516f, 0.712f, 0.749f, 0.541f, 0.688f},
    {"prism_gem_kick_glow_style.mesh", -0.9f, 2.74f, 0.11f, 0.962f, 0.780f, 0.651f, 0.615f, 0, 0, 0, 0},
    {"prism_gem_kick_miss.mesh", -1.8f, 1.84f, 0.23f, 0.412f, 0.092f, 0.941f, 0.004f, 0.423f, 0.460f, 0.162f, 0.774f},
    {"prism_gem_kick_miss_glow.mesh", -0.94f, 2.57f, 0.10f, 0.461f, 0.300f, 0.157f, 0.092f, 0, 0, 0, 0},
};

// The silver of the hammer-on notes' ends in the notes' texture (the missed notes' has its own).
constexpr std::pair<float, float> kSilver = {0.623f, 0.607f};

// A HOPO's bar after the kick bar's own measures. The bar itself has silver bands along its front and back edge; its glow
// is half as deep, so that it does not color them.
Shape HopoShape(const Picture& p) {
  constexpr float kHalf = 9.8f, kEnd = 0.52f, kEdge = 0.08f, kBand = 0.24f;
  constexpr int kPieces = 6;
  const bool glow = p.metal_u0 == 0.0f;
  const float size = p.back - p.front;
  const auto height = [&](float x) { return p.lift - 0.05f - 0.0049f * x * x; };
  Shape shape;
  // From `from` to `to` of the bar's size, with `at` giving a vertex its place in the texture.
  const auto across = [&](float from, float to, float lift, float slope_front, float slope_back, auto&& at) {
    std::vector<std::pair<Vertex, Vertex>> strip;
    for (int i = 0; i <= kPieces; ++i) {
      const float t = float(i) / kPieces, x = kHalf * (2.0f * t - 1.0f), z = height(x) + lift;
      const auto front = at(t, 0.0f), back = at(t, 1.0f);
      strip.push_back({{x, p.front + size * from, z, 0, slope_front, 1, front.first, front.second},
                       {x, p.front + size * to, z, 0, slope_back, 1, back.first, back.second}});
    }
    shape.Strip(strip);
  };
  const float inset = glow ? 0.25f : 0.0f;
  across(inset, 1.0f - inset, 0, 0, 0,
         [&](float t, float v) { return std::pair{p.u0 + (p.u1 - p.u0) * t, p.v0 + (p.v1 - p.v0) * v}; });
  if (glow) return shape;

  const bool miss = p.mesh == "prism_gem_kick_miss.mesh";
  const auto silver = [&](float, float) {
    return miss ? std::pair{(p.metal_u0 + p.metal_u1) / 2, (p.metal_v0 + p.metal_v1) / 2} : kSilver;
  };
  across(0, kBand, 0.12f, -0.5f, 0, silver);
  across(1.0f - kBand, 1, 0.12f, 0, 0.5f, silver);
  for (const float side : {-1.0f, 1.0f}) {
    const float in = side * kHalf, out = side * (kHalf + kEnd), z = height(kHalf) + 0.18f;
    std::vector<std::pair<Vertex, Vertex>> cap = {
        {{in, p.front - kEdge, z, 0, -0.1f, 1, p.metal_u0, p.metal_v0}, {in, p.back + kEdge, z, 0, 0.1f, 1, p.metal_u0, p.metal_v1}},
        {{out, p.front, z - 0.2f, side * 0.9f, -0.1f, 0.5f, p.metal_u1, p.metal_v0},
         {out, p.back, z - 0.2f, side * 0.9f, 0.1f, 0.5f, p.metal_u1, p.metal_v1}}};
    if (side < 0) std::swap(cap[0], cap[1]);
    shape.Strip(cap);
  }
  return shape;
}

void WriteVertex(uint8_t* base, uint32_t at, const Vertex& v) {
  std::memset(base + at, 0, kVertexSize);
  const std::pair<uint32_t, float> values[] = {{0, v.x},   {4, v.y},   {8, v.z},   {16, v.nx}, {20, v.ny}, {24, v.nz},
                                               {32, v.r},  {36, v.g},  {40, v.b},  {44, v.a}, {48, v.u},  {52, v.v},
                                               {64, 1.0f}, {76, -1.0f}};
  for (const auto& [offset, value] : values) StoreFloat(base, at + offset, value);
  base[at + 59] = 1;  // the bones' indices, 0 to 3, as the vertices' constructor sets them
  base[at + 61] = 2;
  base[at + 63] = 3;
}

// As src/pro_drums.cpp shapes its cymbals.
void SetShape(PPCContext& ctx, uint8_t* base, uint32_t mesh, const Shape& shape) {
  const uint32_t count = uint32_t(shape.vertices.size()), size = uint32_t(shape.indices.size() * 2);
  Call(ctx, base, sub_821FEA58, mesh + kMeshVerts, count);
  const uint32_t verts = Load32(base, mesh + kMeshVerts);
  const uint32_t faces = Call(ctx, base, sub_822F1B88, size, kVectorName);
  if (verts == 0 || faces == 0 || Load32(base, mesh + kMeshVerts + 4) != count) {
    REXLOG_WARN("[open notes] no memory for a bar's shape");
    return;
  }
  for (uint32_t i = 0; i < count; ++i) WriteVertex(base, verts + kVertexSize * i, shape.vertices[i]);
  uint32_t at = faces;
  for (const uint16_t index : shape.indices) {
    base[at++] = uint8_t(index >> 8);
    base[at++] = uint8_t(index);
  }
  Store32(base, mesh + kMeshFaces, faces);
  Store32(base, mesh + kMeshFaces + 4, faces + size);
  Store32(base, mesh + kMeshFaces + 8, faces + size);
  if (const uint32_t indices = Load32(base, mesh + kMeshRepeatIndices)) {
    const uint32_t value = ctx.r1.u32 - 0x100;
    Store32(base, value, indices);
    Call(ctx, base, sub_8263EE30, kRenderer + 576, value);
    Store32(base, mesh + kMeshRepeatIndices, 0);
  }
  Call(ctx, base, sub_82647300, mesh, 0xBF);
}

struct Bar {
  const char* bar;
  const char* hopo;
};
constexpr Bar kBars[] = {
    {"gem_kick.wid", "drum_yellow.wid"}, {"star_kick.wid", "drum_star.wid"}, {"kick_miss.wid", "drum_miss.wid"}};

std::string_view BarFor(std::string_view look) {
  const bool hopo = look.ends_with("_hopo");
  if (hopo) look.remove_suffix(5);
  const Bar& bar = kBars[look == "star" || look == "unison" ? 1 : look == "miss" ? 2 : 0];
  return hopo ? bar.hopo : bar.bar;
}

// The purple of a tap's ends: `shine` 0 the dark, 1 the bright.
Vertex Purple(float x, float y, float z, float shine) {
  const auto mix = [&](float dark, float bright) { return dark + (bright - dark) * shine; };
  return {x, y, z, 0, 0, 1, 0, 0, mix(0.20f, 0.80f), mix(0.02f, 0.40f), mix(0.42f, 1.0f)};
}

// The outermost metal of a hammer-on note, a little larger than its own, which it covers: an arch along the highway, its
// outer edge rounded, and the end's face. Lit from above, dark where it begins.
Shape TapShape() {
  constexpr struct {
    float y, z, shine;
  } kArch[] = {{-1.26f, -0.12f, 0.10f}, {-1.23f, 0.20f, 0.18f}, {-1.17f, 0.43f, 0.35f}, {-0.94f, 0.78f, 0.95f},
               {-0.59f, 1.02f, 0.70f},  {-0.18f, 1.14f, 0.45f}, {0.23f, 1.14f, 0.38f},  {0.64f, 1.01f, 0.55f},
               {0.96f, 0.76f, 0.30f},   {1.12f, 0.42f, 0.15f},  {1.21f, -0.02f, 0.05f}};
  constexpr struct {
    float x, size, light;
  } kRings[] = {{1.41f, 1.0f, 0.3f}, {1.44f, 1.0f, 1.1f}, {1.60f, 0.95f, 1.0f}, {1.71f, 0.84f, 0.45f}, {1.72f, 0.0f, 0.2f}};
  constexpr size_t kAcross = std::size(kArch);
  constexpr float kFace = 0.3f;  // the height of the face's middle
  Shape shape;
  for (const float side : {-1.0f, 1.0f}) {
    const auto first = uint16_t(shape.vertices.size());
    for (const auto& ring : kRings) {
      for (const auto& point : kArch) {
        const float z = ring.size > 0 ? point.z * ring.size : kFace;
        shape.vertices.push_back(Purple(side * ring.x, point.y * ring.size, z, point.shine * ring.light));
      }
    }
    for (size_t ring = 0; ring + 1 < std::size(kRings); ++ring) {
      for (size_t i = 0; i + 1 < kAcross; ++i) {
        const auto a = uint16_t(first + ring * kAcross + i), b = uint16_t(a + 1), c = uint16_t(a + kAcross), d = uint16_t(c + 1);
        const std::array<uint16_t, 6> faces = side > 0 ? std::array<uint16_t, 6>{a, c, d, a, d, b}
                                                       : std::array<uint16_t, 6>{a, d, c, a, b, d};
        shape.indices.insert(shape.indices.end(), faces.begin(), faces.end());
      }
    }
  }
  return shape;
}

// The metal ends of an open hammer-on's bar in purple, just above them; its edges stay silver.
Shape OpenTapShape() {
  const Shape bar = HopoShape(kPictures[0]);
  constexpr size_t kEnds = 8;  // the last vertices are the ends', four each
  Shape shape;
  for (size_t i = 0; i < kEnds; i += 4) {
    std::array<Vertex, 4> end;
    for (size_t k = 0; k < end.size(); ++k) {
      const Vertex& v = bar.vertices[bar.vertices.size() - kEnds + i + k];
      end[k] = Purple(v.x, v.y, v.z + 0.06f, k % 2 == 0 ? 0.95f : 0.45f);
    }
    shape.Strip({{end[0], end[1]}, {end[2], end[3]}});
  }
  return shape;
}

constexpr const char* kTapEnds = "drum_green.wid";
constexpr const char* kOpenTapEnds = "drum_blue.wid";

double g_now = 0.0;  // the watchers' last poll (main thread)

int32_t GemCount(const uint8_t* base, uint32_t watcher) {
  const uint32_t list = Load32(base, watcher + kWatcherGems);
  return int32_t(Load32(base, list + 12) - Load32(base, list + 8)) / int32_t(kGemSize);
}

// The lanes held under a gem, whose frets it does not ask for: those held over, and, when its player is early, those held
// until where it starts.
uint8_t HeldUnder(const uint8_t* base, uint32_t watcher, uint32_t gem) {
  if (!Marked(base, gem, kMarkLengths)) return 0;
  uint8_t lanes = 0;
  if (const auto lengths = LengthsOf(base, gem)) lanes = lengths->over;
  if (gem > GemAddress(base, watcher, 0)) {
    if (const auto before = LengthsOf(base, gem - kGemSize)) {
      const int32_t from = int32_t(Load32(base, gem - kGemSize + kGemTick)), tick = int32_t(Load32(base, gem + kGemTick));
      for (int lane = 0; lane < kLanes; ++lane) {
        if ((before->over & 1 << lane) && from + before->ticks[size_t(lane)] + 10 >= tick) lanes |= uint8_t(1 << lane);
      }
    }
  }
  return uint8_t(lanes & ~base[gem + kGemMask]);
}

// Whether the frets held, those of notes under it left out, are a gem's; `lane` is what a hit is told: a single note's own.
bool Judged(const uint8_t* base, uint32_t watcher, uint32_t gem, int& lane) {
  const uint32_t frets = rb2::JudgedFrets(base, watcher, gem), mask = base[gem + kGemMask];
  if (frets == 0 || mask == 0) return false;
  if ((mask & (mask - 1)) != 0) return frets == mask;
  if (frets > 0x1F || frets >= mask * 2 || !(frets & mask)) return false;
  lane = std::countr_zero(mask);
  return true;
}

// The notes of a gem's `lanes` are held no longer. Only those matter that have a tail of their own or go on under others.
void Drop(const uint8_t* base, uint32_t watcher, int32_t gem, uint32_t lanes, float since = kDropNow) {
  if (gem < 0 || gem >= GemCount(base, watcher)) return;
  auto lengths = LengthsOf(base, GemAddress(base, watcher, gem));
  if (!lengths && gem + 1 < GemCount(base, watcher)) {
    lengths = LengthsOf(base, GemAddress(base, watcher, gem + 1));
    if (lengths) lanes &= lengths->over;
  }
  if (!lengths) return;
  std::lock_guard lock(g_lengths_mutex);
  for (int lane = 0; lane < kLanes; ++lane) {
    if ((lanes & 1 << lane) && lengths->ticks[size_t(lane)] > 0) g_dropped.try_emplace(NoteOf(*lengths, lane), since);
  }
}

// The gem whose notes are held now: the sustained one, or the last one by its time (it may have been missed).
int32_t CurrentGem(const uint8_t* base, uint32_t watcher) {
  if (const auto held = int32_t(Load32(base, watcher + kWatcherSustained)); held >= 0) return held;
  int32_t from = 0, to = GemCount(base, watcher);
  const double now = g_now + LoadFloat(base, watcher + kWatcherOffset);
  while (from < to) {
    const int32_t middle = (from + to) / 2;
    if (LoadFloat(base, GemAddress(base, watcher, middle)) <= now) {
      from = middle + 1;
    } else {
      to = middle;
    }
  }
  return from - 1;
}

// The lanes of an uneven gem whose notes last beyond now.
uint8_t Lasting(const uint8_t* base, uint32_t watcher, uint32_t gem, const Lengths& lengths) {
  const double at = g_now + LoadFloat(base, watcher + kWatcherOffset) - LoadFloat(base, gem);
  const double tick = double(uint16_t(base[gem + 8] << 8 | base[gem + 9])) / lengths.Longest();
  uint8_t lanes = 0;
  for (int lane = 0; lane < kLanes; ++lane) lanes |= uint8_t((lengths.ticks[size_t(lane)] * tick > at) << lane);
  return uint8_t(lanes & lengths.Sustained());
}

// A fret is let go: its note ends, at once or after the sustain's leniency.
void Release(const uint8_t* base, uint32_t watcher, int lane) {
  const int32_t gem = CurrentGem(base, watcher);
  if (gem < 0 || lane >= kLanes) return;
  const uint32_t address = GemAddress(base, watcher, gem);
  const auto lengths = LengthsOf(base, address);
  if (!lengths || !(Lasting(base, watcher, address, *lengths) & ~DroppedLanes(*lengths) & 1 << lane)) return;
  g_letting_go.try_emplace(NoteOf(*lengths, lane), g_now + rb2::SustainLeniency());
}

// A HOPO in the window over held notes is tried with the frets as they are: the game tries it only with the highest one.
void TryHammer(PPCContext& ctx, uint8_t* base, uint32_t watcher) {
  if (!base[watcher + kWatcherEnabled] || !base[watcher + kWatcherActive] || base[watcher + kWatcherCheating]) return;
  if (GemCount(base, watcher) == 0) return;
  ctx.r3.u64 = watcher;
  ctx.f1.f64 = g_now;
  sub_8268B648(ctx, base);
  const int32_t gem = ctx.r3.s32;
  if (gem < int32_t(Load32(base, watcher + kWatcherFirstPlayable)) || gem >= GemCount(base, watcher)) return;
  const uint32_t address = GemAddress(base, watcher, gem);
  int lane = 0;
  if (!(base[address + kGemFlags] & kGemHopo) || !HeldUnder(base, watcher, address)) return;
  if (!Judged(base, watcher, address, lane)) return;
  ctx.r3.u64 = watcher;
  ctx.f1.f64 = g_now;
  ctx.r5.u64 = uint64_t(lane);
  ctx.r6.u64 = 0;
  sub_8269C2B0(ctx, base);
}

}  // namespace

namespace rb2 {

bool OpenGem(const uint8_t* base, uint32_t gem) { return On() && Open(base, gem); }

uint32_t SustainFrets(const uint8_t* base, uint32_t gem) {
  if (OpenGem(base, gem)) return 0;
  return base[gem + kGemMask];
}

bool OwnSustain(const uint8_t* base, uint32_t gem) { return Marked(base, gem, kMarkUneven); }

uint32_t JudgedFrets(const uint8_t* base, uint32_t watcher, uint32_t gem) {
  return Load32(base, watcher + kWatcherFretsHeld) & ~uint32_t(HeldUnder(base, watcher, gem));
}

bool SkipSmasher(const uint8_t* base, uint32_t trigger) {
  if (t_smasher < 0 || !((t_burning | t_not_burning) & 1 << t_smasher)) return false;
  const bool burn = Text(base, trigger).find("burn") != std::string_view::npos;
  return (t_burning & 1 << t_smasher) ? !burn : burn;
}

void NoteSmasher(int lane) { t_smasher = lane; }

// $rb2_highway: a track's directory as the scripts' object, its virtual base (found as sub_82384768 does).
bool SetHighway(PPCContext& ctx, uint8_t* base, uint32_t directory) {
  static const uint32_t variable = scripts::Parse(ctx, base, "$rb2_highway");
  if (variable == 0) return false;
  const uint32_t node = Load32(base, Load32(base, variable));
  Store32(base, node, directory + Load32(base, Load32(base, directory + 4) + 4) + 4);
  Store32(base, node + 4, 4);
  return true;
}

// The highway owns the ends' material, and takes it along after the song.
void PrepareTapEnds(PPCContext& ctx, uint8_t* base, uint32_t directory, uint32_t group, uint32_t first) {
  static const uint32_t script =
      scripts::Parse(ctx, base,
                     "{with $rb2_highway {set $rb2_tap_mat {new Mat rb2_tap.mat}} "
                     "{$rb2_tap_mat set normal_map {$rb2_highway find prism_blue_norm.tex}} "
                     "{$rb2_tap_mat set blend 1} {$rb2_tap_mat set z_mode 1} "
                     "{$rb2_tap_mat set use_environ 0} {$rb2_tap_mat set prelit 1}}");
  const uint32_t name = MakeSymbol(ctx, base, "rb2_tap.mat");
  uint32_t material = Call(ctx, base, sub_82659340, directory, name);
  if (material == 0 && script != 0 && SetHighway(ctx, base, directory)) {
    Call(ctx, base, sub_8264FFF0, ctx.r1.u32 - 0x100, Load32(base, Load32(base, script)));
    material = Call(ctx, base, sub_82659340, directory, name);
  }
  if (material == 0) {
    REXLOG_WARN("[tap notes] no material for the ends");
    return;
  }
  for (const char* ends : {kTapEnds, kOpenTapEnds}) {
    const uint32_t symbol = MakeSymbol(ctx, base, ends);
    if (const uint32_t object = Call(ctx, base, sub_82659340, directory, symbol)) {
      Call(ctx, base, sub_82254930, group - kGroupObject, object, first);
    }
    const uint32_t widget = Call(ctx, base, sub_82384768, directory, symbol, 1);
    if (widget == 0) continue;
    bool shown = true;  // the first mesh has the shape, the others nothing
    for (const uint32_t mesh : Meshes(base, widget)) {
      Shape shape;
      if (shown) {
        shape = ends == kTapEnds ? TapShape() : OpenTapShape();
        Call(ctx, base, sub_821FD920, mesh + kMeshMaterial, material);
      } else {
        shape.vertices.push_back({0, 0, 0, 0, 0, 1, 0, 0});
        shape.indices = {0, 0, 0};
      }
      const uint32_t owner = Load32(base, mesh + kMeshOwner);
      SetShape(ctx, base, owner ? owner : mesh, shape);
      shown = false;
    }
  }
}

void NoteOpenNotesPoll(double now) {
  if (now < g_now - 100.0) {  // the song starts again, or goes back
    std::lock_guard lock(g_lengths_mutex);
    g_dropped.clear();
    g_letting_go.clear();
  }
  g_now = now;
}

void DropHeldNotes(const uint8_t* base, uint32_t watcher) {
  Drop(base, watcher, CurrentGem(base, watcher), 0x1F);
}

void PollHeldNotes(PPCContext& ctx, uint8_t* base, uint32_t watcher) {
  if (base[watcher + kWatcherCheating]) return;
  const int32_t gem = CurrentGem(base, watcher);
  if (gem < 0 || gem >= GemCount(base, watcher)) return;
  const uint32_t address = GemAddress(base, watcher, gem);
  const auto lengths = LengthsOf(base, address);
  if (!lengths) return;
  for (int lane = 0; lane < kLanes; ++lane) {
    const auto at = g_letting_go.find(NoteOf(*lengths, lane));
    if (at == g_letting_go.end()) continue;
    if (Load32(base, watcher + kWatcherFretsHeld) & 1u << lane) {
      g_letting_go.erase(at);
    } else if (g_now >= at->second) {
      g_letting_go.erase(at);
      Drop(base, watcher, gem, 1u << lane);
    }
  }
  const uint8_t dropped = DroppedLanes(*lengths), lasting = Lasting(base, watcher, address, *lengths);
  if (int32_t(Load32(base, watcher + kWatcherSustained)) != gem || !(dropped & lasting) || (lasting & ~dropped)) return;
  Call(ctx, base, sub_8268B060, watcher, uint32_t(gem));
}

void PrepareOpenNotes(PPCContext& ctx, uint8_t* base, uint32_t templates) {
  const uint32_t directory = Load32(base, templates), info = Load32(base, templates + 4);
  if ((!On() && !TapsOn()) || directory == 0 || info == 0) return;
  const std::string_view instrument = Text(base, Load32(base, info + 4));
  if (instrument != "guitar" && instrument != "bass") return;
  const auto object = [&](std::string_view name) {
    return Call(ctx, base, sub_82659340, directory, MakeSymbol(ctx, base, name));
  };
  const uint32_t group = object("guitar_gems.grp"), first = object("gem_green.wid");
  if (group == 0) {
    REXLOG_WARN("[open notes] the highway has no guitar_gems.grp");
    return;
  }
  if (TapsOn()) PrepareTapEnds(ctx, base, directory, group, first);
  if (!On()) return;
  for (const Bar& bar : kBars) {
    for (const char* name : {bar.bar, bar.hopo}) {
      if (const uint32_t widget = object(name)) Call(ctx, base, sub_82254930, group - kGroupObject, widget, first);
    }
    const uint32_t from = Call(ctx, base, sub_82384768, directory, MakeSymbol(ctx, base, bar.bar), 1);
    const uint32_t to = Call(ctx, base, sub_82384768, directory, MakeSymbol(ctx, base, bar.hopo), 1);
    if (from == 0 || to == 0) continue;
    const std::vector<uint32_t> source = Meshes(base, from), target = Meshes(base, to);
    if (source.size() != target.size()) {
      REXLOG_WARN("[open notes] {} has {} meshes, {} has {}", bar.bar, source.size(), bar.hopo, target.size());
    }
    for (size_t i = 0; i < std::min(source.size(), target.size()); ++i) {
      const uint32_t material = Load32(base, source[i] + kMeshMaterial + 8);
      if (material == 0) continue;
      const std::string_view name = NameOf(base, source[i]);
      const auto picture = std::find_if(std::begin(kPictures), std::end(kPictures), [&](auto& p) { return p.mesh == name; });
      if (picture == std::end(kPictures)) {
        REXLOG_WARN("[open notes] {} is not known", name);
        continue;
      }
      Call(ctx, base, sub_821FD920, target[i] + kMeshMaterial, material);
      const uint32_t owner = Load32(base, target[i] + kMeshOwner);
      SetShape(ctx, base, owner ? owner : target[i], HopoShape(*picture));
    }
  }
}

void PlaceTapEnds(PPCContext& ctx, uint8_t* base) {
  const uint32_t rep = ctx.r3.u32, templates = Load32(base, rep), info = templates ? Load32(base, templates + 4) : 0;
  if (!TapsOn() || info == 0 || !Tap(base, Load32(base, rep + 4)) || Text(base, ctx.r4.u32).starts_with("miss")) return;
  const PPCContext before = ctx;
  const bool open = OpenRep(base, rep);
  if (open) ctx.r5.u64 = kMiddle;
  t_tap_ends = open ? kOpenTapEnds : kTapEnds;
  __imp__sub_82A21318(ctx, base);
  t_tap_ends = nullptr;
  ctx = before;
}

bool PlaceOpenGem(PPCContext& ctx, uint8_t* base) {
  if (!OpenRep(base, ctx.r3.u32)) return false;
  Scope look(t_open_look, true);
  ctx.r5.u64 = kMiddle;
  __imp__sub_82A21318(ctx, base);
  return true;
}

bool OpenGemWidget(PPCContext& ctx, uint8_t* base) {
  if (t_tap_ends) {
    const uint32_t symbol = MakeSymbol(ctx, base, t_tap_ends);
    Store32(base, ctx.r4.u32, symbol);
    ctx.r3.u64 = 1;
    return true;
  }
  if (!t_open_look) return false;
  const uint32_t symbol = MakeSymbol(ctx, base, BarFor(Text(base, ctx.r6.u32)));
  Store32(base, ctx.r4.u32, symbol);
  ctx.r3.u64 = 1;
  return true;
}

// The highway bounces: the drums' effect for a kick, in the track's own directory.
bool Bounce(PPCContext& ctx, uint8_t* base) {
  static const uint32_t script = scripts::Parse(ctx, base, "{{$rb2_highway find kick_drummer.trig} trigger}");
  const uint32_t templates = t_hit_rep ? Load32(base, t_hit_rep) : 0, directory = templates ? Load32(base, templates) : 0;
  if (script == 0 || directory == 0) return false;
  if (Call(ctx, base, sub_82659340, directory, MakeSymbol(ctx, base, "kick_drummer.trig")) == 0) return false;
  if (!SetHighway(ctx, base, directory)) return false;
  Call(ctx, base, sub_8264FFF0, ctx.r1.u32 - 0x100, Load32(base, Load32(base, script)));
  return true;
}

bool ShowOpenHit(PPCContext& ctx, uint8_t* base) {
  const uint32_t info = Load32(base, ctx.r3.u32 + 20), db = Load32(base, kSongDb);
  if (info == 0 || db == 0) return false;
  const uint32_t gem = Call(ctx, base, sub_825FAF10, db, Load32(base, info + 12), ctx.r5.u32);
  if (const std::optional<Lengths> lengths = LengthsOf(base, gem)) {
    const uint8_t mask = base[gem + kGemMask], held = uint8_t(lengths->over & ~DroppedLanes(*lengths));
    t_burning = held;
    t_not_burning = uint8_t(mask & ~lengths->Sustained());
    base[gem + kGemMask] = mask | held;
    __imp__sub_82A208A8(ctx, base);
    base[gem + kGemMask] = mask;
    t_burning = t_not_burning = 0;
    return true;
  }
  if (!Open(base, gem)) return false;
  base[gem + kGemMask] = !REXCVAR_GET(rb2_open_note_smashers) && Bounce(ctx, base) ? 0 : 0x1F;
  __imp__sub_82A208A8(ctx, base);
  base[gem + kGemMask] = 1;
  return true;
}

}  // namespace rb2

// GemManager: a gem is hit (r5 which).
REX_HOOK_RAW(sub_82A0C278) {
  const uint32_t before = std::exchange(t_hit_rep, Load32(base, ctx.r3.u32 + kManagerReps) + kRepSize * ctx.r5.u32);
  __imp__sub_82A0C278(ctx, base);
  t_hit_rep = before;
}

// --- The chart ---

// SongParser: a text event (r4 the tick, r5 the text, r6 its type: 3 = the track's name).
REX_HOOK_RAW(sub_82682220) {
  if (ctx.r6.u8 != 3) rb2::NoteSongText(ctx.r4.s32, Text(base, ctx.r5.u32));
  if (On() || TapsOn() || LengthsOn()) {
    std::string_view text = Text(base, ctx.r5.u32);
    if (ctx.r6.u8 == 3) {
      if (t_track.count) REXLOG_INFO("[open notes] {} read", t_track.count);
      if (t_track.tap_count) REXLOG_INFO("[tap notes] {} read", t_track.tap_count);
      if (t_track.uneven_count) REXLOG_INFO("[note lengths] {} uneven chords read", t_track.uneven_count);
      t_track = {};
      t_track.bass = text == "PART BASS";
      t_track.strings = text == "PART GUITAR" || t_track.bass;
      if (t_track.strings) {
        std::lock_guard lock(g_lengths_mutex);
        std::erase_if(g_lengths, [](const auto& entry) { return entry.second.bass == t_track.bass; });
        std::erase_if(g_ends, [](const auto& entry) { return std::get<0>(entry.first) == t_track.bass; });
      }
    } else if (text == "[NOTE_LENGTHS]") {
      t_track.lengths = t_track.strings && LengthsOn();
      return;
    } else if (!On()) {
    } else if (text == "[ENHANCED_OPENS]" || text == "ENHANCED_OPENS") {
      t_track.opens = t_track.strings;
      return;
    }
  }
  __imp__sub_82682220(ctx, base);
}

// The lane of a note (an open one's is green's), in a track whose notes have lengths of their own.
Track::Lane* LaneOf(uint32_t note) {
  if (!t_track.lengths || note < 60 || note >= 108 || note % 12 >= kLanes) return nullptr;
  return &t_track.lanes[(note - 60) / 12][note % 12];
}

// SongParser: a note starts (r4 the tick, r5 the note).
REX_HOOK_RAW(sub_82681A98) {
  if (t_track.strings && TapsOn() && ctx.r5.u8 == kTapNote) {
    t_track.taps[ctx.r4.s32] = INT32_MAX;
    return;
  }
  bool open = false;
  if (t_track.opens) {
    const uint32_t note = ctx.r5.u8;
    if (const int difficulty = OpenDifficulty(note); difficulty >= 0) {
      open = true;
      t_track.open[size_t(difficulty)].insert(ctx.r4.s32);
      ctx.r5.u64 = note + 1;
    } else if (const int green = GreenDifficulty(note); green >= 0) {
      t_track.green[size_t(green)].insert(ctx.r4.s32);
    }
  }
  if (Track::Lane* lane = LaneOf(ctx.r5.u8)) {
    lane->open = open;
    lane->over = !open && lane->ended == ctx.r4.s32;
    if (!lane->over) lane->origin = ctx.r4.s32;
    lane->start = ctx.r4.s32;
    lane->end = -1;
    if (lane->over) return;  // no note for the game
  }
  __imp__sub_82681A98(ctx, base);
}

// SongParser: a note ends, and its gem (a chord's with its first note) is made.
REX_HOOK_RAW(sub_82682180) {
  t_difficulty = -1;
  if (t_track.strings && TapsOn() && ctx.r5.u8 == kTapNote) {
    if (!t_track.taps.empty()) t_track.taps.rbegin()->second = ctx.r4.s32;
    return;
  }
  if (t_track.opens || t_track.lengths || !t_track.taps.empty()) {
    uint32_t note = ctx.r5.u8;
    if (t_track.opens && OpenDifficulty(note) >= 0) ctx.r5.u64 = ++note;
    if (note >= 60 && note < 108) t_difficulty = int(note - 60) / 12;
  }
  Lengths lengths;
  if (Track::Lane* lane = LaneOf(ctx.r5.u8); lane && lane->start >= 0) {
    auto& lanes = t_track.lanes[size_t(t_difficulty)];
    lane->end = ctx.r4.s32;
    if (std::any_of(lanes.begin(), lanes.end(), [](const Track::Lane& l) { return l.start >= 0 && l.end < 0; })) {
      t_difficulty = -1;
      return;  // the chord's gem is made as its last note ends
    }
    int first = -1;  // a new note, whose end the game is told
    for (size_t i = 0; i < lanes.size(); ++i) {
      Track::Lane& each = lanes[i];
      if (each.start < 0) continue;
      lengths.ticks[i] = each.end - each.start;
      lengths.origin[i] = each.origin;
      if (each.over) {
        lengths.over |= uint8_t(1 << i);
      } else if (first < 0) {
        first = int(i);
      }
      each.ended = each.open ? -1 : each.end;
      each.start = each.end = -1;
    }
    if (first < 0) {
      t_difficulty = -1;
      return;
    }
    ctx.r5.u64 = uint64_t(60 + t_difficulty * 12 + first);
    lengths.bass = t_track.bass;
    lengths.level = int8_t(t_difficulty);
    t_lengths = &lengths;
  }
  __imp__sub_82682180(ctx, base);
  t_lengths = nullptr;
  t_difficulty = -1;
}

// A difficulty's notes: one more (r3 the list, r4 what was read of it).
REX_HOOK_RAW(sub_82675CE8) {
  bool open = false;
  if (t_track.opens && t_difficulty >= 0) {
    const uint32_t info = ctx.r4.u32, mask = Load32(base, info + kInfoMask);
    const int32_t tick = int32_t(Load32(base, info + kInfoTick));
    const size_t difficulty = size_t(t_difficulty);
    if ((mask & 1) && Near(t_track.open[difficulty], tick) && !Near(t_track.green[difficulty], tick)) {
      if (mask == 1) {
        open = true;
        ++t_track.count;
      } else {
        Store32(base, info + kInfoMask, mask & ~1u);
      }
    }
  }
  const bool tap = t_difficulty >= 0 && t_track.Tapped(int32_t(Load32(base, ctx.r4.u32 + kInfoTick)));
  t_track.tap_count += tap;
  Scope scope(t_open_info, open), tapped(t_tap_info, tap);
  __imp__sub_82675CE8(ctx, base);
}

// GameGem from what was read of it (r3 the gem).
REX_HOOK_RAW(sub_8267B140) {
  const uint32_t gem = ctx.r3.u32;
  __imp__sub_8267B140(ctx, base);
  const uint8_t marks = uint8_t((t_open_info ? kMarkOpen : 0) | (t_tap_info ? kMarkTap : 0) | (t_lengths ? kMarkLengths : 0));
  base[gem + kGemMark] = marks ? kMarks | marks : 0;
  if (t_tap_info) base[gem + kGemFlags] |= kGemHopo;
  if (!t_lengths || (t_lengths->Longest() <= kNoSustain && !t_lengths->over)) return;
  base[gem + kGemFlags] &= uint8_t(~kGemShort);
  if ((t_lengths->Lanes(0) & ~t_lengths->over) == base[gem + kGemMask] &&
      (t_lengths->over || t_lengths->Lanes(t_lengths->Longest() - 1) != base[gem + kGemMask])) {
    KeepLengths(base, gem, *t_lengths);
    std::lock_guard lock(g_lengths_mutex);
    for (int lane = 0; lane < kLanes; ++lane) {
      const float ms = GemMs(base, gem) * float(t_lengths->ticks[size_t(lane)]) / float(t_lengths->Longest());
      if (t_lengths->over & 1 << lane) g_ends[NoteOf(*t_lengths, lane)] = LoadFloat(base, gem) + ms;
    }
    ++t_track.uneven_count;
  }
}

// IsHopo: r3 the list so far, r4 the next note.
REX_HOOK_RAW(sub_82674CD0) {
  const uint32_t list = ctx.r3.u32, info = ctx.r4.u32;
  const uint32_t begin = Load32(base, list + 8), end = Load32(base, list + 12);
  const uint32_t last = end > begin ? end - kGemSize : 0;
  const bool open = t_open_info, after_open = Open(base, last);
  const uint32_t mask = Load32(base, info + kInfoMask);
  if (open) Store32(base, info + kInfoMask, kOpenBit);
  if (after_open) base[last + kGemMask] = kOpenBit;
  __imp__sub_82674CD0(ctx, base);
  if (open) Store32(base, info + kInfoMask, mask);
  if (after_open) base[last + kGemMask] = 1;
}

// --- The judging (GuitarTrackWatcherImpl) ---

// 0x8269BF40 (a strum in a single note's window): r11 the note's lane, r25 the highest fret held (-1: none), r26 a strum
// (0: a fret that strums, which plays an open note as green), r28 the note, r31 the watcher.
void RB2OpenStrumHook(PPCRegister& r11, PPCRegister& r25, PPCRegister& r26, PPCRegister& r28, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (!base || r26.u32 == 0) return;
  if (HeldUnder(base, r31.u32, r28.u32)) {
    if (int lane = 0; Judged(base, r31.u32, r28.u32, lane)) r25.u64 = uint64_t(lane);
    return;
  }
  if (!rb2::OpenGem(base, r28.u32)) return;
  if (Load32(base, r31.u32 + kWatcherFretsHeld) == 0) {
    r11.u64 = r25.u64 = 0;
  } else {
    r11.u64 = 8;  // no fret's
  }
}

// 0x8269BF90 (a strum in a chord's window): r10 the frets held, r28 the chord.
void RB2HeldStrumHook(PPCRegister& r10, PPCRegister& r28, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (base && HeldUnder(base, r31.u32, r28.u32)) r10.u64 = rb2::JudgedFrets(base, r31.u32, r28.u32);
}

// 0x8269BAC0 (a strum waits for the right frets, and they changed): r11 = 0 when they are right; r28 the fret, r30 the note.
void RB2OpenWaitingHook(PPCRegister& r11, PPCRegister& r28, PPCRegister& r30, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (!base) return;
  if (HeldUnder(base, r31.u32, r30.u32)) {
    if (int lane = 0; Judged(base, r31.u32, r30.u32, lane)) r11.u64 = 0;
    return;
  }
  if (!rb2::OpenGem(base, r30.u32)) return;
  const uint32_t held = Load32(base, r31.u32 + kWatcherFretsHeld);
  r11.u64 = held;
  if (held == 0) r28.u64 = 0;
}

// 0x8269BB24 (they are not right: r10 = the held ones that are the note's, r11 the held ones; different = a miss): while
// frets are let go one by one the strum goes on waiting for an open note.
void RB2OpenStillWaitingHook(PPCRegister& r10, PPCRegister& r11, PPCRegister& r28, PPCRegister& r30, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (base) r11.u64 = r11.u32 & ~uint32_t(HeldUnder(base, r31.u32, r30.u32));
  if (base && r28.s32 == -1 && rb2::OpenGem(base, r30.u32)) r10.u64 = r11.u64;
}

// 0x8269C3EC (a hammer-on's attempt): r11 whether the frets are right, r26 the fret, r27 the note.
void RB2OpenHammerHook(PPCRegister& r11, PPCRegister& r26, PPCRegister& r27, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (base && HeldUnder(base, r31.u32, r27.u32)) {
    int lane = r26.s32;
    r11.u64 = Judged(base, r31.u32, r27.u32, lane);
    r26.u64 = uint64_t(int64_t(lane));
    return;
  }
  if (!base || !On()) return;
  const bool none = Load32(base, r31.u32 + kWatcherFretsHeld) == 0;
  if (Open(base, r27.u32)) {
    r11.u64 = none;
  } else if (none) {
    r11.u64 = 0;
  }
}

// 0x8269C498 (a wrong fret, r26, locks the HOPO): true for an open note, whose frets are still to be let go, for a tap, and
// for the fret of a note held under it.
bool RB2OpenLockHook(PPCRegister& r26, PPCRegister& r27, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (!base) return false;
  if (rb2::OpenGem(base, r27.u32) || Tap(base, r27.u32)) return true;
  return r26.u32 < 8 && (HeldUnder(base, r31.u32, r27.u32) & 1u << r26.u32);
}

// Whether a gem (r4) can be hammered now: a HOPO right after a gem that was hit, with no overstrum since. A tap always.
REX_HOOK_RAW(sub_8269BBF0) {
  if (Tap(base, GemAddress(base, ctx.r3.u32, ctx.r4.s32))) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_8269BBF0(ctx, base);
}

// The held note that a fret pressed (r4) ends, or -1: never an open one, one of uneven notes, or one that goes on under the
// next notes.
REX_HOOK_RAW(sub_8268B000) {
  const uint32_t watcher = ctx.r3.u32;
  __imp__sub_8268B000(ctx, base);
  const int32_t held = ctx.r3.s32;
  if (held < 0) return;
  const uint32_t gem = GemAddress(base, watcher, held);
  bool stays = rb2::OpenGem(base, gem) || rb2::OwnSustain(base, gem);
  if (!stays && Marked(base, gem, kMarkLengths) && held + 1 < GemCount(base, watcher)) {
    const auto next = LengthsOf(base, gem + kGemSize);
    stays = next && (next->over & base[gem + kGemMask]);
  }
  if (stays) ctx.r3.s64 = -1;
}

// A sustain is dropped (r4 its gem): so are its notes whose frets are not held.
REX_HOOK_RAW(sub_8268B060) {
  const uint32_t watcher = ctx.r3.u32;
  if (!base[watcher + kWatcherCheating]) {
    Drop(base, watcher, ctx.r4.s32, 0x1F & ~Load32(base, watcher + kWatcherFretsHeld));
  }
  __imp__sub_8268B060(ctx, base);
}

// A gem is missed (r5): its notes are not held under the next ones.
REX_HOOK_RAW(sub_8268A920) {
  const uint32_t watcher = ctx.r3.u32;
  const int32_t gem = ctx.r5.s32;
  if (gem >= 0 && gem < GemCount(base, watcher)) {
    Drop(base, watcher, gem, base[GemAddress(base, watcher, gem) + kGemMask], kDropMissed);
  }
  __imp__sub_8268A920(ctx, base);
}

// A gem is hit (r5): the notes held under it go on if their frets are held.
REX_HOOK_RAW(sub_8268AD60) {
  const uint32_t watcher = ctx.r3.u32;
  if (!base[watcher + kWatcherCheating]) {
    if (const auto lengths = LengthsOf(base, GemAddress(base, watcher, ctx.r5.s32))) {
      uint32_t lanes = lengths->over & ~Load32(base, watcher + kWatcherFretsHeld);
      for (int lane = 0; lane < kLanes; ++lane) {
        if (g_letting_go.contains(NoteOf(*lengths, lane))) lanes &= ~(1u << lane);
      }
      if (lanes) Drop(base, watcher, ctx.r5.s32, lanes);
    }
  }
  __imp__sub_8268AD60(ctx, base);
}

// FretButtonDown (r4 the fret).
REX_HOOK_RAW(sub_8269C138) {
  const uint32_t watcher = ctx.r3.u32;
  __imp__sub_8269C138(ctx, base);
  TryHammer(ctx, base, watcher);
}

// FretButtonUp (r4 the fret): with the last one let go, an open HOPO in the window is pulled off.
REX_HOOK_RAW(sub_8269C1D8) {
  const uint32_t watcher = ctx.r3.u32;
  if (!base[watcher + kWatcherCheating]) Release(base, watcher, ctx.r4.s32);
  __imp__sub_8269C1D8(ctx, base);
  TryHammer(ctx, base, watcher);
  if (!On() || Load32(base, watcher + kWatcherFretsHeld) != 0 || !base[watcher + kWatcherEnabled] ||
      !base[watcher + kWatcherActive] || base[watcher + kWatcherCheating]) {
    return;
  }
  const uint32_t list = Load32(base, watcher + kWatcherGems);
  if (Load32(base, list + 12) == Load32(base, list + 8)) return;
  ctx.r3.u64 = watcher;
  ctx.f1.f64 = g_now;
  sub_8268B648(ctx, base);
  const int32_t gem = ctx.r3.s32;
  if (gem < int32_t(Load32(base, watcher + kWatcherFirstPlayable))) return;
  const uint32_t address = GemAddress(base, watcher, gem);
  if (!Open(base, address) || !(base[address + kGemFlags] & kGemHopo)) return;
  ctx.r3.u64 = watcher;
  ctx.r4.u64 = 0;
  ctx.r5.u64 = 0;
  sub_8269C4D0(ctx, base);
}

// --- The look ---

// GemRep: its widgets removed (r3 the gem), found by their lane.
REX_HOOK_RAW(sub_82A21458) {
  Scope look(t_open_look, OpenRep(base, ctx.r3.u32));
  __imp__sub_82A21458(ctx, base);
}

// TrackWidget: the one at a time and a lane (r5) removed.
REX_HOOK_RAW(sub_822C6670) {
  if (t_open_look) ctx.r5.u64 = kMiddle;
  __imp__sub_822C6670(ctx, base);
}

// GemRep: its look set (r3 the gem), the sustain's too. As it comes onto the highway its head is placed here, and then a
// tail is made for each of its lanes: for an open note, of the two outer ones.
REX_HOOK_RAW(sub_82A21500) {
  const uint32_t rep = ctx.r3.u32;
  Scope look(t_open_look, OpenRep(base, rep));
  __imp__sub_82A21500(ctx, base);
  if (t_open_look && t_open_tails) base[rep + kRepLanes] = 1 | 1 << kLastLane;
  if (t_tail_lanes) base[rep + kRepLanes] = t_tail_lanes;
}

// The notes of a rep's gem that go on under the next one, which lies behind it in the song's list.
uint8_t GoingOn(const uint8_t* base, uint32_t gem) {
  if (!Marked(base, gem, kMarkLengths)) return 0;
  const auto next = LengthsOf(base, gem + kGemSize);
  return next ? next->over : 0;
}

bool OwnTails(const uint8_t* base, uint32_t gem) {
  if (const auto lengths = LengthsOf(base, gem); lengths && lengths->over) return true;
  return GoingOn(base, gem) != 0;
}

thread_local float t_far_now = 1e9f;  // the time at the highway's far end, while a rep is polled
thread_local float t_now = -1.0f;      // and the time
thread_local bool t_tails_placed = false;

// Whether a rep's gem is hit or missed: from then on its piece of a held note shows, not the one before.
bool Reached(const uint8_t* base, uint32_t rep) { return base[rep + kRepHit] || base[rep + kRepMissed]; }

// Whether a rep's tail stays beyond its own end, until the next gem is hit or missed.
bool Waiting(const uint8_t* base, uint32_t rep) {
  const uint32_t gem = Load32(base, rep + 4);
  const uint8_t going_on = GoingOn(base, gem);
  return going_on && !Reached(base, rep + kRepSize);
}

// The same, for a note that is still held.
bool WaitingHeld(const uint8_t* base, uint32_t rep) {
  const uint32_t gem = Load32(base, rep + 4);
  return Waiting(base, rep) && (GoingOn(base, gem) & ~DroppedLanes(*LengthsOf(base, gem + kGemSize)));
}

constexpr float kLongestWait = 0.3f;  // seconds; the game's window for a hit is shorter

// GemRep (r3): whether it ends after a time (f1). If not, it goes away.
REX_HOOK_RAW(sub_82A20C30) {
  const uint32_t rep = ctx.r3.u32;
  const double time = ctx.f1.f64;
  __imp__sub_82A20C30(ctx, base);
  if (ctx.r3.u32 & 0xFF || !Waiting(base, rep)) return;
  ctx.r3.u64 = rep;
  ctx.f1.f64 = time - kLongestWait * 1000.0;
  __imp__sub_82A20C30(ctx, base);
}

// The highway's gems (r3) whose sustains burn: those past their end stop.
REX_HOOK_RAW(sub_82A0C560) {
  const uint32_t manager = ctx.r3.u32, head = manager + kManagerBurning;
  std::vector<std::pair<uint32_t, uint32_t>> ends;
  for (uint32_t node = Load32(base, head); node != head && ends.size() < 64; node = Load32(base, node)) {
    const uint32_t rep = Load32(base, manager + kManagerReps) + Load32(base, node + 12) * kRepSize;
    if (!WaitingHeld(base, rep)) continue;
    ends.emplace_back(rep + kRepTo, Load32(base, rep + kRepTo));
    Store32(base, rep + kRepTo, std::bit_cast<uint32_t>(LoadFloat(base, rep + kRepTo) + kLongestWait));
  }
  __imp__sub_82A0C560(ctx, base);
  for (const auto& [address, end] : ends) Store32(base, address, end);
}

// GemRep missed (r3): the notes held under it burn on.
REX_HOOK_RAW(sub_82A215F0) {
  const uint32_t rep = ctx.r3.u32;
  __imp__sub_82A215F0(ctx, base);
  const auto lengths = LengthsOf(base, Load32(base, rep + 4));
  if (!lengths) return;
  const uint8_t held = uint8_t(lengths->over & ~DroppedLanes(*lengths)), lanes = lengths->Sustained();
  uint32_t tail = Load32(base, rep + kRepTails);
  const uint32_t end = Load32(base, rep + kRepTails + 4);
  for (int lane = 0; lane < kLanes && tail < end; ++lane) {
    if (!(lanes & 1 << lane)) continue;
    if (held & 1 << lane) {
      ctx.r3.u64 = Load32(base, tail);
      sub_82A239D8(ctx, base);
    }
    tail += 4;
  }
}

// GemRep: its tails (r3 the gem) from f1 to f2, lengths on the highway from its head: each to its own end. A note held under
// others has one tail to where it ends, whatever is played over it: the piece that is played now has all of it, the others
// nothing. A note that is dropped goes dim, as the game's own do, and leaves the smashers behind from where it was let go:
// a piece that is over keeps its own part of it.
REX_HOOK_RAW(sub_82A20D80) {
  const uint32_t rep = ctx.r3.u32, gem = Load32(base, rep + 4);
  t_tails_placed = true;
  const std::optional<Lengths> lengths = LengthsOf(base, gem);
  const uint8_t going_on = GoingOn(base, gem);
  if (!lengths && !going_on) {
    __imp__sub_82A20D80(ctx, base);
    return;
  }
  const PPCContext before = ctx;
  const float start = LoadFloat(base, rep + kRepFrom), whole = LoadFloat(base, rep + kRepTo) - start;
  uint32_t tail = Load32(base, rep + kRepTails);
  const uint32_t end = Load32(base, rep + kRepTails + 4);
  const uint8_t lanes = lengths ? lengths->Sustained() : base[gem + kGemMask];
  std::array<float, kLanes> seconds{}, let_go{};  // where each ends, and where it was let go, from the head
  const std::optional<Lengths> next = going_on ? LengthsOf(base, gem + kGemSize) : std::nullopt;
  const uint8_t dropped = uint8_t((lengths ? DroppedLanes(*lengths) : 0) | (next ? DroppedLanes(*next) & going_on : 0));
  uint8_t none = lengths && !Reached(base, rep) ? lengths->over : 0;
  const bool over = next && Reached(base, rep + kRepSize);
  if (over) none |= uint8_t(going_on & ~dropped);
  {
    std::lock_guard lock(g_lengths_mutex);
    for (int lane = 0; lane < kLanes; ++lane) {
      const uint8_t bit = uint8_t(1 << lane);
      float& to = seconds[size_t(lane)];
      to = lengths ? whole * float(lengths->ticks[size_t(lane)]) / float(lengths->Longest()) : whole;
      if (!(lanes & bit)) continue;
      const bool goes_on = next && (going_on & bit);
      if (goes_on && !over) {
        if (const auto at = g_ends.find(NoteOf(*next, lane)); at != g_ends.end()) to = at->second * 0.001f - start;
      }
      if (!(dropped & bit)) continue;
      const auto at = g_dropped.find(NoteOf(goes_on ? *next : *lengths, lane));
      if (at == g_dropped.end()) continue;
      if (at->second == kDropNow && t_now >= 0) at->second = t_now;
      let_go[size_t(lane)] = std::max(0.0f, at->second - start);
    }
  }
  ctx.r1.u64 = before.r1.u32 - 0x100;
  Store32(base, ctx.r1.u32, before.r1.u32);
  for (int lane = 0; lane < kLanes && tail < end; ++lane) {
    if (!(lanes & 1 << lane)) continue;
    ctx.r3.u64 = Load32(base, Load32(base, rep));
    ctx.f1.f64 = std::max(0.0f, std::min(seconds[size_t(lane)], t_far_now - start));
    sub_822C2C40(ctx, base);
    const double to = ctx.f1.f64;
    ctx.r3.u64 = Load32(base, tail);
    double from = before.f1.f64;
    if (dropped & 1 << lane) {
      if (const uint32_t state = Load32(base, ctx.r3.u32 + kTailState); state != kTailMissed && state != kTailLetGo) {
        sub_82A23A60(ctx, base);
      }
      ctx.r3.u64 = Load32(base, Load32(base, rep));
      ctx.f1.f64 = let_go[size_t(lane)];
      sub_822C2C40(ctx, base);
      from = ctx.f1.f64;
      ctx.r3.u64 = Load32(base, tail);
    }
    ctx.f1.f64 = std::min(from, to);
    ctx.f2.f64 = (none & 1 << lane) ? ctx.f1.f64 : to;
    sub_82A238E0(ctx, base);
    tail += 4;
  }
  ctx = before;
}

// GemRep's poll (r3, on the highway; f1 the time in milliseconds). The game moves the tails of the notes that have come to the
// smashers; those of held notes change before that too.
REX_HOOK_RAW(sub_82A20F30) {
  const uint32_t rep = ctx.r3.u32, gem = Load32(base, rep + 4);
  if (!OwnTails(base, gem)) {
    __imp__sub_82A20F30(ctx, base);
    return;
  }
  const PPCContext before = ctx;
  ctx.r3.u64 = Load32(base, Load32(base, rep));
  sub_822C2C20(ctx, base);
  t_now = float(before.f1.f64 * 0.001);
  t_far_now = float(ctx.f1.f64) + t_now;
  ctx = before;
  t_tails_placed = false;
  __imp__sub_82A20F30(ctx, base);
  if (!t_tails_placed) {
    ctx.r3.u64 = Load32(base, Load32(base, rep));
    ctx.f1.f64 = LoadFloat(base, rep + kRepTo) - LoadFloat(base, rep + kRepFrom);
    sub_822C2C40(ctx, base);
    ctx.r3.u64 = rep;
    ctx.f2.f64 = ctx.f1.f64;
    ctx.f1.f64 = 0.0;
    sub_82A20D80(ctx, base);
  }
  t_far_now = 1e9f;
  t_now = -1.0f;
}

// A sustain's points (+16 of r3, for all its notes; r4 the track's type, r6 the gem): each note's by its own length.
REX_HOOK_RAW(sub_826268A8) {
  const uint32_t type = ctx.r4.u32, gem = ctx.r6.u32;
  __imp__sub_826268A8(ctx, base);
  const std::optional<Lengths> lengths = LengthsOf(base, gem);
  if (!lengths) return;
  uint32_t points = 0;
  const uint32_t lanes = lengths->Sustained() & ~DroppedLanes(*lengths);
  for (int lane = 0; lane < kLanes; ++lane) {
    const int32_t ticks = lengths->ticks[size_t(lane)];
    if (lanes & 1 << lane) points += Call(ctx, base, sub_82609230, Load32(base, kScoring), type, uint32_t(ticks));
  }
  Store32(base, ctx.r3.u32 + 16, points);
}

// A tail (r3) moved to its lane's place (f1): an open note's stay at their edges.
REX_HOOK_RAW(sub_82A23858) {
  const uint32_t mesh = Load32(base, ctx.r3.u32 + kTailMesh);
  if (t_open_look && mesh != 0) ctx.f1.f64 = LoadFloat(base, mesh + kMeshX);
  __imp__sub_82A23858(ctx, base);
}

// A tail (r3) made for a lane (r4, its color) at a place across the highway (f1). Until the hit it has the shape of the
// chord's first tail (on the stack), if there is one: not where each has its own length.
REX_HOOK_RAW(sub_82A24628) {
  if (t_own_shapes) Store32(base, ctx.r1.u32 + 84, 0);
  if (t_open_look) {
    ctx.f1.f64 = t_edge[ctx.r4.u32 == 0 ? 0 : 1];
    ctx.r4.u64 = kOrange;
  }
  __imp__sub_82A24628(ctx, base);
}

// GemRep: it comes onto the highway, with its sustain (r3 the gem).
REX_HOOK_RAW(sub_82A218E0) {
  const uint32_t rep = ctx.r3.u32;
  const bool open = OpenRep(base, rep);
  const uint32_t gem = Load32(base, rep + 4);
  const std::optional<Lengths> lengths = LengthsOf(base, gem);
  Scope look(t_open_look, open), tails(t_open_tails, open);
  t_tail_lanes = lengths ? lengths->Sustained() : 0;
  Scope shapes(t_own_shapes, lengths || GoingOn(base, gem));
  __imp__sub_82A218E0(ctx, base);
  t_tail_lanes = 0;
  if (open) base[rep + kRepLanes] = 1;
  if (lengths) base[rep + kRepLanes] = base[gem + kGemMask];
}
