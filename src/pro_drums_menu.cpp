// rb2 - pro drums in the game's menus (docs/pro-drums.md).
//
// - the choice: a guitarist picks guitar or bass before the difficulty, in the panel each player has there
//   (ui/seldiff.dta, seldiffpart_player.milo). A drummer's panel has the same two buttons and skips them. With
//   rb2_pro_drums they ask for drums or pro drums. The game's script stays its own: when it is read (sub_8266D4C8,
//   DataReadFile), a few of its commands are put inside others, parsed from the text below by the game itself
//   (sub_8266D420, DataReadString). Script variables hold the state: $rb2_pro_asked, whether this drummer has answered,
//   and $rb2_pro_drums, the answer, which pro_drums.cpp reads when a song's notes are loaded;
// - the mark: in the song list, the difficulties below the album's cover say "pro drum" for a song whose chart tells
//   cymbals from toms (ui/song_select.dta, patched the same way). The script asks for each song by "reading" a script
//   named rb2_pro/<song>, which is answered here with 1 or 0. Harmonix's songs do. Of the Rock Band Network's (UGC_...)
//   only some have tom notes: those are looked up in the packages' .mid files, on a thread of their own.

#include "pro_drums.h"

#include <rex/cvar.h>
#include <rex/filesystem/devices/stfs_container_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/string.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

REXCVAR_DECLARE(bool, rb2_pro_drums);
REXCVAR_DEFINE_BOOL(rb2_finish_menu_sounds, true, "RB2",
                    "The sound of the last menu choice before a song is not cut short: the menus' sounds stop when the "
                    "song's venue is loaded (false: when the loading screen starts, as the game's script does)");

REX_EXTERN(__imp__sub_8266D4C8);
REX_EXTERN(sub_8266D420);  // DataReadString: r3 a script's text -> its DataArray
REX_EXTERN(sub_822F1B68);  // operator new

namespace {

using rex::X_STATUS;  // X_STATUS_SUCCESS's type

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

std::string_view Text(const uint8_t* base, uint32_t text, size_t limit = 256) {
  if (text == 0) return {};
  const char* chars = reinterpret_cast<const char*>(base + text);
  return std::string_view(chars, strnlen(chars, limit));
}

template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3) {
  PPCContext saved = ctx;
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  ctx.r3.u64 = r3;
  function(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

bool Offered() {
  static const bool offered = REXCVAR_GET(rb2_pro_drums);
  return offered;
}

// --- The game's scripts: a DataArray is +0 its nodes ({value, type}), +8 their count ---

constexpr uint32_t kTypeVariable = 2, kTypeSymbol = 5, kTypeArray = 0x10, kTypeCommand = 0x11, kTypeProperty = 0x13;

bool HoldsArray(uint32_t type) { return type == kTypeArray || type == kTypeCommand || type == kTypeProperty; }

uint32_t Count(const uint8_t* base, uint32_t array) {
  const int16_t count = int16_t(Load32(base, array + 8) >> 16);
  return count > 0 ? uint32_t(count) : 0;
}

uint32_t NodeAt(const uint8_t* base, uint32_t array, uint32_t index) { return Load32(base, array) + 8 * index; }

std::string_view Name(const uint8_t* base, uint32_t array) {
  if (Count(base, array) == 0) return {};
  const uint32_t node = NodeAt(base, array, 0);
  return Load32(base, node + 4) == kTypeSymbol ? Text(base, Load32(base, node)) : std::string_view();
}

// The array in `array` that starts with a symbol, as DataArray::FindArray; 0 = none.
uint32_t Child(const uint8_t* base, uint32_t array, std::string_view name) {
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (Load32(base, node + 4) == kTypeArray && Name(base, Load32(base, node)) == name) return Load32(base, node);
  }
  return 0;
}

uint32_t FindNode(const uint8_t* base, uint32_t array, std::string_view symbol) {
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i), type = Load32(base, node + 4), value = Load32(base, node);
    if (type == kTypeSymbol && Text(base, value) == symbol) return node;
    if (HoldsArray(type)) {
      if (const uint32_t found = FindNode(base, value, symbol)) return found;
    }
  }
  return 0;
}

