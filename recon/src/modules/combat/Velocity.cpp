#include "Velocity.h"

Velocity::Velocity() : Module("Velocity", Category::Combat) {
    // Settings from FUN_1401802e0 — exact idx/defaults/min/max from decompiled args
    m_onlyWhileTargeting = addBool("Only while targeting", false,
                                    "Only reduces knockback while you are facing a target", 1);
    m_horizontal       = addInt("Horizontal", 90, 0, 100, 1,
                                 "Horizontal knockback percentage\nThe lower the value the less knock back you take", 0);
    m_vertical         = addInt("Vertical",   100, 0, 100, 1,
                                 "Vertical knockback percentage\nThe lower the value the less knock back you take", 1);
    m_chance           = addInt("Chance",     90, 0, 100, 1,
                                 "Chance that your knockback will be reduced upon taking knockback", 2);
    m_tickDelay        = addInt("Tick delay",  1, 0, 20, 1,
                                 "Delay in ticks before velocity takes affect", 5);
    m_kiteMode         = addBool("Kite mode", false,
                                  "When hit from behind you will take increased knockback, rather than reduced", 0);
    m_kiteHorizontal   = addInt("Kite horizontal", 120, 100, 300, 1,
                                 "Horizontal knockback while kite mode is active", 3);
    m_kiteVertical     = addInt("Kite vertical",   120, 100, 300, 1,
                                 "Vertical knockback while kite mode is active", 4);
    setChild(m_kiteHorizontal, m_kiteMode);
    setChild(m_kiteVertical,   m_kiteMode);
    // FUN_140170c10 (+0x221 = 1) at 0x14018089e: read by the prune FUN_1400ba340 and the tooltip gate FUN_140034570.
    keep(m_horizontal); keep(m_vertical); keep(m_chance);
}

void Velocity::onEnable() {}
void Velocity::onDisable() {}

void Velocity::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
