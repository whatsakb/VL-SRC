// See ClickerBase.h. Reconstructed from LiteDLL.dll (AutoClicker 0x1 / RightClicker 0x13).
#include "ClickerBase.h"
#include "../Api.h"
#include "../Bridge.h"
#include "../Trace.h"
#include "../Helpers.h"
#include "ItemFilters.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace payload {

// --- small JNI helpers ------------------------------------------------------------------
static jobject minecraft(JNIEnv* env) {
    return env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
}

static std::string jstr(JNIEnv* env, jstring s) {
    std::string out;
    if (!s) return out;
    if (const char* c = env->GetStringUTFChars(s, nullptr)) {
        out = c;
        env->ReleaseStringUTFChars(s, c);
    }
    env->DeleteLocalRef(s);
    return out;
}

// FUN_18013b290: a KeyBinding's key code. Legacy: int field keyCode (accessor 9 +0x10).
// Modern (>= 0x1a): the InputMappings$Input object in the same slot -> getKeyCode (70 +0x10).
// FUN_18013b290
int keyCodeOf(JNIEnv* env, jobject kb) {
    if (g_game.version < 0x1a) return env->GetIntField(kb, g_api.f(9, 0x10));
    JniRef in(env, env->GetObjectField(kb, g_api.f(9, 0x10)));
    return in.isNull() ? 0 : env->CallIntMethod(in.get(), g_api.m(70, 0x10));   // RECON guard
}

static int gameSettingsKeyCode(JNIEnv* env, int slot) {
    JniRef mc(env, minecraft(env));
    JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
    JniRef kb(env, env->GetObjectField(gs.get(), g_api.f(22, slot)));
    return kb.isNull() ? 0 : keyCodeOf(env, kb.get());   // RECON guard
}

// FUN_1800fb510: keyBindAttack (22 +0x10) physically held. A key code of -99 (LWJGL mouse
// button 1) means the attack bind is on the right button; anything else -> left button.
bool attackKeyHeld(JNIEnv* env) {
    const int vk = gameSettingsKeyCode(env, 0x10) == -99 ? VK_RBUTTON : VK_LBUTTON;
    return (GetKeyState(vk) >> 8) & 1;
}

// FUN_1800fb7a0: keyBindUseItem (22 +0x58); -100 (mouse button 0) -> left, else right.
bool useKeyHeld(JNIEnv* env) {
    const int vk = gameSettingsKeyCode(env, 0x58) == -100 ? VK_LBUTTON : VK_RBUTTON;
    return (GetKeyState(vk) >> 8) & 1;
}

// FUN_18013b130: KeyBinding.setKeyBindState. Legacy (int keyCode, boolean) at 9 +0x28,
// modern (InputMappings$Input, boolean) at 9 +0x38 -- both static.
void setKeyBindState(JNIEnv* env, jobject kb, bool down) {
    if (g_game.version > 0x19) {
        JniRef in(env, env->GetObjectField(kb, g_api.f(9, 0x10)));
        env->CallStaticVoidMethod(g_api.accClass(9), g_api.m(9, 0x38), in.get(),
                                  static_cast<jboolean>(down));
    } else {
        env->CallStaticVoidMethod(g_api.accClass(9), g_api.m(9, 0x28), keyCodeOf(env, kb),
                                  static_cast<jboolean>(down));
    }
}

// FUN_18013b1f0: KeyBinding.onTick -- same version split as setKeyBindState.
void keyBindOnTick(JNIEnv* env, jobject kb) {
    if (g_game.version > 0x19) {
        JniRef in(env, env->GetObjectField(kb, g_api.f(9, 0x10)));
        env->CallStaticVoidMethod(g_api.accClass(9), g_api.m(9, 0x40), in.get());
    } else {
        env->CallStaticVoidMethod(g_api.accClass(9), g_api.m(9, 0x30), keyCodeOf(env, kb));
    }
}

// FUN_1801424e0 / FUN_1801426e0: the shared readers in ItemFilters (UTF length + region read,
// 0x1801425a5 / 0x18014274c..0x180142784).
static std::string displayName(JNIEnv* env, jobject stack) { return itemfilter::displayName(env, stack); }
static bool stackEmpty(JNIEnv* env, jobject stack) { return itemfilter::stackEmpty(env, stack); }

