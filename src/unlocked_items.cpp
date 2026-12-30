// rb2 - every outfit, instrument and accessory unlocked (docs/unlocked-items.md).
//
// A character owns a list of items (category, outfit). One function says whether an item is in it, and the shop, the closet
// and the scripts (has_outfit) all ask it: what is owned is worn without paying, and the closet lists it, also what only the
// tour gives. With rb2_unlock_items it says yes. The list itself stays as it is, and so does the save. The two that add to the
// list, the tour's rewards and a new character's first clothes, are still told what is in it, or they would add nothing.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc/context.h>

REXCVAR_DEFINE_BOOL(rb2_unlock_items, false, "RB2",
                    "Every outfit, instrument and accessory of the shop and the tour is free to wear");

REX_EXTERN(__imp__sub_824DD368);
REX_EXTERN(__imp__sub_824EBD50);
REX_EXTERN(__imp__sub_825058E0);

namespace {

thread_local int t_as_owned = 0;

struct AsOwned {
  AsOwned() { ++t_as_owned; }
  ~AsOwned() { --t_as_owned; }
};

}  // namespace

// TourChar: whether it owns an outfit (r4 the category, r5 the outfit).
REX_HOOK_RAW(sub_824DD368) {
  __imp__sub_824DD368(ctx, base);
  if (t_as_owned == 0 && REXCVAR_GET(rb2_unlock_items)) ctx.r3.u64 = 1;
}

// The tour's rewards.
REX_HOOK_RAW(sub_824EBD50) {
  const AsOwned as_owned;
  __imp__sub_824EBD50(ctx, base);
}

// A new character's first clothes.
REX_HOOK_RAW(sub_825058E0) {
  const AsOwned as_owned;
  __imp__sub_825058E0(ctx, base);
}
