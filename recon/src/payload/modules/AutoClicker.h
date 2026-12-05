#pragma once
#include "ClickerBase.h"

namespace payload {

// Module id 0x1. Ctor FUN_18001b1b0, vtable PTR_FUN_1801d9bb0. Settings (type idx default),
// in registration order; names from the exe ctor (modules/combat/AutoClicker.cpp):
//   range 0  7..13   CPS                (FUN_1801645e0(p, 0, 7, 13))
//   bool  6  false   Blockhit           DAT_1802d70d0
//   enum  7  2 opts  Blockhit mode      DAT_1802d70b8, child of bool 6 (Manual / Auto)
//   wl    5          Item whitelist     FUN_1800ff260(p, 5)
//   bool  9  true    Hold to click      +0x278
//   bool 10  false   Trigger            DAT_1802d70c8
//   bool 11  false   Combo assist       DAT_1802d70c0
//   bool  3  false   Inventory fill     DAT_1802d70a0
//   bool  4  false   Break blocks       DAT_1802d70d8
//   bool 12  false   Jitter
//   enum 13  3 opts  Randomization      (Normal / Extra / Extra+)
// Engine: FUN_18001b090(0xa8, type 0, CPS, whitelist, Hold to click, Randomization, Jitter).
class AutoClicker : public ClickerBase {
public:
    AutoClicker();
    void onClientTick(JNIEnv* env) override;          // slot 10, FUN_18001c1f0

    bool inventoryFillOn() const override { return m_inventoryFill.bValue; } // 28 FUN_18001c410
    bool triggerOn() const override { return m_trigger.bValue; }             // 29 FUN_18001c420
    bool comboAssistOn() const override { return m_comboAssist.bValue; }     // 30 FUN_18001c430
    bool blockhit(JNIEnv* env, ClickEngine& e, jobject mc, jobject player) override; // 31 FUN_18001b990
    bool breakBlocks(JNIEnv* env) override;                                  // 32 FUN_18001bae0

    bool blockhitOn() const { return m_blockhit.bValue; }   // read by RightClicker slot 27

private:
    Setting m_cps, m_blockhit, m_blockhitMode, m_whitelist, m_holdToClick, m_trigger,
            m_comboAssist, m_inventoryFill, m_breakBlocks, m_jitter, m_randomization;
};

} // namespace payload
