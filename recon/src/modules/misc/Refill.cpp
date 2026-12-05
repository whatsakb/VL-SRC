#include "Refill.h"

// CORRECTED 2026-12-02. The previous note here said Refill's constructor was unrecoverable
// and that "none of its setting names or descriptions appear in the string table". Both
// were wrong: every string below is in the binary, and the ctor decompiles cleanly from the
// devirtualized build as FUN_14017ce50:
//
//   FUN_140180de0(obj, ctx, 0, 0, 200, 100, "Delay", "Delay between moving items")
//       addInt -- argument order (idx, min, max, default) established from Velocity's
//       ctor, where Kite horizontal decodes as idx 3, 100..300, default 120.
//   FUN_140022030(obj, "Type", ctx, 5, {"Both", "Pots", "Soup"})
//   FUN_140022030(obj, "Mode", ctx, 6, {"Horizontal", "Vertical", "Scatter"})
//   FUN_14001c3b0(obj, ctx, 7, "Mouse control", "Moves mouse to interact with items")
//   *(byte*)(this + 0x14) = 1          -- keybind-only module flag (see Module.h)
//
// Defaults the ctor does not pass explicitly: both enums assume option 0, and
// "Mouse control" is false. FUN_14001c3b0 is a bool helper that takes no default argument;
// JumpReset's ctor uses the same helper for "Only while targeting", and the payload's copy
// of that setting (module 0x15, bool idx 2) defaults to 0 -- so the helper yields false.
//
// Payload counterpart = module id 0x6 (ctor FUN_1800e0320): int idx 0 default 100, enum
// idx 5 (3 options), enum idx 6 (3 options), bool idx 7 default false -- exact match. Its
// worker FUN_1800e0ac0 selects hotbar items with
//   (Type == Both || Type == Pots) && FUN_1800fba40(item)   -- name contains "Splash Potion of Heal"
//   (Type == Both || Type == Soup) && FUN_1800fbfd0(item)   -- IsInstanceOf ItemSoup
// which is what refilling pots/soup means. Payload id 6 had been labelled "AutoArmor"
// because the exe recon had put THIS ctor under AutoArmor; both labels are now corrected.
//
// Defaults: the payload confirms int 100 and bool false, and enum option 0 for both enums.
// Category: Combat (0) -- the original's settings API answers request 25 for this module
// with 0 (dumps/original_probe, 2026-12-02); it sits on the Combat tab.
Refill::Refill() : Module("Refill", Category::Combat) {
    m_keybindOnly  = true;   // ctor writes module+0x14 = 1
    m_delay        = addInt("Delay", 100, 0, 200, 1, "Delay between moving items", 0);
    m_type         = addEnum("Type", {"Both", "Pots", "Soup"}, 0, "", 5);
    m_mode         = addEnum("Mode", {"Horizontal", "Vertical", "Scatter"}, 0, "", 6);
    m_mouseControl = addBool("Mouse control", false, "Moves mouse to interact with items", 7);
}

void Refill::onUpdate() {
    if (!m_enabled) return;
}
