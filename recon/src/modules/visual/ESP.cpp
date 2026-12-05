#include "ESP.h"
#include <GL/gl.h>

ESP::ESP() : Module("ESP", Category::Visual) {
    m_renderMode          = addEnum("Mode", {"3D", "2D Internal", "2D External"}, 0, "", 7);
    m_invisibles          = addBool("Invisibles", false, "", 6);
    m_players             = addBool("Players",  true,  "", 0);
    m_playersOutlineColor = addColor("Players Outline Color", 3, 0.0f, 1.0f, 1.0f, 1.0f);
    // Exe 0x140173a3d: hue is xorps xmm3,xmm3 = 0 (opacity 0.3, sat 0.5, vib 1.0 from
    // 0x140447654/0x14044769c/0x140447738); the original serves h 0 s 50 v 100 (probe 2026-12-02).
    m_playersFillColor    = addColor("Players Fill Color",    9, 0.0f, 0.3f, 0.5f, 1.0f);
    setChild(m_playersOutlineColor, m_players);
    setChild(m_playersFillColor,    m_players);
    m_mobs                = addBool("Mobs",    false, "", 1);
    m_mobsColor           = addColor("Mobs Color",    4, 100.0f, 1.0f, 1.0f, 1.0f);
    setChild(m_mobsColor, m_mobs);
    m_animals             = addBool("Animals", false, "", 2);
    m_animalsColor        = addColor("Animals Color", 5, 200.0f, 1.0f, 1.0f, 1.0f);
    setChild(m_animalsColor, m_animals);
}

void ESP::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
