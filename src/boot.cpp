// rb2 - the game's main loop, started from its own exception filter (docs/boot-exception-filter.md).
//
// main (sub_821E3C98) builds the App (sub_821E0958 on its stack) and passes it to sub_821E0698, which:
//   - keeps the App at 0x82AAFFA0,
//   - makes sub_821E0670 the top-level exception filter through sub_826BA780 (the XDK's SetUnhandledExceptionFilter,
//     statically linked: the filter kept at 0x82B7CC48, the previous one returned),
//   - writes 1 to address 0 (li r10,1; stw r10,0(r0) at 0x821E06C0): an access violation on purpose,
//   - and only after it would keep the previous filter at 0x82AAFFA8.
// On the console the kernel hands that exception to the filter. sub_821E0670 puts the previous filter back
// (sub_826BA780 with [0x82AAFFA8], still 0 then: its store comes after the faulting one) and calls sub_821E0378 with
// the App, the game's main loop, which never returns: the whole game runs inside the exception filter.
//
// The SDK does not deliver a guest access violation to the game: the filter is the game's own code, and xam's
// SetUnhandledExceptionFilter export is not what it calls. So the write ended the game a few seconds after its start
// ("Unhandled guest access violation: write of guest 0x00000000", lr 0x821E06BC, main's frame on the stack).
//
// This hook replaces sub_821E0698 with what the console does, without the fault: it keeps the App where sub_821E0698
// does and runs the filter's body itself, on the same thread and stack. The filter is never installed (on the console
// it is removed again before the main loop starts), and [0x82AAFFA8] stays 0, as it is there. No switch: without it
// the game cannot start.

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>

#include <cstdint>
#include <cstring>

namespace {

// sub_821E0698's global: the App the filter passes to the main loop.
constexpr uint32_t kFilterApp = 0x82AAFFA0;

void StoreWord(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, 4);
}

}  // namespace

REX_EXTERN(__imp__sub_821E0670);

// sub_821E0698, r3 = the App (main's local). sub_821E0670, the filter, reads nothing of its argument (the exception
// pointers on the console): the previous filter and the App from its two globals.
REX_HOOK_RAW(sub_821E0698) {
  REXLOG_INFO("[boot] the main loop started as the game's exception filter would (App at 0x{:08X})", ctx.r3.u32);
  StoreWord(base, kFilterApp, ctx.r3.u32);
  __imp__sub_821E0670(ctx, base);
}
