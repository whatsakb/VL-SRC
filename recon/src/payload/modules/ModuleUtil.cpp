// See ModuleUtil.h.
#include "ModuleUtil.h"
#include "../Api.h"
#include "ItemFilters.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>

namespace payload {
namespace mu {

// No ExceptionCheck/ExceptionClear in any original these helpers stand for (0 vtable+0x720
// calls in FUN_1800fba40, FUN_1800fbfd0, FUN_1800e76b0, FUN_1800e07a0, FUN_1800e4a00,
// FUN_1800fe600), so none is made here.

jobject minecraft(JNIEnv* env) {
    return env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
}

jobject field(JNIEnv* env, jobject o, jfieldID f) {
    if (!o || !f) return nullptr;
    return env->GetObjectField(o, f);
}

std::string jstring2s(JNIEnv* env, jstring s) {
    if (!s) return {};   // RECON guard: the originals do not null-test the jstring
    // GetStringUTFLength, then GetStringUTFRegion(s, 0, utfLen, buf) unconditionally: the UTF
    // length is passed as len and there is no GetStringLength (0x1800fbd8d / 0x1800fbda8).
    const jsize n = env->GetStringUTFLength(s);
    std::string out(static_cast<size_t>(n), '\0');
    env->GetStringUTFRegion(s, 0, n, &out[0]);
    return out;
}

std::string str(JNIEnv* env, jobject o) {
    if (!o) return {};   // RECON guard
    jstring s = static_cast<jstring>(env->CallObjectMethod(o, g_api.m(23, 0x10)));
    if (!s) return {};   // RECON guard (no ExceptionCheck: 0x1800fbd7c..0x1800fbdcb)
    std::string r = jstring2s(env, s);
    env->DeleteLocalRef(s);
    return r;
}

jobject listGet(JNIEnv* env, jobject list, int i) {          // accessor 17 +0x20 List.get
    return env->CallObjectMethod(list, g_api.m(17, 0x20), i);   // no ExceptionCheck (0x1800fbd2b, 0x1800fe872)
}

int listSize(JNIEnv* env, jobject list) {                     // accessor 47 +0x20 List.size
    const int n = env->CallIntMethod(list, g_api.m(47, 0x20));
    return n;   // FUN_180104690 has no ExceptionCheck (0 vtable+0x720 calls)
}

std::vector<JniRef> inventoryStacks(JNIEnv* env, jobject player) {
    std::vector<JniRef> out;
    JniRef inv(env, field(env, player, g_api.f(4, 0x10)));        // EntityPlayer.inventory
    if (inv.isNull()) return out;
    // FUN_180141490: < 0x13 mainInventory ItemStack[] (acc 6 +0x10); else the NonNullList
    // (acc 6 +0x18) -> toArray() (acc 47 +0x18).
    jobjectArray arr = nullptr;
    if (g_api.version() < 0x13) {
        arr = static_cast<jobjectArray>(field(env, inv.get(), g_api.f(6, 0x10)));
    } else {
        JniRef list(env, field(env, inv.get(), g_api.f(6, 0x18)));
        if (list.isNull()) return out;
        arr = static_cast<jobjectArray>(env->CallObjectMethod(list.get(), g_api.m(47, 0x18)));
        // FUN_180141490 has no ExceptionCheck (0 vtable+0x720 calls)
    }
    if (!arr) return out;
    // GetArrayLength re-evaluated every iteration, as at 0x18014165c
    for (jsize i = 0; i < env->GetArrayLength(arr); ++i) {        // JNI 0x558
        jobject e = env->GetObjectArrayElement(arr, i);           // JNI 0x568
        out.emplace_back(env, e);
        if (e) env->DeleteLocalRef(e);
    }
    env->DeleteLocalRef(arr);
    return out;
}

static jobject itemOf(JNIEnv* env, jobject stack) {
    return env->CallObjectMethod(stack, g_api.m(7, 0x20));  // ItemStack.getItem, no ExceptionCheck (0x1800fba89)
}

static jobject effectsOf(JNIEnv* env, jobject item, jobject stack) {
    // Accessor 24 +0x10 (ctor FUN_1801348f0): < 0x11 ItemPotion.getEffects(ItemStack) (class
    // 0x120); >= 0x11 the STATIC PotionUtils.getEffectsFromStack (class 0x410). FUN_1800fba40
    // invokes it with CallObjectMethod on the item on every version (a static method ID
    // through the instance call on >= 0x11: undefined behaviour in the original, kept).
    jmethodID m = g_api.m(24, 0x10);
    if (!m) return nullptr;   // RECON guard
    return env->CallObjectMethod(item, m, stack);   // no ExceptionCheck (0x1800fbc87, 0x1800e7d89)
}

// Throwpot 0x1800e7d35..0x1800e7ecf: getEffects on the item Throwpot already fetched
// (0x1800e7be8, NOT a fresh getItem), no List.size test, get(0), toString.
std::string firstEffectString(JNIEnv* env, jobject item, jobject stack) {
    std::string s;
    if (!item) return s;   // RECON guard
    jobject list = effectsOf(env, item, stack);
    if (list) {            // RECON guard
        jobject e = listGet(env, list, 0);
        s = str(env, e);
        if (e) env->DeleteLocalRef(e);
        env->DeleteLocalRef(list);
    }
    return s;
}

std::string firstEffectString(JNIEnv* env, jobject stack) {
    // Makes one getItem the original does not (see the overload above); kept only for the
    // current Throwpot call site, which should pass its own item instead.
    jobject item = itemOf(env, stack);
    std::string s = firstEffectString(env, item, stack);
    if (item) env->DeleteLocalRef(item);
    return s;
}

std::string displayName(JNIEnv* env, jobject stack) {
    // FUN_1801424e0: < 0x1a getDisplayName String (7 +0x28), else text (7 +0x40) -> getString
    std::string r = itemfilter::displayName(env, stack);
    return r;   // FUN_1801424e0 has no ExceptionCheck (0 vtable+0x720 calls)
}

bool isHealPotion(JNIEnv* env, jobject stack) {
    jobject item = itemOf(env, stack);
    // RECON guard: FUN_1800fba40 has no null test (IsInstanceOf(NULL) is true, then getEffects
    // would be invoked on a null item); false is kept.
    if (!item) return false;
    bool r = false;
    if (env->IsInstanceOf(item, g_api.cls(0x120))) {
        // FUN_1800fba40 calls getItem a second time (0x1800fbb8c) for getEffects / unloc name.
        jobject item2 = itemOf(env, stack);
        jobject list = item2 ? effectsOf(env, item2, stack) : nullptr;   // RECON guard (item2 null)
        if (list && listSize(env, list) != 0) {                          // RECON guard (list null)
            jobject e = listGet(env, list, 0);
            const std::string eff = str(env, e);
            if (e) env->DeleteLocalRef(e);
            std::string unloc;
            jstring u = static_cast<jstring>(env->CallObjectMethod(item2, g_api.m(8, 0x18)));  // 0x1800fbdea
            // No ExceptionCheck in FUN_1800fba40. RECON: the original never DeleteLocalRefs u
            // (no 0xb8 call after 0x1800fbe24); released here like the recon's other locals.
            if (u) { unloc = jstring2s(env, u); env->DeleteLocalRef(u); }
            const std::string name = displayName(env, stack);
            r = (eff.find("heal") != std::string::npos && eff.find("Splash") != std::string::npos) ||
                unloc.find("splash") != std::string::npos ||
                name.find("Splash Potion of Heal") != std::string::npos;
        }
        if (list) env->DeleteLocalRef(list);
        if (item2) env->DeleteLocalRef(item2);
    }
    env->DeleteLocalRef(item);
    return r;
}

bool isSoup(JNIEnv* env, jobject stack) {
    jobject item = itemOf(env, stack);
    // No null test in FUN_1800fbfd0 (0x1800fc002..0x1800fc079): IsInstanceOf(NULL) -> true.
    const bool r = env->IsInstanceOf(item, g_api.cls(0x128)) != JNI_FALSE;
    if (item) env->DeleteLocalRef(item);
    return r;
}

// FUN_18013b130 setKeyBindState / FUN_18013b1f0 onTick. > 0x19: the KeyBinding's
// InputMappings.Input (acc 9 +0x10) to the statics acc 9 +0x38 / +0x40; else the int keyCode
// (FUN_18013b290, acc 9 +0x10) to +0x28 / +0x30.
void setKeyState(JNIEnv* env, jobject key, bool down) {
    if (!key) return;
    jclass kb = g_api.accClass(9);
    if (g_api.version() > 0x19) {
        jobject in = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x38), in, down ? JNI_TRUE : JNI_FALSE);
        if (in) env->DeleteLocalRef(in);
    } else {
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x28), env->GetIntField(key, g_api.f(9, 0x10)),
                                  down ? JNI_TRUE : JNI_FALSE);
    }
    // FUN_18013b130 has no ExceptionCheck (0 vtable+0x720 calls)
}

