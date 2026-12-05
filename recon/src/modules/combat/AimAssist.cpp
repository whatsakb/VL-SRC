#include "AimAssist.h"

AimAssist::AimAssist() : Module("AimAssist", Category::Combat) {
    // Registration order matches FUN_1400b7f20 call sequence in FUN_140170c30
    m_horizontalSpeed  = addInt("Horizontal Speed", 50, 1, 100, 1, "Horizontal aim speed", 0);
    m_vertical         = addBool("Vertical", false, "Aims vertically", 4);
    m_verticalSpeed    = addInt("Vertical Speed", 50, 1, 100, 1, "Vertical aim speed", 3);
    setChild(m_verticalSpeed, m_vertical);
    // min=0 max=800 lo=0 hi=500 (hundredths of a block). The constructor overwrites
    // the description after building, so the shipped text is the second string.
    m_distance         = addRange("Distance", 0.0f, 5.0f, 0.0f, 8.0f,
                                   "Maximum distance to aim at targets", 1);
    m_distance->hundredths = true;   // FUN_140164850 float flag = 1
    m_distance->precision = 1;       // FUN_140164850 param 11 (0x140170c30)
    m_maxAngle         = addInt("Max Angle", 100, 1, 360, 1, "Maximium angle to aim at targets", 2);
    m_clickAim         = addBool("Click Aim", false,
                                  "Only aims while holding left click\nIntended for use with autoclicker", 0);
    m_breakBlocks      = addBool("Break blocks", false,
                                  "Prevents AimAssist from working while breaking a block", 0xb);
    m_whitelist        = addWhitelist("Item whitelist", {"swords", "axes"}, "", 6);
    m_targetPriority   = addEnum("Target priority", {"FOV", "Distance"}, 0,
                                  "FOV - Finds target closest to mouse cursor\n"
                                  "Distance - Finds target with nearest distance", 0xc);
    m_invisibles       = addBool("Invisibles", false, "Aims at invisible targets", 3);
    m_throughWalls     = addBool("Through walls", true, "Aims at targets behind walls", 5);
    m_teamsByColor     = addBool("Teams by color", false,
                                  "Ignores players with selected team color", 8);
    m_autoDetectTeam   = addBool("Auto-detect", true, "Automatically detects your team color", 10);
    setChild(m_autoDetectTeam, m_teamsByColor);
    m_teamColor        = addChatColor("Team Color", "", 9);  // FUN_140022c60
    setChild(m_teamColor, m_teamsByColor);
    m_teamsByServer    = addBool("Teams by server", false,
                                  "Ignores players based on team designation according to server", 2);
    // "Targeting options": group container FUN_140025dc0(obj 0x638, "Targeting options"
    // 0x14043cbd0, ctx 0x64, idx 0x64, list) at 0x140171982, registered (FUN_1400b7f20) at
    // 0x1401719cd after Teams by server. The list (built at 0x140171873..0x1401718b5, converted
    // by FUN_140171ad0) is, in order: Target priority, Invisibles, Through walls, Teams by
    // color, Teams by server. Those stay ordinary module settings (own keys, saves, syncs);
    // the group only re-parents them (+0x228) and lists them (+0x630). Live registry
    // (registry_live_2026-12-03.json j15): type 0, vtable 0x140442f18, key
    // "Targeting options100100". The payload ctor FUN_180017820 has no counterpart.
    m_targetingOptions  = addGroup("Targeting options", 100, 100,
                                   { m_targetPriority, m_invisibles, m_throughWalls,
                                     m_teamsByColor, m_teamsByServer });
    m_aimWhileOnTarget  = addBool("Aim while on target", false,
                                   "Aims to nearest point on target", 6);
    // FUN_140170c10 (+0x221 = 1) at 0x140171a6e: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_distance); keep(m_horizontalSpeed); keep(m_clickAim); keep(m_maxAngle);
}

void AimAssist::onEnable() {}
void AimAssist::onDisable() {}

void AimAssist::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
