// rb2 - the packs of imported songs (docs/song-import.md): each is a source of its own in the song list, with its name and
// its icon.
//
// import_songs writes a package's folder packs: packs.txt with the packs and their songs, and two pictures for each. The
// songs' entries name the pack as their source (game_origin), by which Deluxe's sorting "By location" groups them; here
// the group gets its name (locale.dta), its picture beside the list (the script song_select.dta), and its songs an icon in
// their rows. For those the list asks the SongOfferProvider for a material, by the slot's name: "download" is the arrow
// that all downloaded songs have.

#include "song_packs.h"

#include "game_text.h"
#include "scripts.h"

#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/string.h>

#include <charconv>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

REX_EXTERN(__imp__sub_82589DF0);
REX_EXTERN(sub_822662B0);  // ObjectDir::Find<RndMat>: r3 the directory, r4 a name, r5 whether to complain -> the material

namespace {

using namespace rb2::scripts;

constexpr uint32_t kMainDirectory = 0x82B5C81C;
constexpr uint32_t kProviderRows = 128, kRowSymbol = 4;  // SongOfferProvider's list, by its base UIListProvider
constexpr uint32_t kSongRow = 1, kGroupRow = 2;
constexpr std::string_view kGamePrefix = "game:\\gen\\rb2_pack_", kPictureEnd = "_keep.png_xbox", kIconEnd = ".png_xbox";

struct Pack {
  std::string tag, name;  // the name in the game's letters
  std::string files;      // its pictures' names without their ends, as the guest opens them
};

// Written once, before the guest starts.
std::vector<Pack> g_packs;
std::map<std::string, size_t, std::less<>> g_by_name;  // the packs by their tags and their songs' names

std::vector<uint32_t> g_icons;  // the packs' materials, once the song list's script has made them

const Pack* Find(std::string_view name, size_t& index) {
  const auto found = g_by_name.find(name);
  if (found == g_by_name.end()) return nullptr;
  index = found->second;
  return &g_packs[index];
}

// A name inside a script's quotes.
std::string Quoted(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') {
      out += "\\q";
    } else {
      out += c == '\\' ? '/' : c;
    }
  }
  return out + '"';
}

void ReadPacks(const std::filesystem::path& folder, const std::string& link) {
  std::ifstream file(folder / "packs.txt", std::ios::binary);
  std::string line;
  if (!std::getline(file, line) || line != "rb2 packs 1") return;
  size_t number = 0, current = 0;
  bool known = false;
  while (std::getline(file, line)) {
    if (line.starts_with("pack ")) {
      const size_t tag_end = line.find(' ', 5), sum_end = tag_end == std::string::npos ? tag_end : line.find(' ', tag_end + 1);
      known = sum_end != std::string::npos;
      if (!known) continue;
      const std::string tag = line.substr(5, tag_end - 5), name = line.substr(sum_end + 1);
      // A folder of the same name in two libraries is one pack.
      const auto [at, fresh] = g_by_name.emplace(tag, g_packs.size());
      current = at->second;
      if (fresh) {
        std::string text;
        if (!rb2::GameTextFromUtf8(name, text)) text = name;
        g_packs.push_back({tag, std::move(text), link + "\\" + std::to_string(number)});
      }
      ++number;
    } else if (known && line.starts_with("song ")) {
      g_by_name.emplace(line.substr(5), current);
    }
  }
}

// The song list's details: the picture of a pack's header.
void PatchHeader(PPCContext& ctx, uint8_t* base, uint32_t array) {
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (HoldsArray(Load32(base, node + 4))) PatchHeader(ctx, base, Load32(base, node));
  }
  const uint32_t handler = Child(base, array, "refresh_top");
  if (handler == 0 || Count(base, handler) < 5) return;
  if (!Wrap(ctx, base, handler, Count(base, handler) - 1,
            "{do RB2_ORIGINAL {if {&& {! {song_offer_provider get_setlist_mode}} {song_offer_provider is_header $offer_ix}"
            " {! {song_offer_provider is_subheader $offer_ix}}} {do ($rb2_pack {elem {read_file {sprint \"rb2_packs/\""
            " {song_offer_provider data_symbol $offer_ix}}} 0}) {if {>= $rb2_pack 0}"
            " {album_art.pic set tex_file {sprintf \"GAME:/rb2_pack_%d_keep.png\" $rb2_pack}}}}}}")) {
    REXLOG_WARN("[packs] the song list's script is not as expected: no pictures for the packs");
  }
}