uint32_t Parse(PPCContext& ctx, uint8_t* base, const std::string& text) {
  const uint32_t at = Call(ctx, base, sub_822F1B68, uint32_t(text.size() + 1));
  if (at == 0) return 0;
  std::memcpy(base + at, text.c_str(), text.size() + 1);
  return Call(ctx, base, sub_8266D420, at);  // both are kept for good: the game's script points into them
}

// The command `index` of a handler goes inside a new one, where that says RB2_ORIGINAL.
bool Wrap(PPCContext& ctx, uint8_t* base, uint32_t handler, uint32_t index, const std::string& text) {
  if (handler == 0 || index >= Count(base, handler)) return false;
  const uint32_t node = NodeAt(base, handler, index);
  if (Load32(base, node + 4) != kTypeCommand) return false;
  const uint32_t parsed = Parse(ctx, base, text);
  const uint32_t place = parsed ? FindNode(base, parsed, "RB2_ORIGINAL") : 0;
  if (place == 0) return false;
  const uint32_t wrapper = NodeAt(base, parsed, 0);
  Store32(base, place, Load32(base, node));
  Store32(base, place + 4, kTypeCommand);
  Store32(base, node, Load32(base, wrapper));
  Store32(base, node + 4, Load32(base, wrapper + 4));
  return true;
}

// The address of $rb2_pro_drums' node.
std::atomic<uint32_t> g_choice{0};

// This panel is of a drummer who plays here. Not in the head to head modes with two drummers: one answer for both
// would be the other's too; the last one counts.
#define RB2_DRUMMER                                                                           \
  "{&& {$this is_active} {! {gamemode is_h2h_arrangement}} {gamecfg is_player_local [player_num]}" \
  " {== {{user_mgr get_band_user [player_num]} get_track_type} kTrackDrum}}"
#define RB2_ASK "{&& {! $rb2_pro_asked} " RB2_DRUMMER "}"

int PatchPanel(PPCContext& ctx, uint8_t* base, uint32_t type) {
  int done = 0;
  done += Wrap(ctx, base, Child(base, type, "enter"), 1, "{do {set $rb2_pro_asked FALSE} RB2_ORIGINAL}");
  done += Wrap(ctx, base, Child(base, type, "current_option"), 1, "{if_else " RB2_ASK " part_select RB2_ORIGINAL}");
  done += Wrap(ctx, base, Child(base, type, "update"), 2,
               "{do {if {$this is_guitar_slot} {guitar.btn set text_token guitar} {bass.btn set text_token bass}}"
               " RB2_ORIGINAL {if " RB2_ASK
               " {seldiff.grp set_showing FALSE} {selpart.grp set_showing TRUE}"
               " {ready.lbl set_showing FALSE} {waiting_part.lbl set_showing FALSE}"
               " {guitar.grp set_showing TRUE} {bass.grp set_showing TRUE}"
               " {$this enable guitar.btn} {$this enable guitar.lbl} {$this enable bass.btn} {$this enable bass.lbl}"
               " {guitar.btn set text_token track_drum}"
               " {bass.btn set_localized {sprint \"Pro \" {localize track_drum}}}"
               " {guitar.lbl set_localized {{{user_mgr get_band_user [player_num]} get_char} track_icon drum}}"
               " {bass.lbl set_localized {{{user_mgr get_band_user [player_num]} get_char} track_icon drum}}"
               " {unless {|| {== {$this focus_name} guitar.btn} {== {$this focus_name} bass.btn}}"
               " {$this set_focus {if_else $rb2_pro_drums bass.btn guitar.btn}}}}}");
  return done;
}

