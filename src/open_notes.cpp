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
//   but in the drums' group, in the middle lane; a HOPO is the same bar, translucent: the drums' yellow, star and missed
//   gems, which a guitar's highway never shows, get the bar's shape and a copy of its material; a sustain is two tails in the bar's orange, along the highway's edges, where no
//   lane's tail goes;
// - the hit: all five smashers.

#include "open_notes.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_open_notes, true, "RB2",
                    "Open notes in the charts of guitar and bass ([ENHANCED_OPENS]), strummed with no fret held; false = "
                    "those notes are not read, as on the console");

namespace {

constexpr uint32_t kGemSize = 16;     // GameGem: +0 the time, +4 the tick, +12 the mask of lanes, +13 flags, +15 unused
constexpr uint32_t kGemMask = 12;
constexpr uint32_t kGemFlags = 13;
constexpr uint32_t kGemMark = 15;
constexpr uint8_t kGemHopo = 0x80;
constexpr uint8_t kOpenMark = 0xA5;
constexpr uint32_t kOpenBit = 0x20;   // an open note's lane while two notes are compared
constexpr uint32_t kInfoMask = 4, kInfoTick = 16;  // MultiGemInfo
constexpr uint32_t kWatcherGems = 12, kWatcherFirstPlayable = 32, kWatcherActive = 36, kWatcherEnabled = 53;
constexpr uint32_t kWatcherCheating = 96, kWatcherFretsHeld = 144;
constexpr uint32_t kSongDb = 0x82B5B41C;
constexpr uint32_t kDirSlots = 596;   // TrackDir: the lanes' places, 8 bytes each (x, z)
constexpr uint32_t kMiddle = 2, kLastLane = 4, kOrange = 4;
constexpr float kEdgeOffset = 0.42f;  // from the outer lanes' middle, in lanes
constexpr uint32_t kRepLanes = 49;    // GemRep: the mask of its lanes, a tail each
constexpr uint32_t kTailMesh = 4, kMeshX = 128;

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

bool Open(const uint8_t* base, uint32_t gem) {
  return gem != 0 && base[gem + kGemMark] == kOpenMark && base[gem + kGemMask] == 1;
}

uint32_t GemAddress(const uint8_t* base, uint32_t watcher, int32_t gem) {
  return Load32(base, Load32(base, watcher + kWatcherGems) + 8) + kGemSize * uint32_t(gem);
}

// --- The chart ---

struct Track {
  bool strings = false;  // PART GUITAR or PART BASS
  bool opens = false;    // it has said [ENHANCED_OPENS]
  std::array<std::set<int32_t>, 4> open, green;  // by difficulty, the ticks where one starts
  int count = 0;
};
thread_local Track t_track;
thread_local int t_difficulty = -1;  // of the note that ends
thread_local bool t_open_info = false;

// The difficulty of an open note, -1 for any other.
int OpenDifficulty(uint32_t note) { return note >= 59 && note <= 95 && note % 12 == 11 ? int(note - 59) / 12 : -1; }
int GreenDifficulty(uint32_t note) { return note >= 60 && note <= 96 && note % 12 == 0 ? int(note - 60) / 12 : -1; }

// Notes up to 10 ticks apart are one chord for the game.
bool Near(const std::set<int32_t>& ticks, int32_t tick) {
  const auto at = ticks.lower_bound(tick - 10);
  return at != ticks.end() && *at <= tick + 10;
}

// --- The look ---

thread_local bool t_open_look = false;
thread_local bool t_open_tails = false;       // its tails are made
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
REX_EXTERN(sub_8268B648);  // the watcher's gem closest to a time (f1), the next one if that is played
REX_EXTERN(sub_8269C4D0);  // GuitarTrackWatcherImpl::NonStrumSwing (r4 the fret, r5 whether a wrong one locks the gem)
REX_EXTERN(sub_825FAF10);  // SongDB: a track's GameGem (r3 the SongDB, r4 the track, r5 which)
REX_EXTERN(sub_822F2930);  // Symbol::Symbol(const char*)
REX_EXTERN(sub_82384768);  // the track directory's widget by its name (r3 the directory, r4 the name, r5 fail loudly)
REX_EXTERN(sub_82659340);  // ObjectDir::FindObject
REX_EXTERN(sub_821FD920);  // a reference (r3) is set to an object (r4)
REX_EXTERN(sub_821FE988);  // RndMesh::SetGeomOwner (r3 the mesh, r4 the one whose shape it is to draw)
REX_EXTERN(sub_822F1B68);  // operator new
REX_EXTERN(sub_8264FFF0);  // DataArray::Execute (r3 the result's node, r4 the command)
REX_EXTERN(sub_8266D420);  // DataReadString: r3 a script's text -> its DataArray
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
constexpr uint32_t kGroupObject = 320;

std::vector<uint32_t> Meshes(const uint8_t* base, uint32_t widget) {
  std::vector<uint32_t> meshes;
  for (uint32_t node = Load32(base, widget + kWidgetMeshes); node != 0 && meshes.size() < 8; node = Load32(base, node + 4)) {
    if (const uint32_t mesh = Load32(base, node)) meshes.push_back(mesh);
  }
  return meshes;
}

// Runs a script on the highway's objects, which it names as they are. The scripts are few and kept for good.
void Run(PPCContext& ctx, uint8_t* base, uint32_t directory, const std::string& text) {
  static std::map<std::string, uint32_t> scripts;
  const auto parse = [&](const std::string& source) {
    uint32_t& script = scripts[source];
    if (script == 0) {
      const uint32_t at = Call(ctx, base, sub_822F1B68, uint32_t(source.size() + 1));
      if (at == 0) return 0u;
      std::memcpy(base + at, source.c_str(), source.size() + 1);
      script = Call(ctx, base, sub_8266D420, at);
    }
    return script;
  };
  const uint32_t variable = parse("$rb2_open_dir"), script = parse("{with $rb2_open_dir " + text + "}");
  if (variable == 0 || script == 0) return;
  // The variable: the highway as an object, its virtual base (as src/pro_drums.cpp).
  const uint32_t node = Load32(base, Load32(base, variable));
  Store32(base, node, directory + Load32(base, Load32(base, directory + 4) + 4) + 4);
  Store32(base, node + 4, 4);
  Call(ctx, base, sub_8264FFF0, ctx.r1.u32 - 0x100, Load32(base, Load32(base, script)));
}

struct Bar {
  const char* bar;
  const char* hopo;
  const char* alpha;  // the HOPO's; with Overdrive a white bar at 0.5 looks like a beat's line
};
constexpr Bar kBars[] = {{"gem_kick.wid", "drum_yellow.wid", "0.5"},
                         {"star_kick.wid", "drum_star.wid", "0.7"},
                         {"kick_miss.wid", "drum_miss.wid", "0.5"}};

std::string_view BarFor(std::string_view look) {
  const bool hopo = look.ends_with("_hopo");
  if (hopo) look.remove_suffix(5);
  const Bar& bar = kBars[look == "star" || look == "unison" ? 1 : look == "miss" ? 2 : 0];
  return hopo ? bar.hopo : bar.bar;
}

double g_now = 0.0;  // the watchers' last poll (main thread)

}  // namespace

