#pragma once
#include "../PayloadModule.h"

namespace payload {

// Module id 0x15, vtable 0x1801da1e8, inline ctor in FUN_1800285b0 (section 25.1).
// Settings:
//   int  idx 1  30     Chance                (+0x278; % chance to jump on knockback)
//   bool idx 2  false  Only while targeting  (+0x280)
// +0x288 = jump armed this tick.
class JumpReset : public PayloadModule {
public:
    JumpReset();
    void onClientTick(JNIEnv* env) override;   // slot 10, FUN_1800232e0 (ClientTick START)
    void onClientTick2(JNIEnv* env) override;  // slot 11, FUN_180023750 (ClientTick END)

private:
    bool shouldJump(JNIEnv* env);              // FUN_180023bd0

    Setting m_chance, m_onlyTargeting;
    bool m_armed = false;                      // +0x288
};

} // namespace payload
