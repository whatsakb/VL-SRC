#pragma once
// Payload-side Reach (id 3). ctor FUN_1800db180, vtable 0x1801daa18. See Reach.cpp.
#include "../PayloadModule.h"
#include <map>

namespace payload {

class Reach : public PayloadModule {
public:
    Reach();

    void onDisableJni(JNIEnv* env) override;        // slot 3  FUN_1800df980 -- clears the misplace map
    void onMouseEvent(JNIEnv* env) override;        // slot 5  FUN_1800dc220 -> FUN_1800db620
    void onClientTick(JNIEnv* env) override;        // slot 10 FUN_1800dde30 -- misplace: compute + move boxes
    void onClientTick2(JNIEnv* env) override;       // slot 11 FUN_1800df350 -- misplace: restore boxes
    void onRenderTickStart(JNIEnv* env) override;   // slot 13 FUN_1800dc230 -- misplace: render shifted
    void onRenderTick(JNIEnv* env) override;        // slot 14 FUN_1800dcc40 -- misplace: restore
    // slot 18 FUN_1800df950: variant A profiler-section callback; runs update() on "gameMode".
    // The base class has no slot 18 yet (see report); kept as a plain method.
    void onProfilerSection(JNIEnv* env, const char* section) override;

    // DAT_1801f0338: the reach rolled by the last update(), read by Hitboxes. Initial 3.0.
    static double s_reach;
    static Reach* s_instance;
    bool misplace() const { return m_misplace.bValue; }

private:
    void update(JNIEnv* env);                       // FUN_1800db620

    // Misplace record, 0x98-byte map node value keyed by entity id (std::map DAT_1802e2838).
    struct Shift {
        double x = 0, z = 0, lastX = 0, lastZ = 0;            // +0x08 .. +0x20 real
        double sx = 0, sz = 0, sLastX = 0, sLastZ = 0;        // +0x28 .. +0x40 shifted
        double prevSx = 0, prevSz = 0;                        // +0x48 +0x50 last applied shift
        double chaseX = 0, chaseZ = 0, sChaseX = 0, sChaseZ = 0;   // +0x58 .. +0x70 cape
        double prevChaseX = 0, prevChaseZ = 0;                // +0x78 +0x80 (stored, unused)
        double hitDx = 0, hitDz = 0;                          // +0x88 +0x90 sx - posX, sz - posZ
    };
    std::map<int, Shift> m_shift;
    void capture(JNIEnv* env, jobject e, Shift& s);

    // FUN_1800dd340 (version 0xd only, called at the end of slot 11).
    void relocateParticles(JNIEnv* env);
    std::map<int, int> m_particleSeen;   // DAT_1802e2848: particle entity id -> age (ticks)

    // --- combo state (globals in the original) --------------------------------------
    float     m_comboReach = 0.0f;   // DAT_1802d7108 (.bss, zero; set to 3.0f by the first update())
    int       m_lastTarget = 0;      // DAT_1802d710c
    bool      m_comboing   = false;  // DAT_1802d6f05
    bool      m_hitLanded  = false;  // DAT_1802d6f04
    long long m_comboClock = 0;      // *DAT_1802e2810, milliseconds (ctor sets now, as FUN_180001f00)

    // --- settings (ctor order) -------------------------------------------------------
    Setting m_onlyWhileSprinting;    // bool idx 0  false  DAT_1802d7128
    Setting m_comboMode;             // bool idx 1  false  DAT_1802d7130
    Setting m_misplace;              // bool idx 2  false  DAT_1802d7118
    Setting m_disadvantage;          // bool idx 3  false  DAT_1802d7120 (child of Misplace)
    Setting m_verticalCheck;         // bool idx 4  false  DAT_1802d7110
    Setting m_reach;                 // range idx 0  310..320 (float flag)  DAT_1802d7138
};

} // namespace payload
