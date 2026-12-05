#include "Throwpot.h"

// Category: Combat (0) -- the original's settings API answers request 25 for this module
// with 0 (dumps/original_probe, 2026-12-02); it sits on the Combat tab.
Throwpot::Throwpot() : Module("Throwpot", Category::Combat) {
    m_keybindOnly = true;  // ctor writes module+0x14 = 1
    m_random      = addBool("Random", false,
                             "Selects random potions on hotbar rather than in order", 1);
    m_scroll      = addBool("Scroll", false,
                             "Scrolls through hotbar rather than instantly switching", 0);
    m_scrollDelay = addInt("Scroll Delay", 25, 1, 100, 1,
                            "Delay between switching slots if scroll option is selected", 1);
    setChild(m_scrollDelay, m_scroll);
    m_delay       = addInt("Delay", 100, 0, 200, 1,
                            "Delay between throwing potions", 0);
    m_type        = addEnum("Type", {"Both", "Pots", "Soup"}, 0, "", 5);
    m_mode        = addEnum("Mode", {"Dynamic", "Single"}, 0,
                             "Dynamic - uses only as many items as needed to heal as much as possible without over-healing\n"
                             "Single - Always uses one item, regardless of health", 6);
}

void Throwpot::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