// FUN_1800fa610: the held item (4 +0x58 getCurrentEquippedItem / getHeldItemMainhand) is a
// sword (class table +0x100 ItemSword / SwordItem).
bool holdingSword(JNIEnv* env, jobject player) {
    if (!player) return false;
    JniRef held(env, env->CallObjectMethod(player, g_api.m(4, 0x58)));
    if (stackEmpty(env, held.get())) return false;
    JniRef item(env, env->CallObjectMethod(held.get(), g_api.m(7, 0x20)));
    if (item.isNull()) return false;
    return env->IsInstanceOf(item.get(), g_api.cls(0x100)) == JNI_TRUE;
}

// FUN_1800fa7f0(env, player, whitelist). Entries are the lower-cased strings of message 111.
// Category keywords match by class (class table offsets):
//   "swords" 0x100  "shovels" 0x2d0  "axes" 0x108  "pickaxes" 0x2d8  "blocks" 0x2e0
// "hand" matches an empty hand; "slot N" matches hotbar slot N (currentItem + 1, 6 +0x30).
// Otherwise the lower-cased display name, then "%i" of Item.getIdFromItem (8 +0x30), are
// compared with every entry. An EMPTY list matches everything.
bool itemWhitelisted(JNIEnv* env, jobject player, const Setting& wl) {
    if (wl.items.empty()) return true;
    if (!player) return false;
    bool hand = false, swords = false, shovels = false, axes = false, pickaxes = false,
         blocks = false;
    for (const std::string& it : wl.items) {
        if (it == "hand") hand = true;
        if (it == "swords") swords = true;
        if (it == "shovels") shovels = true;
        if (it == "axes") axes = true;
        if (it == "pickaxes") pickaxes = true;
        if (it == "blocks") blocks = true;
        if (it.find("slot") != std::string::npos && it.size() > 5) {
            char* end = nullptr;
            const long n = std::strtol(it.c_str() + 5, &end, 10);
            if (*end == '\0') {
                JniRef inv(env, env->GetObjectField(player, g_api.f(4, 0x10)));
                const int cur = env->GetIntField(inv.get(), g_api.f(6, 0x30));
                if (cur + 1 == n) return true;
            }
        }
    }
    JniRef held(env, env->CallObjectMethod(player, g_api.m(4, 0x58)));
    if (stackEmpty(env, held.get())) return hand;
    JniRef item(env, env->CallObjectMethod(held.get(), g_api.m(7, 0x20)));
    if (item.isNull()) return false;
    auto is = [&](int off) { return env->IsInstanceOf(item.get(), g_api.cls(off)) == JNI_TRUE; };
    if ((swords && is(0x100)) || (shovels && is(0x2d0)) || (axes && is(0x108)) ||
        (pickaxes && is(0x2d8)) || (blocks && is(0x2e0)))
        return true;
    std::string name = displayName(env, held.get());
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const std::string& it : wl.items) if (it == name) return true;
    // 0x1800fae3f / 0x1800faeb8: getItem (7 +0x20) is called AGAIN on the held stack for the id
    // lookup (a fresh holder, freed after Item.getIdFromItem); the first item object is not reused.
    JniRef item2(env, env->CallObjectMethod(held.get(), g_api.m(7, 0x20)));
    const int id = env->CallStaticIntMethod(g_api.accClass(8), g_api.m(8, 0x30), item2.get());
    const std::string ids = std::to_string(id);           // "%i" (DAT_1801da6ec)
    for (const std::string& it : wl.items) if (it == ids) return true;
    return false;
}

ClickerBase* findClicker(int id) {
    return dynamic_cast<ClickerBase*>(findModule(id));
}

// FUN_1800fe460: the game window -- FindWindowW(L"LWJGL"), cached until the foreground
// window changes; falls back to the foreground window when not found.
static HWND gameWindow() {
    static HWND s_cached = nullptr, s_lastFg = nullptr;   // DAT_18a2f8a10 / DAT_18a2f8a18
    if (GetForegroundWindow() != s_lastFg) s_cached = nullptr;
    s_lastFg = GetForegroundWindow();
    if (!s_cached) {
        s_cached = FindWindowW(L"LWJGL", nullptr);
        if (!s_cached) return GetForegroundWindow();
    }
    return s_cached;
}

