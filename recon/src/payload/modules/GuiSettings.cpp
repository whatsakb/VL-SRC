// Feature -4 (GUI settings) -- see GuiSettings.h.
#include "GuiSettings.h"
#include "../Api.h"
#include "../Bridge.h"
#include <chrono>
#include <cmath>

namespace payload {

GuiSettings* GuiSettings::s_instance = nullptr;

static long long nowMs() {   // _Xtime_get_ticks() / 10000
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

GuiSettings::GuiSettings() : PayloadModule(-4) {
    // FUN_180027ea0: five bools (vtable 0x1801d73a8, tag 2) idx 0..4, all default false
    // (+0x240 zeroed, never set); enum idx 5 via FUN_1800f0c30 with option ints {0, 1};
    // bool idx 6. The enum and bool 6 get +0x218 = bool 2 and are pushed onto bool 2's
    // child list (+0x228).
    Setting* bools[] = {&m_middleclick, &m_tempDisable, &m_textGui, &m_bool3, &m_bool4};
    for (int i = 0; i < 5; ++i) {
        bools[i]->type = Setting::Bool; bools[i]->idx = i; bools[i]->bValue = false;
        addSetting(bools[i]);
    }
    m_mode.type = Setting::Enum; m_mode.idx = 5; m_mode.selected = kOptExternal;
    m_mode.parent = &m_textGui;
    addSetting(&m_mode);
    m_chroma.type = Setting::Bool; m_chroma.idx = 6; m_chroma.parent = &m_textGui;
    addSetting(&m_chroma);
    m_lastHueMs = nowMs();
    s_instance = this;
}

// Message 1003 (FUN_18015cb60) is handled in Bridge.cpp; it fills g_textGui and each
// module's +0x210 list colour.

namespace {

// FUN_1801396b0 / FUN_180139800: window size. > 0x19: Minecraft.mainWindow (acc 0 +0xb0)
// .width/.height (acc 71 +0x10/+0x18); else Minecraft.displayWidth/Height (+0x70/+0x78).
int displaySize(JNIEnv* env, jobject mc, bool height) {
    if (g_api.version() > 0x19) {
        jobject w = env->GetObjectField(mc, g_api.f(0, 0xb0));
        // RECON guard: the original GetIntField's a null mainWindow.
        const int v = w ? env->GetIntField(w, g_api.f(71, height ? 0x18 : 0x10)) : 0;
        if (w) env->DeleteLocalRef(w);
        return v;
    }
    return env->GetIntField(mc, g_api.f(0, height ? 0x78 : 0x70));
}

// FUN_180103bd0 -> FUN_1801045d0: FontRenderer accessor 32 +0x10 per version:
//   < 0x1a     drawString(String, int, int, int)
//   0x1a-0x22  drawString(String, float, float, int)
//   > 0x22     drawString(new MatrixStack() [acc 96 +0x18 <init>], String, float, float, int)
void drawString(JNIEnv* env, jobject font, jstring s, int x, int y, unsigned colour) {
    const int v = g_api.version();
    jmethodID m = g_api.m(32, 0x10);
    if (!m || !font) return;   // RECON guard: the original calls through a null font / id
    jvalue a[5];
    if (v > 0x22) {
        jobject ms = env->NewObject(g_api.cls(0x500), g_api.m(96, 0x18));
        a[0].l = ms; a[1].l = s; a[2].f = (float)x; a[3].f = (float)y; a[4].i = (jint)colour;
        env->CallIntMethodA(font, m, a);
        if (ms) env->DeleteLocalRef(ms);
    } else if (v > 0x19) {
        a[0].l = s; a[1].f = (float)x; a[2].f = (float)y; a[3].i = (jint)colour;
        env->CallIntMethodA(font, m, a);
    } else {
        a[0].l = s; a[1].i = x; a[2].i = y; a[3].i = (jint)colour;
        env->CallIntMethodA(font, m, a);
    }
    // (no exception check here: the original never calls ExceptionCheck/Clear on this path)
}

} // namespace

// slot 20 -- FUN_1800da950: the INTERNAL Text GUI (enabled-module list drawn with the
// game's FontRenderer). Gates: variant B (DAT_1802d6f10+0x11 == 0), Text GUI on,
// Mode == Internal.
void GuiSettings::onRenderOverlay2D(JNIEnv* env) {
    if (!m_textGui.bValue) return;
    if (m_mode.selected != kOptInternal) return;

    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard: the original GetObjectField's a null mc
    JniRef font(env, env->GetObjectField(mc.get(), g_api.f(0, 0x68)));     // fontRenderer
    JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));       // gameSettings
    // RECON guard: the original GetIntField's a null gameSettings.
    int guiScale = gs.isNull() ? 0 : env->GetIntField(gs.get(), g_api.f(22, 0x68));
    const int h = displaySize(env, mc.get(), true);
    const int w = displaySize(env, mc.get(), false);

