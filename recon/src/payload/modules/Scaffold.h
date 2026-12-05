#pragma once
// Payload-side Scaffold -- module id 0xe. See Scaffold.cpp for provenance.
//
// Object layout (ctor FUN_1800e29f0):
//   +0x278  byte   the user's own sneak key state, sampled each update (keyBindSneak.pressed)
//   +0x280  [0x50] range     idx 0  Sneak Delay   100..200 (floatFlag 0 -> stored x1000)
//   +0x288  [0x51] whitelist idx 1  Item whitelist
//   +0x290  [0x52] bool      idx 2  Look check    false
//   +0x298  [0x53] int       idx 3  Degrees       45     (child of idx 2: +0x218 = the bool)
//   +0x2a0  int    current sneak delay (ms), re-rolled from the range
//   +0x2a8  [0x55] i64  ms timestamp of the last sneak, initialised to the ctor time
#include "../PayloadModule.h"
#include <cstdint>

namespace payload {

class Scaffold : public PayloadModule {
public:
    Scaffold();
    void onEnableJni(JNIEnv* env) override;     // slot 1,  FUN_1800e3d00
    void onLivingUpdate(JNIEnv* env) override;  // slot 6,  FUN_1800e2c70
    void onClientTick2(JNIEnv* env) override;   // slot 11, FUN_1800e38b0
    // slot 25 FUN_1800e2c30 = scalar deleting destructor (base dtor + free) -> ~PayloadModule

private:
    bool canScaffold(JNIEnv* env, jobject mc);  // FUN_1800e3d70
    int  rollDelay() const;                     // shared by slots 1 and 6

    Setting m_sneakDelay;   // range idx 0
    Setting m_whitelist;    // whitelist idx 1
    Setting m_lookCheck;    // bool idx 2
    Setting m_degrees;      // int idx 3

    bool    m_userSneak = false;   // +0x278
    int     m_delay = 0;           // +0x2a0
    int64_t m_lastSneak = 0;       // +0x2a8
};

} // namespace payload