// FUN_180139950: the game has input focus. Legacy Minecraft.inGameHasFocus (0 +0x10);
// modern (> 0x19) MouseHelper.mouseGrabbed (0 +0x98 -> 55 +0x10).
static bool inGameHasFocus(JNIEnv* env, jobject mc) {
    if (g_game.version > 0x19) {
        JniRef mh(env, env->GetObjectField(mc, g_api.f(0, 0x98)));
        return env->GetBooleanField(mh.get(), g_api.f(55, 0x10)) == JNI_TRUE;
    }
    return env->GetBooleanField(mc, g_api.f(0, 0x10)) == JNI_TRUE;
}

// --- engine -------------------------------------------------------------------------------
ClickEngine::ClickEngine(int t, Setting* c, Setting* w, Setting* h, Setting* r, Setting* j)
    : type(t), holdToClick(h), jitter(j), randomization(r), cps(c), whitelist(w) {
    if (t == 0)      { downMsg = WM_LBUTTONDOWN; upMsg = WM_LBUTTONUP; buttonMask = MK_LBUTTON; }
    else if (t == 1) { downMsg = WM_RBUTTONDOWN; upMsg = WM_RBUTTONUP; buttonMask = MK_RBUTTON; }
}

namespace {
struct FindWnd { DWORD pid; HWND hwnd; };
BOOL CALLBACK enumProc(HWND w, LPARAM p) {          // FUN_180172200
    auto* f = reinterpret_cast<FindWnd*>(p);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (f->pid != pid) return TRUE;
    f->hwnd = w;
    SetLastError(0);
    return FALSE;
}
LPARAM cursorLParam(HWND w) {
    POINT p{};
    if (GetCursorPos(&p)) ScreenToClient(w, &p);
    return MAKELPARAM(static_cast<WORD>(p.x), static_cast<WORD>(p.y));
}
} // namespace

// With "Hold to click": the physical button (GetKeyState). Without: the game process owns
// the foreground window.
bool ClickEngine::buttonActive() const {
    if (holdToClick->bValue) return (GetKeyState(type == 0 ? VK_LBUTTON : VK_RBUTTON) >> 8) & 1;
    FindWnd f{GetCurrentProcessId(), nullptr};
    if (!EnumWindows(enumProc, reinterpret_cast<LPARAM>(&f)) && GetLastError() == 0)
        return GetForegroundWindow() == f.hwnd;
    return GetForegroundWindow() == nullptr;
}

// Clicks are window messages to the foreground window (SendMessageW), not injected input.
// With Jitter on, each press also picks a new random view offset in (-7, 7) per axis,
// spread over (|dx|+|dy|)*0.45 client ticks.
void ClickEngine::press() {
    HWND w = GetForegroundWindow();
    SendMessageW(w, downMsg, buttonMask, cursorLParam(w));
    if (jitter->bValue) {
        // double arithmetic (divsd 2340.5, subsd 7.0, mulsd 0.45; cvtpd2ps / cvttsd2si)
        jitterDX = static_cast<float>(std::rand() / 2340.5 - 7.0);
        jitterDY = static_cast<float>(std::rand() / 2340.5 - 7.0);
        jitterSteps = jitterLeft =
            static_cast<int>(static_cast<double>(std::fabs(jitterDY) + std::fabs(jitterDX)) * 0.45);
    }
}

void ClickEngine::release() {
    HWND w = GetForegroundWindow();
    SendMessageW(w, upMsg, buttonMask, cursorLParam(w));
}