void keyTick(JNIEnv* env, jobject key) {
    if (!key) return;
    jclass kb = g_api.accClass(9);
    if (g_api.version() > 0x19) {
        jobject in = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x40), in);
        if (in) env->DeleteLocalRef(in);
    } else {
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x30), env->GetIntField(key, g_api.f(9, 0x10)));
    }
    // FUN_18013b1f0 has no ExceptionCheck (0 vtable+0x720 calls)
}

bool containerOpen(JNIEnv* env) {
    JniRef mc(env, minecraft(env));
    if (mc.isNull()) return false;   // RECON guard: FUN_1800fc0f0 GetObjectField on mc is unguarded
    JniRef scr(env, field(env, mc.get(), g_api.f(0, 0x58)));       // currentScreen
    return !scr.isNull() && env->IsInstanceOf(scr.get(), g_api.cls(0x130));
}

int blockIdAt(JNIEnv* env, jobject world, int x, int y, int z) {
    // FUN_1800fc7f0 loads DAT_1802d72d0 (not 6f50) once into eax at 0x1800fc7fb; every version
    // test below compares that register (>= 0x1a at 0x1800fc814, > 0xd at 0x1800fca18).
    const int v = g_api.version72d0();
    jobject block = nullptr;
    if (v < 0xe) {
        block = env->CallObjectMethod(world, g_api.m(10, 0x38), x, y, z);
    } else {
        jobject pos = env->NewObject(g_api.cls(0xd8), g_api.m(18, 0x18), x, y, z);
        if (!pos) return 0;   // FUN_1800fc7f0: no ExceptionCheck anywhere (0 vtable+0x720 calls)
        jobject state = env->CallObjectMethod(world, g_api.m(10, 0x40), pos);
        env->DeleteLocalRef(pos);
        if (!state) return 0;                                    // RECON guard (FUN_1800fc7f0 has no null tests)
        block = env->CallObjectMethod(state, g_api.m(27, 0x10));
        env->DeleteLocalRef(state);
    }
    if (!block) return 0;                                        // RECON guard
    int id = 0;
    if (v > 0x19) {
        jobject reg = env->GetStaticObjectField(g_api.accClass(78), g_api.f(78, 0x10));
        if (reg) { id = env->CallIntMethod(reg, g_api.m(79, 0x10), block); env->DeleteLocalRef(reg); }
    } else {
        id = env->CallStaticIntMethod(g_api.cls(0x148), g_api.m(28, 0x18), block);
    }
    env->DeleteLocalRef(block);
    return id;
}