namespace rb2 {

bool OpenGem(const uint8_t* base, uint32_t gem) { return On() && Open(base, gem); }

void NoteOpenNotesPoll(double now) { g_now = now; }

void PrepareOpenNotes(PPCContext& ctx, uint8_t* base, uint32_t templates) {
  const uint32_t directory = Load32(base, templates), info = Load32(base, templates + 4);
  if (!On() || directory == 0 || info == 0) return;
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
      const std::string look(Text(base, Load32(base, material + kObjectName))), clear = std::string("rb2_open_") + bar.alpha + "_" + look;
      if (object(clear) == 0) {
        Run(ctx, base, directory, "{set $rb2_open_mat {new Mat " + clear + "}} {$rb2_open_mat copy " + look +
                                      " 0} {$rb2_open_mat set blend 3} {$rb2_open_mat set alpha " + bar.alpha + "}");
      }
      const uint32_t own = object(clear), shape = Load32(base, source[i] + kMeshOwner);
      if (own == 0) REXLOG_WARN("[open notes] no translucent {}", look);
      Call(ctx, base, sub_821FD920, target[i] + kMeshMaterial, own ? own : material);
      Call(ctx, base, sub_821FE988, target[i], shape ? shape : source[i]);
    }
  }
}

bool PlaceOpenGem(PPCContext& ctx, uint8_t* base) {
  if (!OpenRep(base, ctx.r3.u32)) return false;
  Scope look(t_open_look, true);
  ctx.r5.u64 = kMiddle;
  __imp__sub_82A21318(ctx, base);
  return true;
}

bool OpenGemWidget(PPCContext& ctx, uint8_t* base) {
  if (!t_open_look) return false;
  const uint32_t symbol = MakeSymbol(ctx, base, BarFor(Text(base, ctx.r6.u32)));
  Store32(base, ctx.r4.u32, symbol);
  ctx.r3.u64 = 1;
  return true;
}

bool ShowOpenHit(PPCContext& ctx, uint8_t* base) {
  const uint32_t info = Load32(base, ctx.r3.u32 + 20), db = Load32(base, kSongDb);
  if (!On() || info == 0 || db == 0) return false;
  const uint32_t gem = Call(ctx, base, sub_825FAF10, db, Load32(base, info + 12), ctx.r5.u32);
  if (!Open(base, gem)) return false;
  base[gem + kGemMask] = 0x1F;
  __imp__sub_82A208A8(ctx, base);
  base[gem + kGemMask] = 1;
  return true;
}

}  // namespace rb2

// --- The chart ---

// SongParser: a text event (r4 the tick, r5 the text, r6 its type: 3 = the track's name).
REX_HOOK_RAW(sub_82682220) {
  if (On()) {
    std::string_view text = Text(base, ctx.r5.u32);
    if (ctx.r6.u8 == 3) {
      if (t_track.count) REXLOG_INFO("[open notes] {} read", t_track.count);
      t_track = {};
      t_track.strings = text == "PART GUITAR" || text == "PART BASS";
    } else if (text == "[ENHANCED_OPENS]" || text == "ENHANCED_OPENS") {
      t_track.opens = t_track.strings;
      return;
    }
  }
  __imp__sub_82682220(ctx, base);
}