// Milliseconds until the next click. cps = lo + 1 + randInt(0, hi - lo) (the original reads
// the range's inner floats, stored /1000). Randomization (enum selected):
//   0 Normal  1000/cps.
//   1 Extra   bursts that keep the previous delay for 1-6 (1 in 5) or 5-15 clicks, a +40..85
//             ms pause 1 in 10 (1 in 6 in a drop phase), and every 75-200 clicks a 7-15
//             click drop phase adding +25 or +50 (randInt is inclusive at both ends).
//   2 Extra+  cps x1.2; bursts 1-6 (1 in 7) or 2-5; drop phases every 10-40 clicks adding
//             15-35 or 30-50, plus 30-60 one time in 6.
int ClickEngine::nextDelay() {
    // cvttss2si of the halves' display floats (+0x230/+0x238 -> +0x234), as the original reads
    int lo = cps->rangeLo ? static_cast<int>(cps->rangeLo->fDisp) : 0;
    int hi = cps->rangeHi ? static_cast<int>(cps->rangeHi->fDisp) : 0;
    int mode = 1;                                   // no enum -> Extra
    if (randomization) {
        mode = randomization->selected;
        if (mode == 2) {
            lo = static_cast<int>(lo * 0.2 + lo);
            hi = static_cast<int>(hi * 0.2 + hi);
        }
    }
    if (hi - lo > 0) lo = lo + 1 + randInt(0, hi - lo);
    if (mode == 0) { baseDelay = 1000 / (lo ? lo : 1); return baseDelay; }   // RECON guard (idiv by 0)
    // NOTE: the original divides by lo unguarded in mode 0.
    if (lo == 0) lo = 1;

    if (mode != 1) {   // Extra+
        if (!inBurst) {
            baseDelay = 1000 / lo;
            if (randInt(0, 6) == 1) { inBurst = true; burstLen = randInt(0, 5) + 1; }
            else if (randInt(0, 10) == 1) { inBurst = true; burstLen = randInt(0, 3) + 2; }
        }
        if (inBurst && ++burstCount >= burstLen) { burstCount = 0; inBurst = false; }
        if (randInt(0, 0x30) % (dropMode ? 6 : 10) == 0 && !inBurst)
            baseDelay += randInt(0, 0x2d) + 0x28;
        if (dropMode) {
            if (++dropCounter >= dropLen) {
                dropMode = false;
                nextDropAt = randInt(0, 0x1e) + 10;
                dropCounter = 0;
            }
            int extra = randInt(0, 5) == 3 ? randInt(0, 0x14) + 0x1e : randInt(0, 0x14) + 0xf;
            if (randInt(0, 5) == 1) extra += randInt(0, 0x1e) + 0x1e;
            return baseDelay + extra;
        }
    } else {           // Extra
        if (!inBurst) {
            baseDelay = 1000 / lo;
            if (randInt(0, 4) == 1) { inBurst = true; burstLen = randInt(0, 5) + 1; }
            else if (randInt(0, 10) != 1 && randInt(0, 10) == 1) {
                inBurst = true; burstLen = randInt(0, 10) + 5;
            }
        }
        if (inBurst && ++burstCount >= burstLen) { burstCount = 0; inBurst = false; }
        if (randInt(0, 0x30) % (dropMode ? 6 : 10) == 0 && !inBurst)
            baseDelay += randInt(0, 0x2d) + 0x28;
        if (dropMode) {
            if (++dropCounter >= dropLen) {
                dropMode = false;
                nextDropAt = randInt(0, 0x7d) + 0x4b;
                dropCounter = 0;
            }
            return baseDelay + (randInt(0, 5) == 3 ? 0x32 : 0x19);
        }
    }
    if (++counter >= nextDropAt) {
        dropMode = true;
        counter = 0;
        dropLen = randInt(0, 8) + 7;
    }
    return baseDelay;
}

// FUN_180015d10 (start of both clickers' slot 10): ease the accumulator toward the target
// offset over jitterSteps ticks, then keep only the sub-pixel remainder.
void ClickEngine::jitterStep() {
    if (!jitter->bValue) return;
    if (jitterLeft > 0) {
        --jitterLeft;
        jitterX += jitterDX / static_cast<float>(jitterSteps);
        jitterY += jitterDY / static_cast<float>(jitterSteps);
        return;
    }
    jitterX = std::fmod(jitterX, 1.0f);
    jitterY = std::fmod(jitterY, 1.0f);
}