// The icons' materials, made with the song list's panels: the main directory keeps them.
std::string IconScript() {
  std::string script = "{do ";
  for (size_t i = 0; i < g_packs.size(); ++i) {
    const std::string name = "rb2_pack_" + std::to_string(i), tex = "$" + name + "_tex", mat = "$" + name + "_mat";
    script += "{set " + tex + " {new Tex " + name + ".tex}} {" + tex + " set_bitmap \"GAME:/" + name + ".png\"} {set " + mat +
              " {new Mat " + name + ".mat}} {" + mat + " set diffuse_tex " + tex + "} {" + mat + " set blend 3} {" + mat +
              " set z_mode 0} {" + mat + " set use_environ 0} {" + mat + " set prelit 1} {" + mat + " set tex_wrap 0} ";
  }
  return script + "}";
}

uint32_t IconOf(PPCContext& ctx, uint8_t* base, size_t index) {
  if (g_icons.empty()) g_icons.assign(g_packs.size(), UINT32_MAX);
  uint32_t& icon = g_icons[index];
  if (icon != UINT32_MAX) return icon;
  const PPCContext saved = ctx;
  const std::string name = "rb2_pack_" + std::to_string(index) + ".mat";
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  const uint32_t text = ctx.r1.u32 + 0x100;
  std::memcpy(base + text, name.c_str(), name.size() + 1);
  ctx.r3.u64 = Load32(base, kMainDirectory);
  ctx.r4.u64 = text;
  ctx.r5.u64 = 0;
  sub_822662B0(ctx, base);
  icon = ctx.r3.u32;
  ctx = saved;
  if (icon == 0) REXLOG_WARN("[packs] no icon for {}", g_packs[index].tag);
  return icon;
}

[[maybe_unused]] const bool g_registered = [] {
  OnQuestion("rb2_packs/", [](PPCContext&, uint8_t*, std::string_view tag) {
    size_t index = 0;
    return Find(tag, index) ? int32_t(index) : -1;
  });
  OnRead([](PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
    if (g_packs.empty()) return;
    if (IsFile(name, "locale.dta")) {
      for (const Pack& pack : g_packs) Append(ctx, base, script, "(" + pack.tag + " " + Quoted(pack.name) + ")");
    }
    if (IsFile(name, "song_select.dta") && FindNode(base, script, "song_select_details_panel") != 0) {
      PatchHeader(ctx, base, script);
      Append(ctx, base, script, IconScript());
    }
  });
  return true;
}();

}  // namespace

namespace rb2 {

void SetUpSongPacks(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root) {
  if (!file_system || user_data_root.empty()) return;
  std::error_code error;
  int number = 0;
  for (const auto& entry :
       std::filesystem::directory_iterator(user_data_root / "0000000000000000" / "45410869" / "00000002", error)) {
    const auto folder = entry.path() / "packs";
    std::error_code none;
    if (!std::filesystem::exists(folder / "packs.txt", none)) continue;
    const std::string link = "rb2packs" + std::to_string(number) + ":", device_name = "\\Device\\Rb2Packs" + std::to_string(number);
    auto device = std::make_unique<rex::filesystem::HostPathDevice>(device_name, folder, true);
    if (!device->Initialize() || !file_system->RegisterDevice(std::move(device))) continue;
    file_system->RegisterSymbolicLink(link, device_name);
    ReadPacks(folder, link);
    ++number;
  }
  if (!g_packs.empty()) REXLOG_INFO("[packs] {} packs of imported songs", g_packs.size());
}

std::string SongPackFile(std::string_view name) {
  if (g_packs.empty() || name.size() < kGamePrefix.size() ||
      !rex::string::utf8_equal_case(name.substr(0, kGamePrefix.size()), kGamePrefix)) {
    return {};
  }
  const std::string_view rest = name.substr(kGamePrefix.size());
  size_t index = 0;
  const auto [end, failed] = std::from_chars(rest.data(), rest.data() + rest.size(), index);
  if (failed != std::errc() || index >= g_packs.size()) return {};
  const std::string_view kind = rest.substr(size_t(end - rest.data()));
  if (kind != kPictureEnd && kind != kIconEnd) return {};
  return g_packs[index].files + std::string(kind);
}

}  // namespace rb2

// SongOfferProvider's material for a slot of a row: r3 the provider (its base UIListProvider), r5 the row, r6 the slot's
// name -> a material, 0 for none.
REX_HOOK_RAW(sub_82589DF0) {
  const uint32_t provider = ctx.r3.u32, row = ctx.r5.u32, slot = ctx.r6.u32;
  if (g_packs.empty() || Text(base, slot) != "download") {
    __imp__sub_82589DF0(ctx, base);
    return;
  }
  const uint32_t rows = Load32(base, provider + kProviderRows), node = Load32(base, rows + 4 * row);
  const uint32_t kind = Load32(base, node);
  size_t index = 0;
  if ((kind == kSongRow || kind == kGroupRow) && Find(Text(base, Load32(base, node + kRowSymbol)), index)) {
    if (const uint32_t icon = IconOf(ctx, base, index)) {
      ctx.r3.u64 = icon;
      return;
    }
  }
  __imp__sub_82589DF0(ctx, base);
}
