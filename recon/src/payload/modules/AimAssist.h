#pragma once
// Payload-side AimAssist (module 0x2) -- see AimAssist.cpp for provenance. Settings in globals
// DAT_1802d7010..DAT_1802d7098; per-tick state in DAT_1802d6f90..DAT_1802d7008 (file-static in
// AimAssist.cpp, mirroring the original's globals).
#include "../PayloadModule.h"

namespace payload {

class AimAssist : public PayloadModule {
public:
    AimAssist();

    // vtable slot 0, FUN_1800181f0: targeting + aim accumulation. Called about every 1 ms from
    // the app's own worker thread FUN_180171c30 (see the note at the end of AimAssist.cpp).
    void onSlot0(JNIEnv* env) override;
    // vtable slot 13, FUN_18001a570: applies the queued rotation (RenderTickEvent START).
    void onRenderTickStart(JNIEnv* env) override;

private:
    // bools (own index space)
    Setting m_clickAim, m_teamsByServer, m_invisibles, m_vertical, m_throughWalls,
            m_aimWhileOnTarget, m_teamsByColor, m_autoDetect, m_breakBlocks;
    // ints (own index space -- int idx 0 colliding with bool idx 0 is correct)
    Setting m_horizontalSpeed, m_maxAngle, m_verticalSpeed;
    // composites
    Setting m_distance;        // range idx 1, 0..5000, floatFlag 1 (FUN_1801645e0(p,1,0,5000,1))
    Setting m_whitelist;       // item whitelist idx 6 (FUN_1800ff260)
    Setting m_targetPriority;  // enum idx 0xc, option 0 = "FOV"
    Setting m_teamColor;       // chatColor idx 9 (FUN_1800f1410), selected index at +0x264
};

} // namespace payload
