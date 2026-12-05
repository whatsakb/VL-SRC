#include "Scaffold.h"

Scaffold::Scaffold() : Module("Scaffold", Category::Movement) {
    // Settings mirror FUN_14017d490
    m_sneakDelay = addRange("Sneak Delay", 100.0f, 200.0f, 0.0f, 500.0f, "", 0);
    m_whitelist  = addWhitelist("Item whitelist", {"blocks"}, "", 1);
    m_lookCheck  = addBool("Look check", false,
                            "Disable scaffolding if up/down look angle is above set value.\n"
                            "For example 90 degrees would disable if looking directly forward and above.\n"
                            "0 degrees would only function while looking directly downward.", 2);
    m_degrees    = addInt("Degrees", 45, 0, 180, 1, "", 3);
    setChild(m_degrees, m_lookCheck);
    // FUN_140170c10 (+0x221 = 1) at 0x14017d597: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_sneakDelay);
}

void Scaffold::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
