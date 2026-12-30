// rb2 - Deluxe: its settings file, and the branches its patches make unconditional (docs/deluxe.md).
//
// Deluxe keeps its options (track speed, colors, modifiers...) in GAME:/dx_settings.milo, that is
// game:\gen\dx_settings.milo_xbox: read when it starts, written when it was missing and when an option changes. The
// game's folder is read-only here, so the write fails and the options are lost on exit. The game opens files with
// CreateFileA, sub_826BE2B8(r3 name, r4 access, r5 share, r6 security, r7 disposition, r8 flags): for that one file the
// hook gives it a name on a writable device of its own, <user data>\deluxe. Until that has a file, reads go to the
// game's folder as before: settings brought from a console are taken over.

#include "deluxe.h"
#include "pro_drums.h"
#include "song_packs.h"

#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/string.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

namespace {

constexpr std::string_view kGameFile = "game:\\gen\\dx_settings.milo_xbox";
constexpr char kOwnFile[] = "rb2dxsettings:\\dx_settings.milo_xbox";
constexpr char kLink[] = "rb2dxsettings:";
constexpr char kDevice[] = "\\Device\\Rb2DeluxeSettings";
constexpr uint32_t kGenericWrite = 0x40000000;

std::filesystem::path g_host_file;  // written once, before the guest starts
std::atomic<bool> g_ready = false;

}  // namespace

namespace rb2 {

void SetUpDeluxeSettings(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root) {
  if (!file_system || user_data_root.empty()) return;
  const auto folder = user_data_root / "deluxe";
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  auto device = std::make_unique<rex::filesystem::HostPathDevice>(kDevice, folder, false);
  if (error || !device->Initialize() || !file_system->RegisterDevice(std::move(device))) {
    REXLOG_WARN("[deluxe] no settings folder {}: Deluxe's options will not be saved", folder.string());
    return;
  }
  file_system->RegisterSymbolicLink(kLink, kDevice);
  g_host_file = folder / "dx_settings.milo_xbox";
  g_ready = true;
}

}  // namespace rb2

REX_EXTERN(__imp__sub_826BE2B8);

namespace {

// The new name in a stack frame of the hook's own, above what the callee may use of its caller's frame.
void OpenAs(PPCContext& ctx, uint8_t* base, std::string_view name) {
  const uint64_t sp = ctx.r1.u64;
  ctx.r1.u64 = sp - 0x100;
  const uint32_t back_chain = _byteswap_ulong(static_cast<uint32_t>(sp));
  std::memcpy(base + ctx.r1.u32, &back_chain, sizeof(back_chain));
  std::memcpy(base + ctx.r1.u32 + 0x80, name.data(), name.size());
  base[ctx.r1.u32 + 0x80 + name.size()] = 0;
  ctx.r3.u64 = ctx.r1.u32 + 0x80;
  __imp__sub_826BE2B8(ctx, base);
  ctx.r1.u64 = sp;
}

}  // namespace

// CreateFileA.
REX_HOOK_RAW(sub_826BE2B8) {
  const char* name = ctx.r3.u32 ? reinterpret_cast<const char*>(base + ctx.r3.u32) : "";
  rb2::NoteSongFileOpened(name);
  if (const char* own = rb2::ProDrumsFile(name)) {
    OpenAs(ctx, base, own);
    return;
  }
  if (const std::string own = rb2::SongPackFile(std::string_view(name, strnlen(name, 256))); !own.empty()) {
    OpenAs(ctx, base, own);
    return;
  }
  if (!g_ready || strnlen(name, kGameFile.size() + 1) != kGameFile.size() ||
      !rex::string::utf8_equal_case(std::string_view(name, kGameFile.size()), kGameFile)) {
    __imp__sub_826BE2B8(ctx, base);
    return;
  }
  const bool writes = (ctx.r4.u32 & kGenericWrite) != 0;
  std::error_code error;
  if (!writes && !std::filesystem::exists(g_host_file, error)) {
    __imp__sub_826BE2B8(ctx, base);
    return;
  }
  REXLOG_INFO("[deluxe] settings {} {}", writes ? "saved to" : "read from", g_host_file.string());
  OpenAs(ctx, base, kOwnFile);
}


// The branches Deluxe's patches make unconditional (rb2_functions.toml).
bool RB2AlwaysJumpHook() { return true; }