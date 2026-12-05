// See Macros.h.
//
// FUN_180137110 (thread):
//   attach; mc, player (acc 0 +0x18), inventory (acc 4 +0x10); focused = FUN_180139950;
//   prev = inventory.currentItem (acc 6 +0x30); useKey = gameSettings.keyBindUseItem
//   (acc 0 +0x50 -> acc 22 +0x58).
//   if player && inventory && focused:
//     for each macro (copied list), want = lower(macro.item):
//       for each fired id equal to macro.id:
//         re-fetch mc -> player -> inventory (fresh holders), FUN_180141a80(inventory) (the
//         inventory array length, read and discarded), then
//         for slot 0..8: stack = getStackInSlot (FUN_1801416a0); its display name
//           (FUN_1801424e0(stack, buf, strip=1): acc 7 +0x28 String then
//           StringUtils.stripControlCodes (legacy) / +0x40 text -> acc 31 +0x10, unstripped
//           (>= 0x1a)), lower-cased, == want -> found.
//         a hit ends BOTH loops.
//     if found:  currentItem = slot; Sleep(5); setKeyBindState(useKey, true) (FUN_18013b130);
//                onTick(useKey) (FUN_18013b1f0); Sleep(50); setKeyBindState(false);
//                if focused && macro.doubleClick: Sleep(dcDelay); press; Sleep(75); release;
//                Sleep(macro.delay); if focused: currentItem = prev.
// Legacy key ops pass the int keyCode (acc 9 +0x10, FUN_18013b290) to slots 0x28/0x30; modern
// pass the InputMappings.Input field (acc 9 +0x10) to slots 0x38/0x40.
#include "Macros.h"
#include "Api.h"
#include "Bridge.h"
#include <windows.h>
#include "Helpers.h"
#include <atomic>
#include <cctype>

namespace payload {

namespace {

std::atomic<bool> g_busy{false};     // DAT_1802d6f25

struct Job { std::vector<Macro> macros; std::vector<std::string> ids; };

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string jstr(JNIEnv* env, jobject s) {
    if (!s) return {};
    const char* p = env->GetStringUTFChars(static_cast<jstring>(s), nullptr);
    std::string r = p ? p : "";
    if (p) env->ReleaseStringUTFChars(static_cast<jstring>(s), p);
    return r;
}

// FUN_1801416a0. Legacy (< 0x13): the mainInventory array (acc 6 +0x10). Modern: the
// NonNullList field (acc 6 +0x18) -> toArray() (acc 47 +0x18). Both: element `slot` only when
// slot < length - 1 (literal).
jobject stackInSlot(JNIEnv* env, jobject inv, int slot) {
    jobject arr;
    if (g_api.version() < 0x13) {
        arr = env->GetObjectField(inv, g_api.f(6, 0x10));
    } else {
        jobject list = env->GetObjectField(inv, g_api.f(6, 0x18));
        arr = list ? env->CallObjectMethod(list, g_api.m(47, 0x18)) : nullptr;
        if (list) env->DeleteLocalRef(list);
    }
    if (!arr) return nullptr;
    jobject r = nullptr;
    if (slot < env->GetArrayLength(static_cast<jobjectArray>(arr)) - 1)
        r = env->GetObjectArrayElement(static_cast<jobjectArray>(arr), slot);
    env->DeleteLocalRef(arr);
    return r;
}

// FUN_1801424e0(stack, buf, 1). The strip flag is only consulted on the legacy branch
// (0x18014265e test bl / FUN_1800ef370 acc 1 +0x10); the >= 0x1a branch (0x180142521..)
// copies getDisplayName().getString() as is, control codes included.
std::string displayName(JNIEnv* env, jobject stack) {
    if (g_api.version() < 0x1a) {
        jobject s = env->CallObjectMethod(stack, g_api.m(7, 0x28));
        if (!s) return {};
        jobject c = env->CallStaticObjectMethod(g_api.accClass(1), g_api.m(1, 0x10), s);
        std::string r = jstr(env, c);
        env->DeleteLocalRef(s);
        if (c) env->DeleteLocalRef(c);
        return r;
    }
    jobject t = env->CallObjectMethod(stack, g_api.m(7, 0x40));
    jobject s = t ? env->CallObjectMethod(t, g_api.m(31, 0x10)) : nullptr;
    if (t) env->DeleteLocalRef(t);
    std::string r = jstr(env, s);
    if (s) env->DeleteLocalRef(s);
    return r;
}

// FUN_180141a80: the same array fetch, GetArrayLength, result discarded (no other effect).
void inventoryLength(JNIEnv* env, jobject inv) {
    jobject arr;
    if (g_api.version() < 0x13) {
        arr = env->GetObjectField(inv, g_api.f(6, 0x10));
    } else {
        jobject list = env->GetObjectField(inv, g_api.f(6, 0x18));
        arr = list ? env->CallObjectMethod(list, g_api.m(47, 0x18)) : nullptr;
        if (list) env->DeleteLocalRef(list);
    }
    if (!arr) return;   // RECON guard: GetArrayLength on null
    (void)env->GetArrayLength(static_cast<jobjectArray>(arr));
    env->DeleteLocalRef(arr);
}

bool focused(JNIEnv* env, jobject mc) {   // FUN_180139950
    if (g_api.version() > 0x19) {
        jobject mh = env->GetObjectField(mc, g_api.f(0, 0x98));
        const bool r = mh && env->GetBooleanField(mh, g_api.f(55, 0x10));
        if (mh) env->DeleteLocalRef(mh);
        return r;
    }
    return env->GetBooleanField(mc, g_api.f(0, 0x10)) != JNI_FALSE;
}

void setKey(JNIEnv* env, jobject key, bool down) {   // FUN_18013b130
    jclass kb = g_api.accClass(9);
    if (g_api.version() > 0x19) {
        jobject code = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x38), code, static_cast<jboolean>(down));
        if (code) env->DeleteLocalRef(code);
    } else {
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x28), env->GetIntField(key, g_api.f(9, 0x10)),
                                  static_cast<jboolean>(down));
    }
}

