#include "Reach.h"

Reach::Reach() : Module("Reach", Category::Combat) {
    // Settings mirror FUN_14017ca00 construction order
    // Params to FUN_140164850: min=300, max=600 → stored as hundredths → 3.0 to 6.0 blocks
    m_reach              = addRange("Reach", 3.10f, 3.20f, 3.0f, 6.0f, "", 0);
    m_reach->hundredths = true;   // FUN_140164850 float flag = 1
    m_onlyWhileSprinting = addBool("Only while sprinting", false,
                                    "Reach will only be extended while sprinting", 0);
    m_comboMode          = addBool("Combo mode", false,
                                    "Reach distance will start at default (3.0) and\n"
                                    "will increase as you combo a player", 1);
    m_verticalCheck      = addBool("Vertical check", false,
                                    "Disables reach if you are too far above or below the target", 4);
    m_misplace           = addBool("Misplace", false,
                                    "Pulls players towards you rather than increasing reach distance\n"
                                    "Only uses minimum value", 2);
    m_disadvantageMode   = addBool("Disadvantage mode", false,
                                    "Reverses misplace distance, pushing players further away\n"
                                    "Useful for framing players", 3);
    m_reach->singleGate = m_misplace;   // FUN_14017c9e0(range, Misplace) at the ctor
    setChild(m_disadvantageMode, m_misplace);
    // FUN_140170c10 (+0x221 = 1) at 0x14017caf2: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_reach);
}

void Reach::onEnable() {}
void Reach::onDisable() {}

void Reach::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