int PatchOptions(PPCContext& ctx, uint8_t* base, uint32_t options) {
  // The game's macros SELECT_MSG and BUTTON_DOWN_MSG: the message, then its arguments.
  int done = 0;
  done += Wrap(ctx, base, Child(base, Child(base, options, "part_select"), "component_select"), 2,
               "{if_else " RB2_ASK
               " {do {switch $component (guitar.btn {set $rb2_pro_drums 0}) (bass.btn {set $rb2_pro_drums 1})}"
               " {set $rb2_pro_asked TRUE}} RB2_ORIGINAL}");
  done += Wrap(ctx, base, Child(base, Child(base, options, "diff_select"), "button_down"), 2,
               "{if_else {&& {== $action kAction_Cancel} " RB2_DRUMMER "}"
               " {do {set $rb2_pro_asked FALSE} {synth play button_back} {{ui current_screen} export_all update}}"
               " RB2_ORIGINAL}");
  return done;
}

// The players' panels and what their buttons do are a macro that several screens share: each array once.
int PatchScreens(PPCContext& ctx, uint8_t* base, uint32_t array, std::set<uint32_t>& seen) {
  if (array == 0 || !seen.insert(array).second) return 0;
  std::vector<uint32_t> inside;
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (HoldsArray(Load32(base, node + 4))) inside.push_back(Load32(base, node));
  }
  int done = 0;
  const std::string_view name = Name(base, array);
  if (name == "type" && Child(base, array, "is_guitar_slot") && Child(base, array, "current_option")) {
    done += PatchPanel(ctx, base, array);
  } else if (name == "options" && Child(base, array, "part_select") && Child(base, array, "diff_select")) {
    done += PatchOptions(ctx, base, array);
  }
  for (const uint32_t child : inside) done += PatchScreens(ctx, base, child, seen);
  return done;
}

void AddChoice(PPCContext& ctx, uint8_t* base, uint32_t screens) {
  const uint32_t variable = Parse(ctx, base, "$rb2_pro_drums");
  if (variable == 0 || Count(base, variable) != 1 || Load32(base, NodeAt(base, variable, 0) + 4) != kTypeVariable) {
    REXLOG_WARN("[pro drums] no script variable: the menus do not ask, pro drums are played");
    return;
  }
  const uint32_t choice = Load32(base, NodeAt(base, variable, 0));
  Store32(base, choice, 1);
  Store32(base, choice + 4, 0);  // an integer
  std::set<uint32_t> seen;
  const int done = PatchScreens(ctx, base, screens, seen);
  g_choice = choice;
  if (done >= 5) {
    REXLOG_INFO("[pro drums] the difficulty screen asks for drums or pro drums ({} commands)", done);
  } else {
    REXLOG_WARN("[pro drums] the difficulty screen's script is not the known one: {} of 5 commands", done);
  }
}

// --- The mark ---

// The details' script draws the difficulties of the highlighted song in refresh_bottom.
int PatchDetails(PPCContext& ctx, uint8_t* base, uint32_t array, std::set<uint32_t>& seen) {
  if (array == 0 || !seen.insert(array).second) return 0;
  int done = 0;
  if (const uint32_t handler = Child(base, array, "refresh_bottom")) {
    done += Wrap(ctx, base, handler, 2,
                 // The longer text a little smaller: the label ends at the buttons, and the panel is narrow.
                 "{do RB2_ORIGINAL {if {song_offer_provider is_song $offer_ix}"
                 " {unless $rb2_pro_text_size {set $rb2_pro_text_size {drums.lbl get text_size}}}"
                 " {if_else {elem {read_file {sprint \"rb2_pro/\""
                 " {{song_offer_provider get_song_offer $offer_ix} short_name}}} 0}"
                 " {do {drums.lbl set text_size {* 0.8 $rb2_pro_text_size}}"
                 " {drums.lbl set_localized {sprint \"pro \" {localize drum}}}}"
                 " {do {drums.lbl set text_size $rb2_pro_text_size} {drums.lbl set text_token drum}}}}}");
  }
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (HoldsArray(Load32(base, node + 4))) done += PatchDetails(ctx, base, Load32(base, node), seen);
  }
  return done;
}