// SongParser: a note starts (r4 the tick, r5 the note).
REX_HOOK_RAW(sub_82681A98) {
  if (t_track.opens) {
    const uint32_t note = ctx.r5.u8;
    if (const int difficulty = OpenDifficulty(note); difficulty >= 0) {
      t_track.open[size_t(difficulty)].insert(ctx.r4.s32);
      ctx.r5.u64 = note + 1;
    } else if (const int green = GreenDifficulty(note); green >= 0) {
      t_track.green[size_t(green)].insert(ctx.r4.s32);
    }
  }
  __imp__sub_82681A98(ctx, base);
}

// SongParser: a note ends, and its gem (a chord's with its first note) is made.
REX_HOOK_RAW(sub_82682180) {
  t_difficulty = -1;
  if (t_track.opens) {
    uint32_t note = ctx.r5.u8;
    if (OpenDifficulty(note) >= 0) ctx.r5.u64 = ++note;
    if (note >= 60 && note < 108) t_difficulty = int(note - 60) / 12;
  }
  __imp__sub_82682180(ctx, base);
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
  Scope scope(t_open_info, open);
  __imp__sub_82675CE8(ctx, base);
}

// GameGem from what was read of it (r3 the gem).
REX_HOOK_RAW(sub_8267B140) {
  const uint32_t gem = ctx.r3.u32;
  __imp__sub_8267B140(ctx, base);
  base[gem + kGemMark] = t_open_info ? kOpenMark : 0;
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
  if (!base || r26.u32 == 0 || !rb2::OpenGem(base, r28.u32)) return;
  if (Load32(base, r31.u32 + kWatcherFretsHeld) == 0) {
    r11.u64 = r25.u64 = 0;
  } else {
    r11.u64 = 8;  // no fret's
  }
}

// 0x8269BAC0 (a strum waits for the right frets, and they changed): r11 = 0 when they are right; r28 the fret, r30 the note.
void RB2OpenWaitingHook(PPCRegister& r11, PPCRegister& r28, PPCRegister& r30, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (!base || !rb2::OpenGem(base, r30.u32)) return;
  const uint32_t held = Load32(base, r31.u32 + kWatcherFretsHeld);
  r11.u64 = held;
  if (held == 0) r28.u64 = 0;
}

// 0x8269BB24 (they are not right: r10 = the held ones that are the note's, r11 the held ones; different = a miss): while
// frets are let go one by one the strum goes on waiting for an open note.
void RB2OpenStillWaitingHook(PPCRegister& r10, PPCRegister& r11, PPCRegister& r28, PPCRegister& r30) {
  const uint8_t* base = GuestBase();
  if (base && r28.s32 == -1 && rb2::OpenGem(base, r30.u32)) r10.u64 = r11.u64;
}

// 0x8269C3EC (a hammer-on's attempt): r11 whether the frets are right, r27 the note.
void RB2OpenHammerHook(PPCRegister& r11, PPCRegister& r27, PPCRegister& r31) {
  const uint8_t* base = GuestBase();
  if (!base || !On()) return;
  const bool none = Load32(base, r31.u32 + kWatcherFretsHeld) == 0;
  if (Open(base, r27.u32)) {
    r11.u64 = none;
  } else if (none) {
    r11.u64 = 0;
  }
}

// 0x8269C498 (a wrong fret locks the HOPO): true for an open note, whose frets are still to be let go.
bool RB2OpenLockHook(PPCRegister& r27) {
  const uint8_t* base = GuestBase();
  return base && rb2::OpenGem(base, r27.u32);
}

// The held note that a fret pressed (r4) ends, or -1: never an open one.
REX_HOOK_RAW(sub_8268B000) {
  const uint32_t watcher = ctx.r3.u32;
  __imp__sub_8268B000(ctx, base);
  if (ctx.r3.s32 >= 0 && rb2::OpenGem(base, GemAddress(base, watcher, ctx.r3.s32))) ctx.r3.s64 = -1;
}

// FretButtonUp: with the last fret let go, an open HOPO in the window is pulled off.
REX_HOOK_RAW(sub_8269C1D8) {
  const uint32_t watcher = ctx.r3.u32;
  __imp__sub_8269C1D8(ctx, base);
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
}

// A tail (r3) moved to its lane's place (f1): an open note's stay at their edges.
REX_HOOK_RAW(sub_82A23858) {
  const uint32_t mesh = Load32(base, ctx.r3.u32 + kTailMesh);
  if (t_open_look && mesh != 0) ctx.f1.f64 = LoadFloat(base, mesh + kMeshX);
  __imp__sub_82A23858(ctx, base);
}

// A tail (r3) made for a lane (r4, its color) at a place across the highway (f1).
REX_HOOK_RAW(sub_82A24628) {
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
  Scope look(t_open_look, open), tails(t_open_tails, open);
  __imp__sub_82A218E0(ctx, base);
  if (open) base[rep + kRepLanes] = 1;
}
