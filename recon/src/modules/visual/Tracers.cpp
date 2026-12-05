#include "Tracers.h"
#include <GL/gl.h>

Tracers::Tracers() : Module("Tracers", Category::Visual) {
    // Settings from FUN_14017fd10 — exact names/indices/descriptions from binary
    // Description typo "tacers" and "entites" is preserved verbatim from the binary string.
    m_invisibles        = addBool("Invisibles", true,
                                   "Draws tacers to invisible entites", 0);
    // Built with ctx 0, not the module id (0x14017fd95 xor edx,edx): the original's key for
    // it is "Invisibles00" (settings-API probe, 2026-12-02).
    m_invisibles->keyCtx = 0;
    m_players           = addBool("Players", true,  "", 1);
    m_mobs              = addBool("Mobs",    false, "", 2);
    m_animals           = addBool("Animals", false, "", 3);
    // HSV defaults from binary: Players=hue 0°→red, Mobs=hue 100°→yellow-green, Animals=hue 200°→sky-blue
    m_playersColor      = addColor("Players Color",  5, 0.0f,   1.0f, 1.0f, 1.0f);
    setChild(m_playersColor, m_players);
    m_mobsColor         = addColor("Mobs Color",     6, 100.0f, 1.0f, 1.0f, 1.0f);
    setChild(m_mobsColor,    m_mobs);
    m_animalsColor      = addColor("Animals Color",  7, 200.0f, 1.0f, 1.0f, 1.0f);
    setChild(m_animalsColor, m_animals);
    // CORRECTED 2026-12-02: default is FALSE, not true. The exe ctor FUN_14017fd10 passes
    // `in_stack_fffffffffffffef0 & 0xffffff00` as the default; the mask explicitly zeroes the
    // low byte that carries the bool, so it is false. (Contrast "Invisibles" above, which
    // passes CONCAT31(..., 1) = true.) Independently confirmed payload-side: LiteDLL.dll
    // FUN_1800e94f0 sets DAT_1802f5fd0 + 0x240 = 0 for idx 4. Both binaries agree.
    m_highlightFocusing = addBool("Highlight if focusing", false,
                                   "If entity is looking at you their tracer will be highlighted", 4);
}

void Tracers::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
