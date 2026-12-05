#include "AutoArmor.h"

// CORRECTED 2026-12-02: this file previously declared Delay / Type {Both, Pots, Soup} /
// Mode {Horizontal, Vertical, Scatter} / Mouse control, attributed to exe ctor FUN_14017ce50.
// That ctor is REFILL's: the payload module with the identical shape (id 0x6) selects
// "Splash Potion of Heal" and ItemSoup items according to the Type enum -- pots/soup refill,
// not armour. Those settings now live in misc/Refill.cpp.
//
// AutoArmor's own exe ctor has not been located. Its only strings in the binary are the
// module name and icon ("AutoArmor", "AutoArmor_Small"); no setting name or description
// mentions armour except Nametags' "Shows armor and currently equipped items for players".
// Most likely it has no settings, but that is unverified, so none are declared here.
// Payload counterpart: NONE found. Every payload module id in both registries is now
// identified (0xa turned out to be Nametags), so AutoArmor has no in-game module in this
// LiteDLL.dll build.
AutoArmor::AutoArmor() : Module("AutoArmor", Category::Misc) {}

void AutoArmor::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