// FUN_180016bd0 (slot 13): turn the whole-pixel part of the accumulator into a view change
// via Entity.setAngles (2 +0x110; rotateTowards on modern), scaled like vanilla mouse look
// ((sens*0.6+0.2)^3 * 8). Pitch sign flips at > 0x19. Only in a world with no GUI open.
void ClickEngine::jitterApply(JNIEnv* env) {
    if (!jitter->bValue) return;
    if (jitterX == 0.0f && jitterY == 0.0f) return;
    env->PushLocalFrame(100);
    {
        JniRef mc(env, minecraft(env));
        JniRef world(env, env->GetObjectField(mc.get(), g_api.f(0, 0x20)));
        JniRef player(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));
        bool skip = true;
        if (!world.isNull()) {
            JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
            skip = !(screen.isNull() && !player.isNull());
        }
        if (!skip) {
            JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
            float sens = g_game.version < 0x1a
                ? env->GetFloatField(gs.get(), g_api.f(22, 0x18))
                : static_cast<float>(env->GetDoubleField(gs.get(), g_api.f(22, 0x18)));
            const float dy = g_game.version > 0x19 ? jitterY : -jitterY;
            sens = sens * 0.6f + 0.2f;
            sens = sens * sens * sens * 8.0f;
            const float yaw = static_cast<float>(static_cast<int>(jitterX)) * sens;
            const float pitch = static_cast<float>(static_cast<int>(dy)) * sens;
            env->CallVoidMethod(player.get(), g_api.m(2, 0x110),
                                static_cast<double>(yaw), static_cast<double>(pitch));
            jitterX = std::fmod(jitterX, 1.0f);
            jitterY = std::fmod(jitterY, 1.0f);
        }
    }
    env->PopLocalFrame(nullptr);
}

// FUN_180015f50(player, limit): empty slots among the first `limit` entries of
// InventoryPlayer.mainInventory (FUN_180141490: legacy array 6 +0x10; modern list 6 +0x18
// -> 47 +0x18 to an array).
static int emptySlots(JNIEnv* env, jobject player, int limit) {
    JniRef inv(env, env->GetObjectField(player, g_api.f(4, 0x10)));
    if (inv.isNull()) return 0;   // RECON guard
    jobjectArray arr = nullptr;
    if (g_game.version < 0x13) {                       // FUN_180141490: < 0x13 array
        arr = static_cast<jobjectArray>(env->GetObjectField(inv.get(), g_api.f(6, 0x10)));
    } else {
        JniRef list(env, env->GetObjectField(inv.get(), g_api.f(6, 0x18)));
        if (!list.isNull())   // RECON guard
            arr = static_cast<jobjectArray>(env->CallObjectMethod(list.get(), g_api.m(47, 0x18)));
    }
    if (!arr) return 0;   // RECON guard
    // FUN_180141490 fetches EVERY element, re-evaluating GetArrayLength each pass (0x18014165c).
    std::vector<JniRef> stacks;
    for (jsize i = 0; i < env->GetArrayLength(arr); ++i) {
        jobject s = env->GetObjectArrayElement(arr, i);
        stacks.emplace_back(env, s);
        if (s) env->DeleteLocalRef(s);
    }
    env->DeleteLocalRef(arr);
    // FUN_180015f50: index != limit; a stack that is not empty per vtable[0] is re-tested inline
    // (toString "tile.air", then displayName "Air") at 0x18001609e..0x180016162.
    int n = 0;
    for (size_t i = 0; i < stacks.size() && i != static_cast<size_t>(limit); ++i) {
        jobject s = stacks[i].get();
        if (stackEmpty(env, s)) { ++n; continue; }
        // toString read as GetStringUTFLength / GetStringUTFRegion / DeleteLocalRef
        // (0x1800160ce, 0x1800160f2, 0x180016108).
        std::string ts;
        if (jstring t = static_cast<jstring>(env->CallObjectMethod(s, g_api.m(23, 0x10)))) {  // RECON guard
            const jsize len = env->GetStringUTFLength(t);
            ts.assign(static_cast<size_t>(len), static_cast<char>(0));
            env->GetStringUTFRegion(t, 0, len, len ? &ts[0] : nullptr);
            env->DeleteLocalRef(t);
        }
        if (ts.find("tile.air") != std::string::npos || displayName(env, s) == "Air") ++n;
    }
    return n;
}

