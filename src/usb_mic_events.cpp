// rb2 - the USB microphone library's events cleared as the console clears them (docs/microphone.md), for Deluxe's
// executable, whose title update has a newer library than the disc's (the disc's one request function, sub_829575D0,
// is not there).
//
// Every request goes through sub_829976B0(r3 = B, r4 = R) (MicDeviceRequest) or sub_829975F8 (the same for
// RmcDeviceRequest, the wireless microphones). R is one of 16 request blocks of 132 bytes; +0 the caller's XOVERLAPPED,
// or 0 for a request that waits for its end in place.
//   - The microphone's reads have an XOVERLAPPED with a completion routine (sub_822BA718, which hands the samples to the
//     singer and reads again): no event, nothing to clear. The disc's game polled events instead and heard silence.
//   - A request with an XOVERLAPPED and an event: sub_82996BC8 takes the event into R + 20 and clears it by writing 0
//     to the KEVENT's SignalState.
//   - A request that waits in place (the microphone's sample rates and volume): the KEVENT at R + 4, initialized the
//     first time (R + 32 set) and cleared by writing R + 8 = 0 each time after; sub_82996800 waits for it.
// The runtime keeps an event's state in its host event, so the writes clear nothing: once a block has been used, a later
// request on it no longer waits and reads its answer before it has come. The hook clears the event through the kernel
// (KeResetEvent, NtClearEvent) before the library runs the request; the library's own writes then change nothing.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc/context.h>

#include <cstdint>
#include <cstring>

REXCVAR_DEFINE_BOOL(rb2_usb_mic_events, true, "RB2",
                    "The USB microphone library's events cleared through the kernel before each request (false: the "
                    "library's own writes, which leave them set: the game reads silence from the microphone)");

namespace {

// A request block (R).
constexpr uint32_t kRequestOverlapped = 0;   // The caller's XOVERLAPPED, 0: the request waits in place.
constexpr uint32_t kRequestEvent = 4;        // The KEVENT a request that waits in place waits for.
constexpr uint32_t kRequestEventReady = 32;  // Not 0 once that KEVENT has been initialized.
// An XOVERLAPPED.
constexpr uint32_t kOverlappedEvent = 12;
constexpr uint32_t kOverlappedRoutine = 16;  // A completion routine (an APC) instead of the event.

uint32_t LoadWord(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return _byteswap_ulong(value);
}

}  // namespace

REX_EXTERN(__imp__sub_829976B0);
REX_EXTERN(__imp__sub_829975F8);
REX_EXTERN(__imp__KeResetEvent);
REX_EXTERN(__imp__NtClearEvent);

namespace {

// Before a request (r3 = B, r4 = R): its event not set.
void ClearRequestEvent(PPCContext& ctx, uint8_t* base) {
  if (!REXCVAR_GET(rb2_usb_mic_events)) return;
  const uint32_t block = ctx.r3.u32;
  const uint32_t request = ctx.r4.u32;
  const uint32_t overlapped = LoadWord(base, request + kRequestOverlapped);
  if (!overlapped) {
    if (LoadWord(base, request + kRequestEventReady) != 0) {
      ctx.r3.u64 = request + kRequestEvent;
      __imp__KeResetEvent(ctx, base);
    }
  } else if (LoadWord(base, overlapped + kOverlappedRoutine) == 0) {
    const uint32_t event = LoadWord(base, overlapped + kOverlappedEvent);
    if (event) {
      ctx.r3.u64 = event;
      __imp__NtClearEvent(ctx, base);
    }
  }
  ctx.r3.u64 = block;
  ctx.r4.u64 = request;
}

}  // namespace

// One request to a USB microphone.
REX_HOOK_RAW(sub_829976B0) {
  ClearRequestEvent(ctx, base);
  __imp__sub_829976B0(ctx, base);
}

// One request to a wireless microphone.
REX_HOOK_RAW(sub_829975F8) {
  ClearRequestEvent(ctx, base);
  __imp__sub_829975F8(ctx, base);
}