    // ScaledResolution: the factor grows while width/(s+1) >= 320 and height/(s+1) >= 240.
    int scale = 1;
    if (guiScale == 0) guiScale = 1000;
    if (guiScale >= 2) {
        for (int next = 2; scale < guiScale; ++next) {
            if (w / next < 0x140 || h / next < 0xf0) break;
            ++scale;
        }
    }

    float hue = m_hue;
    int line = 0;
    for (PayloadModule* m : g_modules) {
        if (!m->enabled()) continue;
        auto n = g_textGui.names.find(m->id());
        if (n == g_textGui.names.end() || m->listColor() == 0) continue;
        unsigned colour = m->listColor();
        if (m_chroma.bValue) {
            // Hue steps -10 per line, wraps to 360; HSV(h, 1, 1). The packing is literal:
            // 0xFF<<24 | b<<16 | g<<8 | r (an ABGR word, not drawString's ARGB).
            hue -= 10.f;
            if (hue <= 0.f) hue = 360.f;
            const float hp = (float)std::fmod(hue / 60.0, 6.0);
            const float x = (float)(1.0 - std::fabs(std::fmod(hp, 2.0) - 1.0));
            float r = 0, g = 0, b = 0;
            if      (hp >= 0 && hp < 1) { r = 1; g = x; }
            else if (hp >= 1 && hp < 2) { r = x; g = 1; }
            else if (hp >= 2 && hp < 3) { g = 1; b = x; }
            else if (hp >= 3 && hp < 4) { g = x; b = 1; }
            else if (hp >= 4 && hp < 5) { r = x; b = 1; }
            else if (hp >= 5 && hp < 6) { r = 1; b = x; }
            // (int)((c + 0.0f) * 255.0f): FLOAT addss / mulss (xmm14 = 255.0f, 0x1800dac86) +
            // cvttss2si (0x1800dadf9..0x1800dae2a).
            colour = 0xff000000u | ((unsigned)(int)((b + 0.0f) * 255.0f) << 16) |
                     ((unsigned)(int)((g + 0.0f) * 255.0f) << 8) | (unsigned)(int)((r + 0.0f) * 255.0f);
        }
        jstring js = env->NewStringUTF(n->second.c_str());
        drawString(env, font.get(), js, g_textGui.x / scale + 1, line + 1 + g_textGui.y / scale, 0x90000000u);
        drawString(env, font.get(), js, g_textGui.x / scale, g_textGui.y / scale + line, colour);
        line += 10;
        env->DeleteLocalRef(js);
    }

    // The base hue advances 1 degree every > 4 ms, wrapping at 360.
    const long long now = nowMs();
    if (now - m_lastHueMs > 4) {
        m_hue += 1.f;
        if (m_hue >= 360.f) m_hue = 0.f;
        m_lastHueMs = nowMs();
    }
}

} // namespace payload
