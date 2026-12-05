#include "RightClicker.h"

RightClicker::RightClicker() : Module("RightClicker", Category::Combat) {
    m_clickType       = addEnum("Click type", {"Clicker", "FastPlace"}, 0,
                                 "Clicker - Clicks your mouse\n"
                                 "FastPlace - Reduces internal Minecraft delay between clicks", 10);
    m_randomization   = addEnum("Randomization", {"Normal", "Extra", "Extra+"}, 0, "", 0xd);
    m_holdToClick     = addBool("Hold to click", true,
                                 "Disable to click without requiring that the mouse be held.\n"
                                 "Traditionally has always been enabled", 9);
    m_cps             = addRange("CPS", 7.0f, 13.0f, 1.0f, 20.0f, "", 1);
    m_whitelist       = addWhitelist("Item whitelist", {"blocks"}, "", 6);
    m_startDelay      = addInt("Start Delay", 0, 0, 1000, 1,
                                "Delay after clicking button until the auto-clicker will begin to function", 8);
    m_jitter          = addBool("Jitter", false,
                                 "Visually shakes mouse while clicking. For recording purposes", 0xc);
    m_blockPlaceDelay = addInt("Block place delay", 1, 0, 4, 1, "", 0xb);

    // FUN_140022c10: each setting below is shown only for one "Click type" option.
    // Clicker = option 0, FastPlace = option 1.
    setEnumChild(m_holdToClick,     m_clickType, 0);
    setEnumChild(m_cps,             m_clickType, 0);
    setEnumChild(m_startDelay,      m_clickType, 0);
    setEnumChild(m_randomization,   m_clickType, 0);
    setEnumChild(m_jitter,          m_clickType, 0);
    setEnumChild(m_blockPlaceDelay, m_clickType, 1);
    // FUN_140170c10 (+0x221 = 1) at 0x1401730a8: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_cps); keep(m_whitelist);
}

void RightClicker::onEnable() {}
void RightClicker::onDisable() {}

void RightClicker::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
