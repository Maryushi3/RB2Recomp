// rb2 - the songs' lengths and the time in the song on the screen (docs/song-times.md).
//
// - in the song list: at the right of the year, from the song's entry (song_length). A label made as the panel shows its first
//   song, after the year's (ui/song_select.dta, the details' refresh_bottom);
// - in a song: "1:01 / 3:40" under the score and its stars, a text made after the score's in its own directory. The world's
//   panel (ui/game.dta) sees to it at its poll, and changes it once a second. The end is where the notes' file has [end].

#include "song_times.h"

#include "scripts.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <set>
#include <utility>

REXCVAR_DEFINE_BOOL(rb2_song_times, true, "RB2",
                    "How long a song is in the song list, and the time in the song and its length under the score");

namespace {

using namespace rb2::scripts;

std::atomic<int32_t> g_end_tick{0};

// The disc's own songs, whose entries have no length: where their notes end, in seconds.
constexpr std::pair<std::string_view, int32_t> kDiscSongs[] = {
    {"aceofspades", 174}, {"ajaggedgorgeouswinter", 238}, {"alabamagetaway", 223}, {"alexchilton", 203}, {"alive", 348},
    {"almosteasy", 239}, {"americanwoman", 240}, {"anywayyouwantit", 196}, {"aqualung", 398}, {"badreputation", 166},
    {"battery", 314}, {"bodhisattva", 318}, {"carryonwaywardson", 324}, {"chopsuey", 211}, {"colonyofbirchmen", 252},
    {"comeoutandplay", 200}, {"conventionallover", 210}, {"coolforcats", 203}, {"deluxe", 213},
    {"downwiththesickness", 286}, {"drainyou", 227}, {"epro", 209}, {"everlong", 254}, {"eyeofthetiger", 255},
    {"feelthepain", 255}, {"floaton", 213}, {"getclean", 217}, {"girlsnotgrey", 194}, {"giveitall", 175},
    {"giveitaway", 290}, {"goyourownway", 236}, {"hellothere", 101}, {"hungrylikethewolf", 234}, {"iwaswrong", 238},
    {"kidsinamerica", 218}, {"lazyeye", 360}, {"letthereberock", 371}, {"livinonaprayer", 262}, {"lump", 137},
    {"maninthebox", 291}, {"masterexploder", 147}, {"mountainsong", 251}, {"myownworstenemy", 176},
    {"newkidinschool", 218}, {"nightlies", 231}, {"nineintheafternoon", 193}, {"onestepcloser", 161},
    {"onewayoranother", 233}, {"ourtruth", 217}, {"painkiller", 369}, {"panicattack", 440}, {"pda", 302},
    {"peacesells", 245}, {"pinballwizard", 190}, {"pretendweredead", 239}, {"psychokiller", 262}, {"pumpitup", 212},
    {"ramblinman", 320}, {"rebelgirl", 154}, {"robtheprezodent", 183}, {"rocknme", 210}, {"roundandround", 270},
    {"shacklersrevenge", 219}, {"shootingstar", 397}, {"shouldertotheplow", 294}, {"soulsofblack", 219},
    {"sowhatchawant", 220}, {"spiritinthesky", 257}, {"spoonman", 253}, {"supremegirl", 157}, {"tangledupinblue", 345},
    {"teenageriot", 418}, {"testify", 214}, {"thatswhatyouget", 222}, {"themiddle", 172}, {"thetrees", 290},
    {"today", 209}, {"uncontrollableurge", 196}, {"visions", 180}, {"wegotthebeat", 159}, {"welcometothe", 142},
    {"wheredyougo", 197}, {"whitewedding", 257}, {"yououghtaknow", 253},
};

constexpr char kInList[] =
    "{do RB2_ORIGINAL {if {song_offer_provider is_song $offer_ix}"
    " {do ($rb2_offer {song_offer_provider get_song_offer $offer_ix}) ($rb2_s 0)"
    " {if_else {$rb2_offer has_data song_length} {set $rb2_s {int {/ {$rb2_offer get_data (song_length)} 1000}}}"
    " {set $rb2_s {elem {read_file {sprint \"rb2_times/of/\" {$rb2_offer short_name}}} 0}}}"
    " {unless {exists rb2_length.lbl}"
    " {with {year.lbl dir} {new BandLabel rb2_length.lbl}}"
    " {rb2_length.lbl copy year.lbl 0}"
    " {rb2_length.lbl set alignment 20} {rb2_length.lbl set_local_pos_index 0 80.0} {rb2_length.lbl set_showing TRUE}"
    " {details.grp add_object rb2_length.lbl}}"
    " {rb2_length.lbl set_localized {if_else {> $rb2_s 0}"
    " {sprintf \"%d:%02d\" {int {/ $rb2_s 60}} {mod $rb2_s 60}} \"\"}}}}}";

constexpr char kInSong[] =
    "{do RB2_ORIGINAL {if {&& {exists beatmatch} {gamemode get has_track}}"
    " {do ($rb2_s {int {/ {beatmatch get_song_ms} 1000}})"
    " {if {!= $rb2_s $rb2_shown} {set $rb2_shown $rb2_s}"
    " {do ($rb2_board {{get_track_panel} find scoreboard}) ($rb2_end {elem {read_file \"rb2_times/end\"} 0})"
    " {if {&& $rb2_board {> $rb2_end 0}} {set $rb2_end {int {beat_to_seconds {/ $rb2_end 480.0}}}}"
    " {if {< $rb2_s 0} {set $rb2_s 0}} {if {> $rb2_s $rb2_end} {set $rb2_s $rb2_end}}"
    " {unless {$rb2_board exists rb2_time.lbl}"
    " {with $rb2_board {new BandLabel rb2_time.lbl}}"
    " {{$rb2_board find rb2_time.lbl} copy {$rb2_board find versus.lbl} 0}"
    " {{$rb2_board find rb2_time.lbl} set_trans_parent {{$rb2_board find score.txt} trans_parent} FALSE}"
    " {{$rb2_board find rb2_time.lbl} set_local_rot 0 0 0} {{$rb2_board find rb2_time.lbl} set_local_pos 0 0 -1.9} {{$rb2_board find rb2_time.lbl} set width 40.0}"
    " {{$rb2_board find rb2_time.lbl} set alignment 18} {{$rb2_board find rb2_time.lbl} set text_size 2.0} {{$rb2_board find rb2_time.lbl} set_showing TRUE}"
    " {{$rb2_board find scoreboard.grp} add_object {$rb2_board find rb2_time.lbl}}}"
    " {{$rb2_board find rb2_time.lbl} set_localized {sprintf \"%d:%02d / %d:%02d\""
    " {int {/ $rb2_s 60}} {mod $rb2_s 60} {int {/ $rb2_end 60}} {mod $rb2_end 60}}}}}}}}}";

int PatchDetails(PPCContext& ctx, uint8_t* base, uint32_t array, std::set<uint32_t>& seen) {
  if (array == 0 || !seen.insert(array).second) return 0;
  int done = 0;
  if (const uint32_t handler = Child(base, array, "refresh_bottom")) done += Wrap(ctx, base, handler, 2, kInList);
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (HoldsArray(Load32(base, node + 4))) done += PatchDetails(ctx, base, Load32(base, node), seen);
  }
  return done;
}

