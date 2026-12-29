// rb2 - songs without audio of their own for each instrument: one stereo mix, as Clone Hero's and
// YARG's songs often have. Their songs.dta names the parts with empty channel lists: (tracks ((drum ()) (guitar ()))).
//
// For an instrument the game makes a map of its channels (sub_826942C8: r3 the drums' kit of submixes, r4 the list, r5
// whether the map is a plain one). The drums' map tells kick, snare and cymbals apart by the list's first entry, which an
// empty list does not have: the game crashed. Such drums get the plain map, as the guitar does. Their .mid must not have
// [mix ...] texts, which replace the map with a divided one.

#include <rex/hook.h>

#include <cstdint>

REX_EXTERN(__imp__sub_826942C8);

REX_HOOK_RAW(sub_826942C8) {
  constexpr uint32_t kArraySize = 8;  // DataArray: the number of its nodes, 16 bits
  const uint8_t* list = base + ctx.r4.u32;
  if (ctx.r4.u32 != 0 && list[kArraySize] == 0 && list[kArraySize + 1] == 0) ctx.r5.u64 = 1;
  __imp__sub_826942C8(ctx, base);
}
