#include "Hitboxes.h"
#include <GL/gl.h>

// Category: Combat (0) -- the original's settings API answers request 25 for this module
// with 0 (dumps/original_probe, 2026-12-02); it sits on the Combat tab.
Hitboxes::Hitboxes() : Module("Hitboxes", Category::Combat) {
    // VERIFIED 2026-12-02 against both binaries. Exe ctor FUN_140174630:
    //   FUN_140180ba0(obj, ctx, 0, 0, 100, 35, "Expand", 1, 2)   (no description passed)
    // FUN_140180ba0 is an int helper distinct from addInt (FUN_140180de0); its trailing
    // (1, 2) arguments are not yet identified -- possibly step/display flags.
    // Payload: LiteDLL.dll module id 0x11 builds exactly int idx 0 default 35 -> 0x11 = Hitboxes.
    m_expand = addInt("Expand", 35, 0, 100, 1, "", 0);
    // The (1, 2) tail sets the float-display flag: the original serves Expand as
    // "Expand","Expand170",0,100,flag 1,35 (settings-API probe, 2026-12-02).
    m_expand->floatFlag = true;
    // The trailing 2 is the precision (+0x24c, format "%.2f" at +0x250). dynamic:
    // dumps/original_probe/registry_live_2026-12-03.json (Expand i24c 2, fmt250 "%.2f").
    m_expand->precision = 2;
}

void Hitboxes::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