// {new UIPanel world_panel ...}
uint32_t FindWorldPanel(const uint8_t* base, uint32_t script) {
  for (uint32_t i = 0; i < Count(base, script); ++i) {
    const uint32_t node = NodeAt(base, script, i);
    if (Load32(base, node + 4) != kCommand) continue;
    const uint32_t panel = Load32(base, node);
    if (Name(base, panel) != "new" || Count(base, panel) < 3) continue;
    const uint32_t name = NodeAt(base, panel, 2);
    if (Load32(base, name + 4) == kSymbol && Text(base, Load32(base, name)) == "world_panel") return panel;
  }
  return 0;
}

[[maybe_unused]] const bool g_registered = [] {
  OnQuestion("rb2_times/end", [](PPCContext&, uint8_t*, std::string_view) { return g_end_tick.load(); });
  OnQuestion("rb2_times/of/", [](PPCContext&, uint8_t*, std::string_view song) {
    const auto at = std::find_if(std::begin(kDiscSongs), std::end(kDiscSongs), [&](const auto& s) { return s.first == song; });
    return at == std::end(kDiscSongs) ? 0 : at->second;
  });
  OnRead([](PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
    if (!REXCVAR_GET(rb2_song_times)) return;
    if (IsFile(name, "song_select.dta")) {
      std::set<uint32_t> seen;
      if (PatchDetails(ctx, base, script, seen)) REXLOG_INFO("[song times] in the song list");  // config/ has one too
    } else if (IsFile(name, "game.dta")) {
      const uint32_t panel = FindWorldPanel(base, script);
      if (panel == 0) return;
      if (Wrap(ctx, base, Child(base, panel, "poll"), 1, kInSong)) {
        REXLOG_INFO("[song times] under the score");
      } else {
        REXLOG_WARN("[song times] the game screen's script is not the known one: no time under the score");
      }
    }
  });
  return true;
}();

}  // namespace

namespace rb2 {

void NoteSongText(int32_t tick, std::string_view text) {
  if (text == "[end]") g_end_tick = tick;
}

}  // namespace rb2
