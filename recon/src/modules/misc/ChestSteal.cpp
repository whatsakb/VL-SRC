#include "ChestSteal.h"

ChestSteal::ChestSteal() : Module("ChestSteal", Category::Misc) {
    // Settings mirror FUN_1401732e0
    m_checkInMenu = addBool("Check in menu", false,
                             "Attempts to check if inventory is a menu rather than chest\n"
                             "May not work on all servers", 0);
    m_keepOpen    = addBool("Keep open",   false, "Keeps chest open after moving items", 2);
    m_randomOrder = addBool("Shuffle",     false, "Takes items in a random order", 3);
    m_delay       = addRange("Delay", 150.0f, 200.0f, 0.0f, 300.0f, "", 4);
    m_blacklist   = addWhitelist("Blacklisted items", {}, "", 5);
}

void ChestSteal::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