void tickKey(JNIEnv* env, jobject key) {             // FUN_18013b1f0
    jclass kb = g_api.accClass(9);
    if (g_api.version() > 0x19) {
        jobject code = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x40), code);
        if (code) env->DeleteLocalRef(code);
    } else {
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x30), env->GetIntField(key, g_api.f(9, 0x10)));
    }
}

void run(JNIEnv* env, const Job& job) {
    jobject mc = env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
    if (!mc) return;   // RECON guard: GetObjectField on a null Minecraft
    jobject player = env->GetObjectField(mc, g_api.f(0, 0x18));
    // RECON guard: player / inv null tests (the original reads through them).
    jobject inv = player ? env->GetObjectField(player, g_api.f(4, 0x10)) : nullptr;
    const bool ok = player && inv && focused(env, mc);
    const jint prev = inv ? env->GetIntField(inv, g_api.f(6, 0x30)) : 0;
    jobject gs = env->GetObjectField(mc, g_api.f(0, 0x50));
    jobject useKey = gs ? env->GetObjectField(gs, g_api.f(22, 0x58)) : nullptr;

    int slot = -1;
    const Macro* hit = nullptr;
    if (ok) {
        for (const Macro& m : job.macros) {
            const std::string want = lower(m.item);
            for (const std::string& id : job.ids) {
                if (id != m.id) continue;
                // 0x180137580..0x1801376bb: the slot scan runs on a freshly fetched mc -> player ->
                // inventory, not on the ones read above (V6_review M1).
                jobject mc2 = env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
                jobject p2 = mc2 ? env->GetObjectField(mc2, g_api.f(0, 0x18)) : nullptr;   // RECON guard
                jobject inv2 = p2 ? env->GetObjectField(p2, g_api.f(4, 0x10)) : nullptr;  // RECON guard
                if (inv2) {   // RECON guard: the original reads through a null inventory
                    inventoryLength(env, inv2);                       // FUN_180141a80
                    for (int i = 0; i < 9 && slot < 0; ++i) {
                        jobject st = stackInSlot(env, inv2, i);
                        if (!st) continue;
                        if (lower(displayName(env, st)) == want) slot = i;
                        env->DeleteLocalRef(st);
                    }
                }
                for (jobject o : {inv2, p2, mc2}) if (o) env->DeleteLocalRef(o);
                if (slot >= 0) { hit = &m; break; }
            }
            if (hit) break;
        }
    }
    if (hit && useKey) {   // RECON guard: useKey (FUN_18013b130 reads through it)
        env->SetIntField(inv, g_api.f(6, 0x30), slot);
        Sleep(5);
        setKey(env, useKey, true);
        tickKey(env, useKey);
        Sleep(50);
        setKey(env, useKey, false);
        if (focused(env, mc) && hit->doubleClick) {
            Sleep(static_cast<DWORD>(hit->dcDelay));
            setKey(env, useKey, true);
            Sleep(75);
            setKey(env, useKey, false);
        }
        Sleep(static_cast<DWORD>(hit->delay));
        if (focused(env, mc)) env->SetIntField(inv, g_api.f(6, 0x30), prev);
    }
    // No ExceptionCheck / ExceptionClear in FUN_180137110 (V6_review M2): a pending
    // exception reaches DetachCurrentThread as in the original.
    for (jobject o : {useKey, gs, inv, player, mc}) if (o) env->DeleteLocalRef(o);
}

DWORD WINAPI thread(LPVOID p) {
    Job* job = static_cast<Job*>(p);
    using GetVms = jint(JNICALL*)(JavaVM**, jsize, jsize*);
    HMODULE jvm = GetModuleHandleA("jvm.dll");
    auto get = jvm ? reinterpret_cast<GetVms>(GetProcAddress(jvm, "JNI_GetCreatedJavaVMs")) : nullptr;
    JavaVM* vm = nullptr; jsize n = 0;
    JNIEnv* env = nullptr;
    if (get && get(&vm, 1, &n) == JNI_OK && vm &&
        vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) == JNI_OK) {
        run(env, *job);
        vm->DetachCurrentThread();
    }
    delete job;
    g_busy = false;                 // FUN_180137110 tail
    return 0;
}

} // namespace

void fireMacros(const std::vector<std::string>& ids) {
    bool expected = false;
    if (!g_busy.compare_exchange_strong(expected, true)) return;
    Job* job = new Job{g_macros, ids};
    CloseHandle(static_cast<HANDLE>(trackedThread(thread, job)));
}

} // namespace payload
