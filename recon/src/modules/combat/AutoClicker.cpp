#include "AutoClicker.h"

AutoClicker::AutoClicker() : Module("AutoClicker", Category::Combat) {
    m_cps           = addRange("CPS", 7.0f, 13.0f, 1.0f, 20.0f, "", 0);
    m_randomization = addEnum("Randomization", {"Normal", "Extra", "Extra+"}, 0, "", 13);
    m_holdToClick   = addBool("Hold to click", true,
                               "Disable to click without requiring that the mouse be held.\n"
                               "Traditionally has always been enabled", 9);
    m_blockhit      = addBool("Blockhit", false, "", 6);
    m_blockhitMode  = addEnum("Blockhit mode", {"Manual", "Auto"}, 0,
                               "Manual - Blockhit by holding both left and right mouse buttons\n"
                               "Automatic - Blockhitting is done automatically when determined necessary",
                               7);
    setChild(m_blockhitMode, m_blockhit);
    m_inventoryFill = addBool("Inventory fill", false,
                               "Allows you to autoclick while in an inventory", 3);
    m_breakBlocks   = addBool("Break blocks", false,
                               "Allows you to break blocks with autoclicker", 4);
    m_trigger       = addBool("Trigger", false,
                               "Only clicks when you are hovering a target", 10);
    m_comboAssist   = addBool("Combo assist", false,
                               "Only clicks when necessary depending on characteristics of target", 11);
    m_whitelist     = addWhitelist("Item whitelist", {"swords", "axes"}, "", 5);
    m_jitter        = addBool("Jitter", false,
                               "Visually shakes mouse while clicking. For recording purposes", 12);
    // FUN_140170c10 (+0x221 = 1) at 0x1401726c6: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_cps); keep(m_inventoryFill); keep(m_breakBlocks); keep(m_whitelist);
}

void AutoClicker::onEnable() {}
void AutoClicker::onDisable() {}

void AutoClicker::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
