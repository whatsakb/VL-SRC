// Payload-side WTap -- module id 0x7. See PAYLOAD_UNDERSTANDING.md section 25-27.
//
// Two halves:
//   * a WORKER THREAD (FUN_1800ec540, started by slot 2) that decides when to tap and sleeps
//     between key events. It never touches the game's input itself; it only queues
//     key-state bytes (FUN_1800ecde0 pushes onto a byte deque at DAT_1802e2d18..2d30).
//   * slot 6 (FUN_1800ec0c0, on the game thread) pops ONE queued state per call and delivers
//     it to the foreground window as a WM_KEYDOWN / WM_KEYUP for the forward key.
//
// The worker's JNI attach (FUN_180136680) is a plain AttachCurrentThread here (its named-args /
// direct jvm.dll call path is the anti-detection part left out project-wide, see
// VanillaEvents.cpp FUN_180171d40); the pointed
// entity is FUN_1800f7c10 (Raytrace.cpp) out to (double)(hi / 1000).
#include "WTap.h"
#include "../Helpers.h"
#include "../Api.h"
#include "ClickerBase.h"   // keyCodeOf = FUN_18013b290
#include <windows.h>
#include <cstdlib>

namespace payload {

WTap::WTap() : PayloadModule(0x7) {
    m_pressDelay.type = Setting::Int; m_pressDelay.idx = 0; m_pressDelay.iValue = 50;
    makeRange(&m_activeDistance, 1, 1, 3500, true);
    m_postDelay.type  = Setting::Int; m_postDelay.idx  = 2; m_postDelay.iValue  = 200;
    // registration order in FUN_1800285b0: Press Delay, Active distance, Post Delay
    addSetting(&m_pressDelay);
    addSetting(&m_activeDistance);
    addSetting(&m_postDelay);
}

void WTap::onEnable() {
    m_running = true;
    HANDLE h = static_cast<HANDLE>(trackedThread(&WTap::workerThunk, this));
    if (h) CloseHandle(h);
}

void WTap::onDisable() { m_running = false; }

unsigned long __stdcall WTap::workerThunk(void* self) {
    static_cast<WTap*>(self)->worker();
    return 0;
}

void WTap::queueKey(bool down) {
    std::lock_guard<std::mutex> g(m_qLock);
    m_queue.push_back(down);
}

// keyBindForward's key as a Windows VK (FUN_18013b290 + the DAT_1802d7340 table).
// mc.gameSettings (acc 0 +0x50) .keyBindForward (acc 22 +0x30); FUN_18013b290 gives the int
// code on every version (modern: InputMappings.Input.getKeyCode); < 0x24 it is an LWJGL code
// mapped through the table.
static int forwardVk(JNIEnv* env, jobject mc) {
    JniRef gs (env, env->GetObjectField(mc, g_api.f(0, 0x50)));
    if (gs.isNull()) return 0;   // RECON guard
    JniRef key(env, env->GetObjectField(gs.get(), g_api.f(22, 0x30)));
    if (key.isNull()) return 0;   // RECON guard
    int code = keyCodeOf(env, key.get());
    // RECON guard: the original indexes DAT_1802d7340 with the signed code unmasked
    // (0x1800ec7f8 worker / 0x1800ec429 slot 6); a code outside 0..255 (mouse binds) reads past the table there.
    if (g_game.version < 0x24) code = static_cast<int>(kLwjglToVk[code & 0xff]);
    return code;
}

void WTap::worker() {
    JNIEnv* env = nullptr;
    g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr);
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));

    while (m_running) {
        Sleep(50);
        JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
        if (player.isNull()) continue;   // RECON guard (onGround on a null player, 0x1800ec91e)
        const int vk = forwardVk(env, mc.get());

        JniRef screen(env, env->GetObjectField(mc.get(), g_game.fCurrentScreen));
        if (!screen.isNull()) continue;                                   // a GUI is open
        if (!env->GetBooleanField(player.get(), g_game.fOnGround)) continue;

        // The source passes (double)(hi / 1000) -- INTEGER division -- to the lookup, then
        // compares the distance against hi / 1000.0 in float. Reproduced as written.
        JniRef target = JniRef::adopt(env, pointedEntity(env, player.get(),
                                         static_cast<double>(m_activeDistance.hiValue() / 1000)));
        if (target.isNull()) continue;
        if (!env->IsInstanceOf(target.get(), g_game.cOtherPlayerMP)) continue;  // class +0xe8
        if (isFriend(env, target.get())) continue;
        if (static_cast<int>(angleTo(env, player.get(), target.get())) >= 60) continue;

        // The bounds are FLOAT (int +0x23c, cvtdq2ps / divss 1000.0f) widened to double for the
        // compare (cvtps2pd / comisd, 0x1800eca9d-0x1800ecad6); dist is widened too.
        const double dist = distanceToEntity(env, player.get(), target.get());
        const double hiB = static_cast<float>(m_activeDistance.hiValue()) / 1000.0f;
        const double loB = static_cast<float>(m_activeDistance.loValue()) / 1000.0f;
        if (!(hiB > dist && dist > loB)) continue;

        if (!m_armed) {
            // A qualifying pass only ARMS the module; the set fires on a later pass once the
            // player is swinging (EntityLivingBase.isSwingInProgress).
            if (env->GetBooleanField(player.get(), g_game.fIsSwingInProgress)) m_armed = true;
            continue;
        }

        // One set: release, press, release, press; each gap is rand(10..20) + Press Delay.
        if (GetAsyncKeyState(vk) & 0x8000) queueKey(false);
        Sleep(randInt(10, 20) + m_pressDelay.iValue);
        queueKey(true);
        Sleep(randInt(10, 20) + m_pressDelay.iValue);
        queueKey(false);
        Sleep(randInt(10, 20) + m_pressDelay.iValue);
        queueKey(true);
        Sleep(randInt(10, 20) + m_pressDelay.iValue);
        if (!(GetAsyncKeyState(vk) & 0x8000)) queueKey(false);   // restore the user's W state
        Sleep(m_postDelay.iValue);
        m_armed = false;
    }
    g_vm->DetachCurrentThread();
}

void WTap::onLivingUpdate(JNIEnv* env) {
    {
        std::lock_guard<std::mutex> g(m_qLock);
        if (m_queue.empty()) return;
    }
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard
    // FUN_1800ec0c0: with a screen open (acc 0 +0x58) the whole queue is discarded.
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    if (!screen.isNull()) {
        std::lock_guard<std::mutex> g(m_qLock);
        m_queue.clear();
        return;
    }
    bool down;
    {
        std::lock_guard<std::mutex> g(m_qLock);
        if (m_queue.empty()) return;
        down = m_queue.front();
        m_queue.pop_front();
    }
    const UINT vk   = static_cast<UINT>(forwardVk(env, mc.get()));
    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    // lParam exactly as built at 0x1800ec0c0: key-up sets the previous-state and transition
    // bits (0xc000 in the high word) and a repeat count of 1; key-down leaves all three 0.
    const LPARAM lp = static_cast<LPARAM>(
        (((scan & 0xff) | (down ? 0u : 0xc000u)) << 16) | (down ? 0u : 1u));
    SendMessageW(GetForegroundWindow(), down ? WM_KEYDOWN : WM_KEYUP, vk, lp);
}

} // namespace payload
