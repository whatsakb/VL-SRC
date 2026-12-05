#include "Sprint.h"

// Payload counterpart = module id 0xb (identified 2026-12-02): it builds NO settings, and its
// client-tick hook FUN_1800e5590 reads Minecraft.gameSettings.keyBindSprint and, when the
// player's sprint flag (Entity.getFlag(3)) is clear, marks that key as pressed. No setting
// strings for Sprint exist in the exe either, so the empty settings list is now verified
// from both sides rather than just unrecovered.
// Category: Combat (0). dynamic: dumps/original_probe/registry_live_2026-12-03.json -- the
// entry's +0x4a8 reads 0 (a ctor-set field, not user state); the recon had Movement (= 2,
// Utility tab).
Sprint::Sprint() : Module("Sprint", Category::Combat) {}

void Sprint::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