// FUN_180016350 ("Inventory fill", shift held in a container screen): click the hovered slot
// (37 +0x30, slotNumber 38 +0x10) once while the cursor stack (6 +0x38) is empty and there
// is room -- an empty slot among the first 9 (36 in a chest, class 0x340), or slot >= 36.
void ClickEngine::inventoryFill(JNIEnv* env, jobject mc, jobject screen) {
    const bool chest = env->IsInstanceOf(screen, g_api.cls(0x340)) == JNI_TRUE;
    JniRef slot(env, env->GetObjectField(screen, g_api.f(37, 0x30)));
    if (slot.isNull()) return;
    const int slotNum = env->GetIntField(slot.get(), g_api.f(38, 0x10));
    if (slotNum <= 0) return;
    JniRef player(env, env->GetObjectField(mc, g_api.f(0, 0x18)));
    JniRef inv(env, env->GetObjectField(player.get(), g_api.f(4, 0x10)));
    JniRef cursor(env, env->GetObjectField(inv.get(), g_api.f(6, 0x38)));
    // FUN_180016350: holder vtable[0] = FUN_1801426e0, then displayName == "Air" AGAIN
    // (0x180016697..0x1800166d7).
    if (!stackEmpty(env, cursor.get()) && displayName(env, cursor.get()) != "Air") return;
    // The player is re-read for emptySlots (0x1800166d9..0x1800166f8, passed at 0x180016769).
    JniRef player2(env, env->GetObjectField(mc, g_api.f(0, 0x18)));
    const int empty = emptySlots(env, player2.get(), chest ? 36 : 9);
    if (lastSlot != slotNum && (empty > 0 || slotNum >= 36)) {
        press();
        release();
        lastSlot = slotNum;
    }
}

// --- module -------------------------------------------------------------------------------
void ClickerBase::onEnable() {                      // FUN_180015c60
    if (!m_engine) return;
    if (!m_engine->running && m_engine->stopped) {
        m_engine->stopped = false;
        m_engine->running = true;
        HANDLE h = static_cast<HANDLE>(trackedThread(&ClickerBase::threadThunk, this));
        if (h) CloseHandle(h);
    }
}

void ClickerBase::onDisable() {                     // FUN_180015cd0
    if (m_engine) m_engine->running = false;
}

void ClickerBase::onRenderTickStart(JNIEnv* env) {  // FUN_180015d00
    if (m_engine) m_engine->jitterApply(env);
}

unsigned long __stdcall ClickerBase::threadThunk(void* self) {
    static_cast<ClickerBase*>(self)->thread();
    return 0;
}

// FUN_180015b60: every 5 ms, inside a local frame of 100: for the left clicker, slot 32
// (Break blocks) may take the turn; otherwise one pass of the click core.
void ClickerBase::thread() {
    JNIEnv* env = nullptr;
    if (g_vm) g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr);
    bool released = false;                          // local_28
    while (m_engine->running) {
        Sleep(5);
        if (!env) continue;   // RECON guard: the original runs the pass with a null env
        env->PushLocalFrame(100);
        if (!(m_engine->type == 0 && breakBlocks(env))) clickOnce(env, released);
        env->PopLocalFrame(nullptr);
    }
    if (g_vm && env) g_vm->DetachCurrentThread();
    m_engine->stopped = true;
}