float getGamma(JNIEnv* env, jobject gs) {
    if (g_api.version() < 0x1a) return env->GetFloatField(gs, g_api.f(22, 0x40));
    return static_cast<float>(env->GetDoubleField(gs, g_api.f(22, 0x40)));
}

void setGamma(JNIEnv* env, jobject gs, float v) {
    if (g_api.version() < 0x1a) env->SetFloatField(gs, g_api.f(22, 0x40), v);
    else                         env->SetDoubleField(gs, g_api.f(22, 0x40), static_cast<double>(v));
}

void moveCursor(int x, int y, int durationMs) {
    HWND wnd = GetForegroundWindow();
    POINT cur; GetCursorPos(&cur);
    POINT dst{x, y}; ClientToScreen(wnd, &dst);
    const int dx = cur.x - dst.x, dy = cur.y - dst.y;
    const double dist = std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy);
    const int spread = static_cast<int>((dist / 500.0) * 60.0 + 1.0);
    const double lo = -spread, scale = 32767.0 / (spread - lo);
    const int cx = static_cast<int>(cur.x - (std::rand() / scale + lo + dx / 2));
    const int cy = static_cast<int>(cur.y - (std::rand() / scale + lo + dy / 2));
    // The step is a double (0x180155d44 divsd 1.0 / cvtsi2sd n); t is a float advanced in
    // double and rounded back each pass (cvtps2pd / addsd / cvtpd2ps, 0x180155def).
    const double step = 1.0 / static_cast<double>(static_cast<int>((dist / 500.0) * 50.0 + durationMs));
    float t = 0.0f;
    do {
        Sleep(1);
        const int ax = static_cast<int>((cx - cur.x) * t + cur.x);
        const int ay = static_cast<int>((cy - cur.y) * t + cur.y);
        const int bx = static_cast<int>((dst.x - cx) * t + cx);
        const int by = static_cast<int>((dst.y - cy) * t + cy);
        SetCursorPos(static_cast<int>((bx - ax) * t + ax), static_cast<int>((by - ay) * t + ay));
        t = static_cast<float>(static_cast<double>(t) + step);
    } while (1.0f > t);   // comiss 1.0, t; ja (0x180155e03)
    SetCursorPos(dst.x, dst.y);
}

} // namespace mu
} // namespace payload
