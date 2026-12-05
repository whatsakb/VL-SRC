#include "Search.h"

Search::Search() : Module("Search", Category::Visual) {
    // Settings mirror FUN_14017d7b0. Both bools are created with default byte 0.
    m_overlayMode = addBool("Overlay mode", false,
                             "Draws an external 2D overlay of block locations rather than in your game\n"
                             "Useful for recording/streaming", 0);
    m_onlyCaves   = addBool("Only caves", false,
                             "Only highlights blocks which are exposed to air", 1);
    m_range       = addInt("Range", 50, 1, 100, 1, "Maximum search distance", 0);
    // The 4th entry wraps the "Edit Blocks" feature (FUN_14016cb40), whose button reads
    // "Empty - Click to configure" until blocks are picked: no default blocks.
    m_blocks      = addBlockList("", 100);   // FUN_1400bb150(FUN_1400b9890(mgr, 9)): nameless wrapper, ctx/idx 100
}

void Search::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
