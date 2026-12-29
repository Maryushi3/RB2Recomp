// rb2 - songs without audio of their own for each instrument: one stereo mix, as Clone Hero's and
// YARG's songs often have. Their songs.dta names the parts with empty channel lists: (tracks ((drum ()) (guitar ()))).
//
// For an instrument the game makes a map of its channels (sub_826942C8: r3 the drums' kit of submixes, r4 the list, r5
// whether the map is a plain one). The drums' map tells kick, snare and cymbals apart by the list's first entry, which an
// empty list does not have: the game crashed. Such drums get the plain map, as the guitar does. The chart's [mix ...] texts
// (sub_82673280: r3 the instrument's track, +76 its entry in songs.dta) would replace that map with a divided one, and are
// passed over; what src/pro_drums.cpp reads from them (disco flip) is not affected.

#include <rex/hook.h>

#include <cstdint>

REX_EXTERN(__imp__sub_826942C8);
REX_EXTERN(__imp__sub_82673280);

namespace {

uint32_t Load32(const uint8_t* base, uint32_t at) {
  return uint32_t(base[at]) << 24 | uint32_t(base[at + 1]) << 16 | uint32_t(base[at + 2]) << 8 | base[at + 3];
}

// A DataArray without nodes: +0 its nodes, 8 bytes each, +8 their number, 16 bits.
bool Empty(const uint8_t* base, uint32_t list) { return list != 0 && base[list + 8] == 0 && base[list + 9] == 0; }

}  // namespace

REX_HOOK_RAW(sub_826942C8) {
  if (Empty(base, ctx.r4.u32)) ctx.r5.u64 = 1;
  __imp__sub_826942C8(ctx, base);
}

REX_HOOK_RAW(sub_82673280) {
  const uint32_t entry = Load32(base, ctx.r3.u32 + 76);  // (drum (0 1 ...)): the list is the second node
  if (entry != 0 && base[entry + 9] == 2 && Load32(base, Load32(base, entry) + 12) == 16 &&
      Empty(base, Load32(base, Load32(base, entry) + 8))) {
    return;
  }
  __imp__sub_82673280(ctx, base);
}
