#include "Nametags.h"

Nametags::Nametags() : Module("Nametags", Category::Visual) {
    // Settings from FUN_1401798c0 — exact names/indices/descriptions/defaults.
    // VERIFIED 2026-12-02 against the payload: module id 0xa, whose ctor FUN_180029250 is one
    // ~660 KB function (0x180029250-0x1800ce288, a huge state initialiser Ghidra could not
    // decompile) that builds these 12 settings at its very tail (0x1800cdbae on): bool 0,1,
    // enum 9 (2 options), bool 8, bool 2, bool 3=TRUE, bool 4,5,6,7, bool 10=TRUE, int 0=100,
    // with two FUN_180017550 links (Display and Absorbtion under Health). 12/12 match on type,
    // idx and default. Variant A's reduced registry builds only Health, Display, Distance.
    m_invisibles  = addBool("Invisibles",   false,
                             "Draws nametags for invisible entities", 0);
    m_health      = addBool("Health",       false, "Shows entity health", 1);
    m_display     = addEnum("Display",      {"Text", "Graphical"}, 0,
                             "How health is displayed\n"
                             "Text - Health shown as a number\n"
                             "Graphical - Health shown as bars above nametag", 9);
    setChild(m_display, m_health);
    m_absorbtion  = addBool("Absorbtion",   false, "Shows absorbtion hearts", 8);
    setChild(m_absorbtion, m_health);
    m_distance    = addBool("Distance",     false, "Shows distance to entity", 2);
    m_equipment   = addBool("Equipment",    false,
                             "Shows armor and currently equipped items for players", 6);
    m_players     = addBool("Players",      true,  "Draws nametags for players", 3);
    m_mobs        = addBool("Mobs",         false, "Draws nametags for hostile mobs", 4);
    m_animals     = addBool("Animals",      false,
                             "Draws nametags for passive/neutral mobs", 5);
    m_overlayMode = addBool("Overlay mode", false,
                             "Draws an external 2D overlay of nametags rather than in your game\n"
                             "Useful for recording/streaming\n"
                             "*Some nametag options may not work in this mode", 7);
    m_size        = addInt("Size", 100, 10, 200, 1, "Size of nametags", 0);
    // float-display flag: the original serves "Size","Size100",10,200,flag 1,100 (probe)
    m_size->floatFlag = true;
    m_autoScale   = addBool("Auto scale",   true,
                             "Scales accoring to distance", 10);
    // FUN_140170c10 (+0x221 = 1) at 0x14017a1f1: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_health); keep(m_display); keep(m_distance);
}

void Nametags::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
