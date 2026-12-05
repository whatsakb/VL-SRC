#pragma once
// Payload-side Hitboxes (id 0x11). Built inline in the registry FUN_1800285b0 (obj 0x278),
// vtable 0x1801da048; slot 25 is the shared base dtor FUN_1800181b0.
#include "../PayloadModule.h"

namespace payload {

class Hitboxes : public PayloadModule {
public:
    Hitboxes();
    void onMouseEvent(JNIEnv* env) override;                 // slot 5  FUN_180022be0 -> FUN_180022b40
    // slot 18 FUN_180022bf0: variant A profiler-section callback; on "gameMode" -> apply().
    // The base class has no slot 18 yet; kept as a plain method.
    void onProfilerSection(JNIEnv* env, const char* section) override;

private:
    void apply(JNIEnv* env);                                  // FUN_180022b40
    Setting m_expand;   // int idx 0, default 35 ("Expand", exe FUN_140174630), DAT_1802d70e8
};

} // namespace payload
