#pragma once
#include "ClickerBase.h"

namespace payload {

// Module id 0x13. Ctor FUN_1800e21d0, vtable PTR_FUN_1801dabd0. Settings (type idx default),
// in registration order; names from the exe ctor (modules/combat/RightClicker.cpp), exact
// parity (8/8):
//   enum 10  2 opts  Click type         DAT_1802d7160 (Clicker / FastPlace)
//   range 1  7..13   CPS                (FUN_1801645e0(p, 1, 7, 13))
//   bool  9  true    Hold to click      +0x278
//   wl    6          Item whitelist     DAT_1802d7158
//   int   8  0       Start Delay        DAT_1802d7150 (FUN_1800174b0(p, 8, 0))
//   bool 12  false   Jitter
//   enum 13  3 opts  Randomization
//   int  11  1       Block place delay  DAT_1802d7168
// FUN_1800f1380 visibility (child+0x218 = Click type, enum+0x240 child -> option): Hold to
// click, CPS, Start Delay, Randomization, Jitter for option 0; Block place delay for 1.
// Engine: FUN_18001b090(0xa8, type 1, CPS, whitelist, Hold to click, Randomization, Jitter).
class RightClicker : public ClickerBase {
public:
    RightClicker();
    void onClientTick(JNIEnv* env) override;                    // slot 10, FUN_1800e2680

    int  startDelay() const override { return m_startDelay.iValue; }   // 26 FUN_1800e2900
    bool suppress(JNIEnv* env, jobject player) override;              // 27 FUN_1800e2910

private:
    Setting m_clickType, m_cps, m_holdToClick, m_whitelist, m_startDelay, m_jitter,
            m_randomization, m_blockPlaceDelay;
};

} // namespace payload
