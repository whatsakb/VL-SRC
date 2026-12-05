// Payload-side Fullbright -- module id 0xd. Drives GameSettings.gammaSetting (acc 22 +0x40;
// float before 0x1a, double after).
//
// slot 1 (FUN_180022620), unless a fade-out is running:
//   saved = gamma; Fade off -> gamma = 10; Fade on -> target = gamma, fadingIn = true.
// slot 3 (FUN_1800228a0):
//   Fade off -> gamma = saved.
//   Fade on  -> if gamma != saved: fadingOut = true and the module RE-ENABLES ITSELF (the
//               toggle sequence: container slot 2 once if id > 0, slot 2, slot 1, +0x008 = 1)
//               so slot 13 keeps running until the fade-out finishes; fadingIn = false.
// slot 13 (FUN_1800222b0), Fade on only: fadeClock, then
//   fadingIn : target > gamma -> gamma += 1;  else target >= 10 -> fadingIn = false,
//              gamma = 10 (the 10.0 write is only emitted on the >= 0x1a path; the legacy
//              branch writes the float field with the same value).
//   fadingOut: gamma > target -> gamma -= 1.
// fadeClock (FUN_180021d90), every >= 25 ms (Fade on):
//   fadingIn and target < 10        -> target += 3
//   fadingOut: gamma - saved >= 3   -> target -= 3
//              else gamma = saved, fadingOut = false, and the module disables itself
//              (slot 4, slot 3, +0x008 = 0).
// Both self-toggles repeat the toggle handler's "first toggle" step: app vtable slot 2 (a
// no-op) and DAT_1802d6f10+0x12 := 1 (markModuleToggled, the shutdown JVM_GC gate).
#include "Fullbright.h"
#include "ModuleUtil.h"
#include "../Api.h"
#include <chrono>

namespace payload {

// FUN_18018e498 is _Xtime_get_ticks: FILETIME + 0xfe624e212ac18000 (Unix epoch) -> wall clock.
static int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

Fullbright::Fullbright() : PayloadModule(0xd) {
    m_fade.type = Setting::Bool; m_fade.idx = 0; m_fade.bValue = true;
    addSetting(&m_fade);
    m_clock = nowMs();
}

static jobject settingsOf(JNIEnv* env, JniRef& mc) {
    mc = JniRef(env, mu::minecraft(env));
    return mu::field(env, mc.get(), g_api.f(0, 0x50));
}

void Fullbright::onEnableJni(JNIEnv* env) {
    if (m_fadingOut) return;
    JniRef mc;
    JniRef gs(env, settingsOf(env, mc));
    if (gs.isNull()) return;   // RECON guard: the original reads gamma on a null gameSettings
    const float g = mu::getGamma(env, gs.get());
    m_saved = g;
    if (!m_fade.bValue) {
        mu::setGamma(env, gs.get(), 10.0f);
    } else {
        m_target = g;
        m_fadingIn = true;
    }
}

void Fullbright::onDisableJni(JNIEnv* env) {
    JniRef mc;
    JniRef gs(env, settingsOf(env, mc));
    if (gs.isNull()) return;   // RECON guard: the original reads gamma on a null gameSettings
    if (!m_fade.bValue) {
        mu::setGamma(env, gs.get(), m_saved);
    } else {
        if (mu::getGamma(env, gs.get()) != m_saved) {
            m_fadingOut = true;
            // id (+0x20c) > 0 and +0x12 unset: app slot 2 (no-op), then +0x12 := 1 (0x180022a2d).
            if (id() > 0) markModuleToggled();
            onEnable();
            onEnableJni(env);      // no-op while fading out
            setEnabled(true);
        }
        m_fadingIn = false;    // FUN_1800228a0: +0x284 cleared on the Fade branch only
    }
}

void Fullbright::fadeClock(JNIEnv* env) {
    if (!m_fade.bValue || nowMs() - m_clock <= 0x18) return;
    m_clock = nowMs();
    if (m_fadingIn && m_target < 10.0f) {
        // getMinecraft + gameSettings read and discarded (0x180021e6d..0x180021eef)
        JniRef mc0;
        JniRef gs0(env, settingsOf(env, mc0));
        m_target += 3.0f;
    }
    if (!m_fadingOut) return;
    JniRef mc;
    JniRef gs(env, settingsOf(env, mc));
    if (gs.isNull()) return;   // RECON guard: the original reads gamma on a null gameSettings
    // comiss 3.0, diff; jbe (0x180022134): an unordered (NaN) diff takes the "-= 3" branch.
    if (!(3.0f > mu::getGamma(env, gs.get()) - m_saved)) {
        m_target -= 3.0f;
    } else {
        mu::setGamma(env, gs.get(), m_saved);
        m_fadingOut = false;
        if (id() > 0) markModuleToggled();   // 0x180022184..0x1800221ae, as in the toggle handler
        onDisable();
        onDisableJni(env);
        setEnabled(false);
    }
}

void Fullbright::onRenderTickStart(JNIEnv* env) {
    if (!m_fade.bValue) return;
    fadeClock(env);
    JniRef mc;
    JniRef gs(env, settingsOf(env, mc));
    if (gs.isNull()) return;   // RECON guard: the original reads gamma on a null gameSettings
    if (m_fadingIn) {
        const float g = mu::getGamma(env, gs.get());
        if (m_target > g) {
            mu::setGamma(env, gs.get(), g + 1.0f);
        } else if (m_target >= 10.0f) {
            m_fadingIn = false;
            mu::setGamma(env, gs.get(), 10.0f);
        }
    }
    if (m_fadingOut) {
        const float g = mu::getGamma(env, gs.get());
        if (g > m_target) mu::setGamma(env, gs.get(), g - 1.0f);
    }
}

} // namespace payload
