// Feature -8 (in-game GUI) -- see InGameGui.h. §35.
//
// Both hooks install, once (guard DAT_1802d6fec), the inline detour gdi32!SwapBuffers ->
// FUN_18016df30 via FUN_1801035c0 (trampoline DAT_1802e1c70, handle DAT_1802e1c68), between
// their two passes; that detour (ImGuiHost.cpp) draws the windows (InGameGuiWindow.cpp)
// every frame while DAT_1802d6f95 (g_guiOpen) is set. Slot 10 sets it, slot 3 clears it.
#include "InGameGui.h"
#include "../Api.h"
#include "../Bridge.h"
#include "../ImGuiHost.h"
#include "InGameGuiWindow.h"

namespace payload {

bool g_guiOpen = false;          // DAT_1802d6f95 (also read by AimAssist)

namespace {

// Minecraft.currentScreen (acc 0 +0x58); GuiScreen.allowUserInput (acc 33 +0x20).
// No screen: legacy setIngameNotInFocus (+0xe8) / setIngameFocus (+0xe0); modern
// setGameFocused(Z) (+0xc8).
void setFocus(JNIEnv* env, jobject mc, bool focus) {
    if (g_api.version() < 0x1a)
        env->CallVoidMethod(mc, g_api.m(0, focus ? 0xe0 : 0xe8));
    else
        env->CallVoidMethod(mc, g_api.m(0, 0xc8), (jboolean)focus);
    // (no exception check here: the original never calls ExceptionCheck/Clear on this path)
}

} // namespace

// slot 10 -- FUN_180022f70. The block below runs TWICE in the original (once before and
// once after the SwapBuffers-hook install); it is idempotent except that the second pass
// saves allowUserInput AFTER the first pass cleared it, so +0x279 always ends up false
// when a screen is open. Kept literal.
void InGameGui::onClientTick(JNIEnv* env) {
    if (g_api.version() >= 0x1a) return;
    guiFeedLwjglInput(env);          // FUN_18016dc50: LWJGL Keyboard/Mouse queues -> GUI
    if (m_grabbed) return;
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard: the original GetObjectField's a null mc
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    jfieldID allow = g_api.f(33, 0x20);
    for (int pass = 0; pass < 2; ++pass) {
        if (screen.isNull()) {
            setFocus(env, mc.get(), false);
        } else {
            m_savedAllowInput = env->GetBooleanField(screen.get(), allow) != JNI_FALSE;
            env->SetBooleanField(screen.get(), allow, JNI_FALSE);
        }
        if (pass == 0) {
            g_guiOpen = true;        // DAT_1802d6f95 = 1
            installGuiHook();        // once, DAT_1802d6fec
        }
    }
    m_grabbed = true;
}

// slot 3 -- FUN_180022c70. Same double block; restores focus / allowUserInput.
void InGameGui::onDisableJni(JNIEnv* env) {
    if (g_api.version() >= 0x1b) return;
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard: the original GetObjectField's a null mc
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    jfieldID allow = g_api.f(33, 0x20);
    for (int pass = 0; pass < 2; ++pass) {
        if (screen.isNull())
            setFocus(env, mc.get(), true);
        else
            env->SetBooleanField(screen.get(), allow, m_savedAllowInput ? JNI_TRUE : JNI_FALSE);
        if (pass == 0) {
            g_guiOpen = false;       // DAT_1802d6f95 = 0 (CORRECTED: it is cleared here)
            installGuiHook();        // once, DAT_1802d6fec
        }
    }
    m_grabbed = false;   // +0x278 = 0 after both passes (0x180022ec8: mov [rbp+0x278], r12b = 0)
}

// FUN_18016d240(-8, 0): "1", id, on -- on the outbound channel.
void InGameGui::requestClose() { guiSendToggle(-8, 0); }

} // namespace payload