// FUN_180015150: one click (press, hold, release, wait) when everything allows it.
void ClickerBase::clickOnce(JNIEnv* env, bool& released) {
    ClickEngine& e = *m_engine;
    JniRef mc(env, minecraft(env));
    JniRef player(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    // GuiContainer (class 0x130) && slot 28. IsInstanceOf(null, X) is true in JNI; the
    // original makes the same call, and noScreen dominates every later use.
    const bool invScreen = env->IsInstanceOf(screen.get(), g_api.cls(0x130)) && inventoryFillOn();
    const bool noScreen = screen.isNull();
    if (!noScreen && !invScreen) return;
    if (GetForegroundWindow() != gameWindow()) return;
    if (!e.buttonActive()) { released = true; return; }
    if (released) {          // first pass after the button went down: 50 ms + Start Delay
        released = false;
        Sleep(50);
        const int d = startDelay();
        if (d > 0) Sleep(d);
        return;
    }
    const bool allowed = !e.whitelist->wlEnabled ||
                         itemWhitelisted(env, player.get(), *e.whitelist) || !noScreen;
    if (!allowed || suppress(env, player.get())) return;

    // Split the delay: d = delay-5 (45 when delay <= 55); the held share is (1-r) with
    // r = (30..39 + (145-min(d,99))/100*40) / 100.
    const int delay = e.nextDelay();
    int d = delay - 5;
    if (delay <= 0x37) d = 0x2d;
    const int c = d < 99 ? d : 99;
    const double r = ((std::rand() % 10 + 0x1e) + ((0x91 - c) / 100.0) * 40.0) / 100.0;
    const DWORD downMs = static_cast<DWORD>((1.0 - r) * d);
    const DWORD upMs = static_cast<DWORD>(d * r);
    if (!e.buttonActive()) { released = true; return; }

    if (e.type == 0) {
        // Minecraft.entityRenderer (0 +0x48) is read on every version (0x1800154fa), then
        // FUN_1800ede90: pointedEntity (15 +0x10) from the renderer, or on >= 0x23 from a fresh
        // getMinecraft() (0x1800ededc) -- the renderer object goes unused there.
        JniRef renderer(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));
        jobject from = renderer.get();
        JniRef freshMc;
        if (g_game.version > 0x22) { freshMc = JniRef(env, minecraft(env)); from = freshMc.get(); }
        // NOTE: the original has no null check here (GetObjectField on a null renderer).
        JniRef pointed(env, from ? env->GetObjectField(from, g_api.f(15, 0x10)) : nullptr);   // RECON guard
        if (triggerOn() && pointed.isNull()) return;
        // Combo assist: skip while on the ground and the target is still in hurt time > 12.
        if (comboAssistOn() && !pointed.isNull() &&
            env->GetBooleanField(player.get(), g_api.f(2, 0xb0)) &&
            env->GetIntField(pointed.get(), g_api.f(2, 0x90)) > 12)
            return;
    }

    // GetAsyncKeyState is only polled for the left clicker in a container screen with
    // Inventory fill on (0x180015698..0x1800156dd): LSHIFT first, RSHIFT only if LSHIFT is up.
    if (e.type != 0 || !invScreen || noScreen ||
        !(GetAsyncKeyState(VK_LSHIFT) < 0 || GetAsyncKeyState(VK_RSHIFT) < 0)) {
        if (!inGameHasFocus(env, mc.get())) return;
#ifdef VAPE_TRACE
        LARGE_INTEGER qf, q0, q1, q2, q3; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&q0);
        auto ms = [&](LARGE_INTEGER a, LARGE_INTEGER b) { return (double)(b.QuadPart - a.QuadPart) * 1000.0 / qf.QuadPart; };
#endif
        e.press();
#ifdef VAPE_TRACE
        QueryPerformanceCounter(&q1);
#endif
        const bool bh = blockhit(env, e, mc.get(), player.get());   // slot 31
        ClickerBase* rc = findClicker(0x13);
        if (bh && rc && rc->engine()) {    // blockhit: right button down for the held time
            rc->engine()->press();
            Sleep(downMs);
            rc->engine()->release();
        } else {
            // NOTE: with bh set and no RightClicker the original releases through a null
            // engine pointer; here it just holds.
            Sleep(downMs);
        }
#ifdef VAPE_TRACE
        QueryPerformanceCounter(&q2);
#endif
        e.release();
        Sleep(upMs);
#ifdef VAPE_TRACE
        QueryPerformanceCounter(&q3);
        VTRACE("click mode=%d lo=%d hi=%d delay=%d down=%u up=%u | press %.2f hold %.2f release+up %.2f total %.2f",
               e.randomization ? e.randomization->selected : -1, e.cps->loValue(), e.cps->hiValue(), delay, downMs, upMs, ms(q0, q1), ms(q1, q2), ms(q2, q3), ms(q0, q3));
#endif
        return;
    }
    // shift held in a container screen: inventory fill. The screen is re-read only as a null
    // test; FUN_180016350 gets the screen read at the top (0x1800156e3 holder -> r9 0x18001583f).
    JniRef again(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    if (!again.isNull()) e.inventoryFill(env, mc.get(), screen.get());
}

} // namespace payload
