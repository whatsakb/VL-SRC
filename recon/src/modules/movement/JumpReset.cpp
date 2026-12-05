#include "JumpReset.h"

// Settings recovered 2026-12-02 (the recon was an empty stub). Exe ctor FUN_140174d10:
//   FUN_140180de0(obj, ctx, 1, 0, 100, 30, "Chance",
//                 "Chance that your knockback will be reduced upon taking knockback")
//   FUN_14001c3b0(obj, ctx, 2, "Only while targeting",
//                 "Only reduces knockback while you are facing a target")
// Both description strings are shared with Velocity (the linker deduplicated them), which is
// why this module's ctor was easy to miss -- it has no string of its own.
// Note the indices start at 1: int 1 and bool 2, with nothing at 0 in either kind.
//
// Cross-checked payload-side: LiteDLL.dll module id 0x15 builds exactly int idx 1 default 30
// and bool idx 2 default false. Exact match -> 0x15 = JumpReset. The payload's false also
// settles what the default-less bool helper FUN_14001c3b0 produces.
// Category: Combat (0) -- the original's settings API answers request 25 for this module
// with 0 (dumps/original_probe, 2026-12-02); it sits on the Combat tab.
JumpReset::JumpReset() : Module("JumpReset", Category::Combat) {
    m_chance = addInt("Chance", 30, 0, 100, 1,
                      "Chance that your knockback will be reduced upon taking knockback", 1);
    m_onlyWhileTargeting = addBool("Only while targeting", false,
                                   "Only reduces knockback while you are facing a target", 2);
}

void JumpReset::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
