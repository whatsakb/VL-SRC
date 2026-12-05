#pragma once
#include "../PayloadModule.h"
#include <cstdint>

namespace payload {

// Module id 0xd, vtable 0x1801d9f68, inline ctor in FUN_1800285b0 (§24.2).
// Settings: bool idx 0 true  Fade  (DAT_1802d70e0).
// Object fields: +0x278 fade clock (ms, set at construction), +0x280 saved gamma,
//   +0x284 fading in, +0x285 fading out, +0x288 fade target.
class Fullbright : public PayloadModule {
public:
    Fullbright();
    void onEnableJni(JNIEnv* env) override;        // slot 1,  FUN_180022620
    void onDisableJni(JNIEnv* env) override;       // slot 3,  FUN_1800228a0
    void onRenderTickStart(JNIEnv* env) override;  // slot 13, FUN_1800222b0

private:
    void fadeClock(JNIEnv* env);                   // FUN_180021d90

    Setting m_fade;
    int64_t m_clock = 0;          // +0x278
    float   m_saved = 0.0f;       // +0x280
    bool    m_fadingIn = false;   // +0x284
    bool    m_fadingOut = false;  // +0x285
    float   m_target = 0.0f;      // +0x288
};

} // namespace payload