// --- The loading screen ---

// Its first screen stops every sound effect (ui/loading.dta, `(enter {synth stop_all_sfx} ...)`), and that cuts the
// sound of the choice that led there, which lasts up to 2.2 s. For the modes with a venue the stop waits until the
// venue is loaded (world_panel's finish_load, ui/game.dta): the song's screen opens after that, and its own sounds
// start then. $rb2_late_stop says that game.dta has it.

int WrapStops(PPCContext& ctx, uint8_t* base, uint32_t array, std::set<uint32_t>& seen) {
  if (array == 0 || !seen.insert(array).second) return 0;
  int done = 0;
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i), type = Load32(base, node + 4), value = Load32(base, node);
    if (!HoldsArray(type)) continue;
    if (type == kTypeCommand && Name(base, value) == "synth" && FindNode(base, value, "stop_all_sfx") != 0) {
      done += Wrap(ctx, base, array, i,
                   "{unless {&& $rb2_late_stop {|| {== {gamemode get game_screen} game_screen}"
                   " {== {gamemode get game_screen} h2h_game_screen}}} RB2_ORIGINAL}");
    } else {
      done += WrapStops(ctx, base, value, seen);
    }
  }
  return done;
}

// The array {new UIPanel world_panel ...}; 0 = none.
uint32_t FindWorldPanel(const uint8_t* base, uint32_t script) {
  for (uint32_t i = 0; i < Count(base, script); ++i) {
    const uint32_t node = NodeAt(base, script, i);
    if (Load32(base, node + 4) != kTypeCommand) continue;
    const uint32_t panel = Load32(base, node);
    if (Name(base, panel) != "new" || Count(base, panel) < 3) continue;
    const uint32_t name = NodeAt(base, panel, 2);
    if (Load32(base, name + 4) == kTypeSymbol && Text(base, Load32(base, name)) == "world_panel") return panel;
  }
  return 0;
}

void PatchGame(PPCContext& ctx, uint8_t* base, uint32_t script) {
  const uint32_t panel = FindWorldPanel(base, script);
  if (panel == 0) return;  // config/ may have a script of this name too
  const uint32_t variable = Parse(ctx, base, "$rb2_late_stop");
  if (variable == 0 || Count(base, variable) != 1 || Load32(base, NodeAt(base, variable, 0) + 4) != kTypeVariable ||
      !Wrap(ctx, base, Child(base, panel, "finish_load"), 1, "{do {synth stop_all_sfx} RB2_ORIGINAL}")) {
    REXLOG_WARN("[menus] the game screen's script is not the known one: the menus' sounds stop early");
    return;
  }
  const uint32_t late = Load32(base, NodeAt(base, variable, 0));
  Store32(base, late, 1);
  Store32(base, late + 4, 0);  // an integer
  REXLOG_INFO("[menus] the menus' sounds stop when the venue is loaded");
}

std::mutex g_mutex;
std::set<std::string, std::less<>> g_network_pro;  // the Rock Band Network's songs with tom markers, their own or added

std::string Upper(std::string_view text) {
  std::string upper(text);
  for (char& c : upper) c = c >= 'a' && c <= 'z' ? char(c - 32) : c;
  return upper;
}

