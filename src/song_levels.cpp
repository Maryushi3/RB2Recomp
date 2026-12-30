// rb2 - songs that lack difficulty levels (docs/song-levels.md). The community's songs may have notes for Expert only. The
// game offers all four levels all the same, and one without notes is an empty track, no points and gold stars. With
// rb2_missing_levels:
//
// - the song list: the heading of the difficulties below the album's cover says which levels there are
//   (ui/song_select.dta);
// - the difficulty screen: the levels without notes are grey and passed over, as those below a tour event's least
//   difficulty are, and the player's own level, if it is one of them, becomes the next that has notes
//   (ui/seldiff.dta). Not for a setlist, whose songs the scripts cannot tell.
//
// The scripts ask by "reading" rb2_levels/<song>/<part>/<what> (scripts.h). The answer is in the song's .mid, read from
// its package when the song is first asked for. Which package has which song is found on a thread of its own; songs that
// are not in one (the disc's) have every level.

#include "rb3_translate.h"
#include "scripts.h"

#include <rex/cvar.h>
#include <rex/filesystem/device.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/devices/stfs_container_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_missing_levels, true, "RB2",
                    "Songs without notes for some difficulty levels: the song list says so, and those levels cannot be "
                    "chosen (false: as the game does, an empty track)");

namespace {

using namespace rb2::scripts;
using rex::X_STATUS;  // X_STATUS_SUCCESS's type

constexpr std::string_view kLevels[] = {"easy", "medium", "hard", "expert"};
constexpr std::string_view kParts[] = {"guitar", "bass", "drum"};
constexpr std::string_view kTracks[] = {"PART GUITAR", "PART BASS", "PART DRUMS"};
constexpr size_t kMostRead = 32u << 20;

// For each part, a bit per level without notes. A part without any notes is not offered by the game: 0.
using Missing = std::array<uint8_t, 3>;

Missing MissingLevels(std::span<const uint8_t> mid) {
  Missing missing = {};
  size_t at = 0;
  const auto big = [&](size_t p) {
    return uint32_t(mid[p]) << 24 | uint32_t(mid[p + 1]) << 16 | uint32_t(mid[p + 2]) << 8 | mid[p + 3];
  };
  while (at + 8 <= mid.size()) {
    const bool track = std::equal(mid.begin() + ptrdiff_t(at), mid.begin() + ptrdiff_t(at + 4), "MTrk");
    const size_t length = big(at + 4);
    size_t p = at + 8;
    if (length > mid.size() - p) break;
    const size_t end = p + length;
    at = end;
    if (!track) continue;
    const auto number = [&] {
      uint32_t value = 0;
      while (p < end) {
        const uint8_t b = mid[p++];
        value = value << 7 | (b & 0x7F);
        if (b < 0x80) break;
      }
      return size_t(value);
    };
    int part = -1;
    uint8_t status = 0, has = 0;
    while (p < end) {
      number();
      if (p >= end) break;
      if (mid[p] == 0xFF || mid[p] == 0xF0 || mid[p] == 0xF7) {
        const bool meta = mid[p++] == 0xFF;
        const uint8_t type = meta && p < end ? mid[p++] : 0;
        const size_t size = number();
        if (size > end - p) break;
        if (meta && type == 3) {
          const std::string_view name(reinterpret_cast<const char*>(mid.data() + p), size);
          const auto known = std::find(std::begin(kTracks), std::end(kTracks), name);
          part = known == std::end(kTracks) ? -1 : int(known - std::begin(kTracks));
        }
        p += size;
        continue;
      }
      if (mid[p] & 0x80) status = mid[p++];
      const size_t size = (status >> 4) == 12 || (status >> 4) == 13 ? 1 : 2;
      if (size > end - p) break;
      if ((status >> 4) == 9 && mid[p + 1] != 0) {
        const int note = mid[p] - 60;
        if (note >= 0 && note < 48 && note % 12 < 5) has |= uint8_t(1 << (note / 12));
      }
      p += size;
    }
    if (part >= 0 && has != 0) missing[size_t(part)] = uint8_t(~has & 15);
  }
  return missing;
}

std::vector<uint8_t> ReadAll(rex::filesystem::Entry* entry) {
  rex::filesystem::File* file = nullptr;
  if (!entry || entry->size() == 0 || entry->Open(rex::filesystem::FileAccess::kGenericRead, &file) != X_STATUS_SUCCESS ||
      !file) {
    return {};
  }
  // Opened first: a translated file's size is known from then on.
  std::vector<uint8_t> data(std::min(entry->size(), kMostRead));
  size_t read = 0;
  const auto status = file->ReadSync(data, 0, &read);
  file->Destroy();
  data.resize(status == X_STATUS_SUCCESS ? std::min(read, data.size()) : 0);
  return data;
}

// The package as the game sees it: Rock Band 3's translated (rb3_songs.cpp).
std::unique_ptr<rex::filesystem::Device> OpenPackage(const std::filesystem::path& path) {
  if (std::error_code ec; std::filesystem::is_directory(path, ec)) {
    auto folder = std::make_unique<rex::filesystem::HostPathDevice>("\\Device\\Rb2Levels", path, true);
    if (!folder->Initialize()) return nullptr;
    return folder;
  }
  auto package = std::make_unique<rex::filesystem::StfsContainerDevice>("\\Device\\Rb2Levels", path);
  if (!package->Initialize()) return nullptr;
  const auto& wrapper = REX_KERNEL_STATE()->content_manager()->package_wrapper();
  if (!wrapper) return package;
  return wrapper(std::move(package));
}

struct Place {
  std::filesystem::path package;
  std::string notes;
};
using Index = std::map<std::string, Place, std::less<>>;

Index FindSongs(const std::vector<std::filesystem::path>& packages) {
  const auto start = std::chrono::steady_clock::now();
  Index index;
  for (const auto& path : packages) {
    const auto device = OpenPackage(path);
    if (!device) continue;
    const std::vector<uint8_t> dta = ReadAll(device->ResolvePath("songs\\songs.dta"));
    std::vector<rb2::rb3::Song> songs;
    rb2::rb3::TranslateSongs({reinterpret_cast<const char*>(dta.data()), dta.size()},
                             [](std::string_view text) { return std::string(text); },
                             [](const rb2::rb3::Song&) { return true; }, songs);
    for (const auto& song : songs) {
      std::string notes = song.path + ".mid";
      std::replace(notes.begin(), notes.end(), '/', '\\');
      index.emplace(song.key, Place{path, std::move(notes)});
    }
  }
  REXLOG_INFO("[levels] {} songs in {} packages, in {} ms", index.size(), packages.size(),
              std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
  return index;
}

// Folders first, as the game lists them.
std::vector<std::filesystem::path> Packages() {
  auto* content = REX_KERNEL_STATE()->content_manager();
  std::vector<std::filesystem::path> packages = content->ContentPackageFolders();
  const std::vector<std::filesystem::path> files = content->ContentPackageFiles();
  packages.insert(packages.end(), files.begin(), files.end());
  return packages;
}

// Started by the first question: the game knows its packages only after its first screens.
std::shared_future<Index> Songs() {
  static const std::shared_future<Index> index =
      std::async(std::launch::async, FindSongs, Packages()).share();
  return index;
}

// `wait`: for the list of songs too, if it is not ready; else such a song has every level for now. The very first
// question, as the song list opens, waits a moment all the same: it takes some milliseconds per package.
Missing Ask(std::string_view song, bool wait) {
  static std::mutex mutex;
  static std::map<std::string, Missing, std::less<>> known;
  static std::unique_ptr<rex::filesystem::Device> device;  // the last one read from
  static std::filesystem::path device_path;
  std::lock_guard lock(mutex);
  if (const auto found = known.find(song); found != known.end()) return found->second;
  const std::shared_future<Index> index = Songs();
  static bool first = true;
  const auto patience = std::chrono::milliseconds(std::exchange(first, false) ? 1000 : 0);
  if (!wait && index.wait_for(patience) != std::future_status::ready) return {};
  Missing missing = {};
  if (const auto place = index.get().find(song); place != index.get().end()) {
    if (!device || device_path != place->second.package) {
      device = OpenPackage(place->second.package);
      device_path = place->second.package;
    }
    if (device) missing = MissingLevels(ReadAll(device->ResolvePath(place->second.notes)));
    if (missing != Missing{}) {
      REXLOG_INFO("[levels] {}: levels without notes (1 easy, 2 medium, 4 hard, 8 expert): guitar {}, bass {}, drums {}",
                  song, missing[0], missing[1], missing[2]);
    }
  }
  known.emplace(song, missing);
  return missing;
}

// "<song>/any": the levels that some part lacks, a bit each. "<song>/<part>/<level>": 1 if that part lacks it.
// "<song>/<part>/use_<level>": the level to play instead, 0 to 3: the next above that has notes, else the next below.
int32_t Answer(std::string_view question) {
  const size_t slash = question.find('/');
  if (slash == std::string_view::npos) return 0;
  const std::string_view song = question.substr(0, slash), rest = question.substr(slash + 1);
  if (rest == "any") {
    const Missing missing = Ask(song, false);
    return missing[0] | missing[1] | missing[2];
  }
  const size_t second = rest.find('/');
  if (second == std::string_view::npos) return 0;
  const auto part = std::find(std::begin(kParts), std::end(kParts), rest.substr(0, second));
  std::string_view level = rest.substr(second + 1);
  const bool use = level.starts_with("use_");
  if (use) level.remove_prefix(4);
  const int wanted = int(std::find(std::begin(kLevels), std::end(kLevels), level) - std::begin(kLevels));
  if (wanted > 3) return use ? 3 : 0;
  const int missing = part == std::end(kParts) ? 0 : Ask(song, true)[size_t(part - std::begin(kParts))];
  if (!use) return missing >> wanted & 1;
  for (int i = wanted; i < 4; ++i) {
    if (!(missing >> i & 1)) return i;
  }
  for (int i = wanted; i >= 0; --i) {
    if (!(missing >> i & 1)) return i;
  }
  return wanted;
}

#define RB2_LEVEL(user, what)                                                                         \
  "{elem {read_file {sprint \"rb2_levels/\" {meta_performer song} \"/\" {" user " get_track_sym} \"/" what \
  "}} 0}"
#define RB2_USE(user) "{switch " RB2_LEVEL(user, "use_\" {" user " get_difficulty_sym}") " (0 easy) (1 medium) (2 hard) expert}"
// Each button on or off; those below a tour event's least difficulty are the game's.
#define RB2_BUTTONS(user)                                                                    \
  "{do ($rb2_i 0) {foreach $rb2_level (easy medium hard expert) {do"                         \
  " {unless {< $rb2_i {meta_performer min_difficulty_select}}"                               \
  " {if_else " RB2_LEVEL(user, "\" $rb2_level") " {$this disable {sprint $rb2_level \".btn\"}}" \
  " {$this enable {sprint $rb2_level \".btn\"}}}} {++ $rb2_i}}}}"
#define RB2_ONE_SONG(user) "{== {meta_performer num_songs} 1} {!= {" user " get_track_type} kTrackNone}"

// The song list's details, the players' panels of the difficulty screen, and that of the head to head modes.
int Patch(PPCContext& ctx, uint8_t* base, uint32_t array, std::set<uint32_t>& seen) {
  if (array == 0 || !seen.insert(array).second) return 0;
  std::vector<uint32_t> inside;
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (HoldsArray(Load32(base, node + 4))) inside.push_back(Load32(base, node));
  }
  int done = 0;
  if (const uint32_t handler = Child(base, array, "refresh_bottom")) {
    done += Wrap(ctx, base, handler, 2,
                 "{do RB2_ORIGINAL {if {song_offer_provider is_song $offer_ix} {do"
                 " ($rb2_lacks {elem {read_file {sprint \"rb2_levels/\""
                 " {{song_offer_provider get_song_offer $offer_ix} short_name} \"/any\"}} 0})"
                 " {unless $rb2_levels_token {set $rb2_levels_token {difficulty.lbl get text_token}}}"
                 " {if_else $rb2_lacks {difficulty.lbl set_localized {switch $rb2_lacks"
                 " (1 \"No easy\") (3 \"Hard, expert\") (6 \"Easy, expert\") (7 \"Expert only\") \"Some levels\"}}"
                 " {difficulty.lbl set text_token $rb2_levels_token}}}}}");
  }
  if (Name(base, array) == "type" && Child(base, array, "is_guitar_slot") && Child(base, array, "current_option")) {
#define RB2_USER "{user_mgr get_band_user [player_num]}"
    done += Wrap(ctx, base, Child(base, array, "update"), 2,
                 "{do ($rb2_one {&& {$this is_active} " RB2_ONE_SONG(RB2_USER) "})"
                 " {if {&& $rb2_one {gamecfg is_player_local [player_num]} {! {" RB2_USER " is_ready}}}"
                 " {do ($rb2_use " RB2_USE(RB2_USER) ")"
                 " {unless {== $rb2_use {" RB2_USER " get_difficulty_sym}} {" RB2_USER " set_difficulty $rb2_use}}}}"
                 " RB2_ORIGINAL {if $rb2_one " RB2_BUTTONS(RB2_USER) "}}");
#undef RB2_USER
  }
  if (Name(base, array) == "new" && Count(base, array) > 2 &&
      Load32(base, NodeAt(base, array, 2) + 4) == kSymbol &&
      Text(base, Load32(base, NodeAt(base, array, 2))) == "h2h_seldiff_panel") {
#define RB2_USER "{session_mgr get_leader_user}"
    done += Wrap(ctx, base, Child(base, array, "update"), 2,
                 "{do RB2_ORIGINAL {if {&& " RB2_ONE_SONG(RB2_USER) "} {do " RB2_BUTTONS(RB2_USER)
                 " {$this set_focus {sprint " RB2_USE(RB2_USER) " \".btn\"}}}}}");
#undef RB2_USER
  }
  for (const uint32_t child : inside) done += Patch(ctx, base, child, seen);
  return done;
}

// Before the game reads its first script.
[[maybe_unused]] const bool g_registered = [] {
  OnQuestion("rb2_levels/", [](PPCContext&, uint8_t*, std::string_view question) { return Answer(question); });
  OnRead([](PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
    if (!REXCVAR_GET(rb2_missing_levels) || (!IsFile(name, "seldiff.dta") && !IsFile(name, "song_select.dta"))) return;
    std::set<uint32_t> seen;
    if (const int done = Patch(ctx, base, script, seen)) {  // config/ has a song_select.dta too
      REXLOG_INFO("[levels] {} tells the levels a song has ({} commands)", name, done);
    }
  });
  return true;
}();

}  // namespace