void LookUp(rex::filesystem::Entry& folder, int& songs, int& pro) {
  for (const auto& entry : folder.children()) {
    const std::string name = Upper(entry->name());
    if (entry->attributes() & rex::filesystem::kFileAttributeDirectory) {
      if (name == "SONGS" || name.starts_with("UGC_")) LookUp(*entry, songs, pro);
      continue;
    }
    if (!name.starts_with("UGC_") || !name.ends_with(".MID") || entry->size() > (16u << 20)) continue;
    rex::filesystem::File* file = nullptr;
    if (entry->Open(rex::filesystem::FileAccess::kGenericRead, &file) != X_STATUS_SUCCESS || !file) continue;
    std::vector<uint8_t> data(entry->size());
    size_t read = 0;
    const auto status = file->ReadSync(data, 0, &read);
    file->Destroy();
    if (status != X_STATUS_SUCCESS || read != data.size()) continue;
    ++songs;
    const std::string song = name.substr(0, name.size() - 4);
    if (rb2::TomMarkers(data).empty() && rb2::AddedTomMarkers(song).empty()) continue;
    ++pro;
    std::lock_guard lock(g_mutex);
    g_network_pro.insert(song);
  }
}

void LookUpNetworkSongs(std::vector<std::filesystem::path> packages) {
  const auto start = std::chrono::steady_clock::now();
  int songs = 0, pro = 0;
  for (const auto& path : packages) {
    rex::filesystem::StfsContainerDevice device("\\Device\\Rb2ProDrums", path);
    if (!device.Initialize()) continue;
    if (auto* root = device.ResolvePath("")) LookUp(*root, songs, pro);
  }
  REXLOG_INFO("[pro drums] Rock Band Network songs that tell cymbals from toms: {} of {}, in {} ms", pro, songs,
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

bool IsPro(std::string_view song) {
  // At the list's first song, so that the answers are there by the time a Network song is reached.
  static std::once_flag once;
  std::call_once(once, [] {
    std::thread(LookUpNetworkSongs, REX_KERNEL_STATE()->content_manager()->ContentPackageFiles()).detach();
  });
  const std::string name = Upper(song);
  if (!name.starts_with("UGC_")) return true;
  std::lock_guard lock(g_mutex);
  return g_network_pro.contains(name);
}

}  // namespace

namespace rb2 {

bool ProDrumsChosen(const uint8_t* base) {
  const uint32_t choice = g_choice;
  return choice == 0 || Load32(base, choice) != 0;
}

}  // namespace rb2

// DataReadFile: r3 the script's name, r4 warn -> its DataArray.
REX_HOOK_RAW(sub_8266D4C8) {
  const std::string name(Text(base, ctx.r3.u32));
  constexpr std::string_view kQuestion = "rb2_pro/";
  if (const size_t at = name.find(kQuestion); at != std::string::npos && Offered()) {
    const uint32_t text = ctx.r1.u32 - 0x40;  // below the caller's frame, and above Call's
    base[text] = IsPro(std::string_view(name).substr(at + kQuestion.size())) ? '1' : '0';
    base[text + 1] = 0;
    ctx.r3.u64 = Call(ctx, base, sub_8266D420, text);
    return;
  }
  __imp__sub_8266D4C8(ctx, base);
  if (ctx.r3.u32 != 0 && REXCVAR_GET(rb2_finish_menu_sounds)) {
    if (name == "loading.dta" || name.ends_with("/loading.dta")) {
      std::set<uint32_t> seen;
      REXLOG_INFO("[menus] the loading screen's stops can wait ({} of 2)", WrapStops(ctx, base, ctx.r3.u32, seen));
    } else if (name == "game.dta" || name.ends_with("/game.dta")) {
      PatchGame(ctx, base, ctx.r3.u32);
    }
  }
  if (!Offered() || ctx.r3.u32 == 0) return;
  if (name == "seldiff.dta" || name.ends_with("/seldiff.dta")) {
    AddChoice(ctx, base, ctx.r3.u32);
  } else if (name == "song_select.dta" || name.ends_with("/song_select.dta")) {
    std::set<uint32_t> seen;
    if (PatchDetails(ctx, base, ctx.r3.u32, seen) != 0) {  // config/ has a script of this name too
      REXLOG_INFO("[pro drums] the song list tells the songs with cymbals");
    }
  }
}
