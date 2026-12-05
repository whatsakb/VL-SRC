// Payload-side Throwpot -- module id 0x5.
//
// slot 2 (FUN_1800e8e70): if not already running (+0x278), mark running, clear the item
// queue and start the worker FUN_1800e8e00, which attaches to the JVM, runs FUN_1800e8720
// once, detaches and clears +0x278. There is no slot 4: the module is a press-to-use action.
//
// FUN_1800e8720 (one run):
//   PushLocalFrame(100); mc; player; saved = player.inventory.currentItem (acc 6 +0x30);
//   useKey = gameSettings.keyBindUseItem (acc 22 +0x58); dropKey = keyBindDrop (+0x20);
//   collect (FUN_1800e76b0);
//   for each queued (slot, soup):
//       selectSlot(slot)
//       useKey down, onTick, Sleep(51), up
//       if soup: dropKey down, onTick, Sleep(51), up      -- drops the empty bowl
//       Sleep(Delay)
//   selectSlot(saved); PopLocalFrame
//
// FUN_1800e76b0 (collect): hotbar stacks 0-8, shuffled when Random is on (mt19937 seeded
// from the system ms clock, MSVC std::shuffle); for each non-empty stack with an item:
//   pot  = Type in {Both, Pots} && isHealPotion        (FUN_1800fba40)
//   soup = Type in {Both, Soup} && isSoup              (FUN_1800fbfd0)
//   Mode Single : the first pot/soup found is queued and the scan stops.
//   Mode Dynamic: queue while health + healed <= 20; a pot heals 8 when its first effect's
//                 toString contains " x " (amplifier >= 1, Instant Health II) else 4; soup 8.
#include "Throwpot.h"
#include "ModuleUtil.h"
#include "ItemFilters.h"
#include "../Api.h"
#include "../Helpers.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <random>
#include <utility>

namespace payload {

static void initInt(Setting& s, int idx, int v) { s.type = Setting::Int; s.idx = idx; s.iValue = v; }
static void initBool(Setting& s, int idx, bool v) { s.type = Setting::Bool; s.idx = idx; s.bValue = v; }
static void initEnum(Setting& s, int idx) { s.type = Setting::Enum; s.idx = idx; s.selected = 0; }

Throwpot::Throwpot() : PayloadModule(0x5) {
    initInt(m_delay, 0, 100);
    initInt(m_scrollDelay, 1, 25);
    initBool(m_scroll, 0, false);
    initBool(m_random, 1, false);
    m_scrollDelay.parent = &m_scroll;
    initEnum(m_type, 5);    // option values {0,1,2}
    initEnum(m_mode, 6);    // option values {0,1}
    addSetting(&m_random);
    addSetting(&m_scroll);
    addSetting(&m_delay);
    addSetting(&m_scrollDelay);
    addSetting(&m_type);
    addSetting(&m_mode);
}

void Throwpot::onEnable() {
    bool expected = false;
    if (!m_busy.compare_exchange_strong(expected, true)) return;
    m_queue.clear();
    HANDLE h = static_cast<HANDLE>(trackedThread(&Throwpot::workerThunk, this));
    if (h) CloseHandle(h);
}

unsigned long __stdcall Throwpot::workerThunk(void* p) {
    auto* self = static_cast<Throwpot*>(p);
    JNIEnv* env = nullptr;
    if (g_vm && g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) == JNI_OK) {
        self->run(env);
        g_vm->DetachCurrentThread();
    }
    self->m_busy = false;
    return 0;
}

static void tap(JNIEnv* env, jobject key) {
    mu::setKeyState(env, key, true);
    mu::keyTick(env, key);
    Sleep(0x33);
    mu::setKeyState(env, key, false);
}

void Throwpot::run(JNIEnv* env) {
    env->PushLocalFrame(100);
    JniRef mc(env, mu::minecraft(env));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    JniRef inv(env, mu::field(env, player.get(), g_api.f(4, 0x10)));
    // RECON guard: FUN_1800e8720 has no null test (GetIntField on a null inventory).
    if (player.isNull() || inv.isNull()) { env->PopLocalFrame(nullptr); return; }
    const int saved = env->GetIntField(inv.get(), g_api.f(6, 0x30));
    JniRef gs(env, mu::field(env, mc.get(), g_api.f(0, 0x50)));
    JniRef useKey(env, mu::field(env, gs.get(), g_api.f(22, 0x58)));
    JniRef dropKey(env, mu::field(env, gs.get(), g_api.f(22, 0x20)));

    collect(env, player.get());
    for (const auto& q : m_queue) {
        selectSlot(env, q.first);
        tap(env, useKey.get());
        if (q.second) tap(env, dropKey.get());
        Sleep(static_cast<DWORD>(m_delay.iValue));
    }
    selectSlot(env, saved);
    env->PopLocalFrame(nullptr);
}

// The shuffle of FUN_1800e76b0 (0x1800e7a06..0x1800e7add): MSVC std::shuffle with an
// mt19937 (FUN_180017310), transliterated so the draws do not depend on the recon's STL
// (_Rng_from_urng, 32 bits per call): for i in 1..n-1 draw ret/mask until mask >= i; accept
// when ret/(i+1) < mask/(i+1) || mask%(i+1) == i, else redraw; swap(v[i], v[ret%(i+1)]).
template <class T>
static void shuffleMt(std::vector<T>& v, std::mt19937& g) {
    const uint64_t n = v.size();
    for (uint64_t i = 1; i < n; ++i) {
        const uint64_t range = i + 1;
        uint64_t ret, mask;
        for (;;) {
            ret = 0; mask = 0;
            do {
                ret = (ret << 31) << 1;
                uint64_t r;
                do { r = static_cast<uint32_t>(g()); } while (r > 0xffffffffull);
                ret |= r;
                mask = ((mask << 31) << 1) | 0xffffffffull;
            } while (mask < i);
            if (ret / range < mask / range || mask % range == i) break;
        }
        const uint64_t j = ret % range;
        if (j != i) std::swap(v[i], v[j]);
    }
}

void Throwpot::collect(JNIEnv* env, jobject player) {
    std::vector<JniRef> stacks = mu::inventoryStacks(env, player);
    const float health = env->CallFloatMethod(player, g_game.mGetHealth);   // 0x1800e77eb,
                                                                           // before the shuffle
    std::vector<std::pair<int, JniRef*>> hotbar;          // (slot, stack)
    for (int i = 0; i < 9 && i < static_cast<int>(stacks.size()); ++i)
        hotbar.emplace_back(i, &stacks[i]);
    if (m_random.bValue) {
        // Seed = _Xtime_get_ticks() / 10000 (FUN_18018e498, 0x1800e79a3): the SYSTEM clock in
        // ms since 1970, low 32 bits.
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        std::mt19937 rng(static_cast<uint32_t>(ms));
        shuffleMt(hotbar, rng);
    }
    int healed = 0;
    // Type / Mode re-read at each use (0x1800e7ca2, 0x1800e7cd9, 0x1800e7d19, 0x1800e7f85).
    for (auto& h : hotbar) {
        jobject stack = h.second->get();
        if (itemfilter::stackEmpty(env, stack)) continue;   // holder vtable[0] = FUN_1801426e0
        // getItem once (0x1800e7be8) into a holder; no ExceptionCheck in FUN_1800e76b0. A null
        // item skips the stack (FUN_180172410 test at 0x1800e7c45). The item is reused for the
        // effect string below (0x1800e7d35), not fetched again.
        JniRef item(env, env->CallObjectMethod(stack, g_api.m(7, 0x20)));
        if (item.isNull()) continue;
        const bool pot  = (m_type.selected == 0 || m_type.selected == 1) && mu::isHealPotion(env, stack);
        const bool soup = (m_type.selected == 0 || m_type.selected == 2) && mu::isSoup(env, stack);
        if (pot) {
            if (m_mode.selected == 1) { m_queue.emplace_back(h.first, false); break; }
            const int amount = mu::firstEffectString(env, item.get(), stack).find(" x ") != std::string::npos ? 8 : 4;
            if (static_cast<float>(healed + amount) + health <= 20.0f) {
                healed += amount;
                m_queue.emplace_back(h.first, false);
            }
        }
        if (soup) {
            if (m_mode.selected == 1) { m_queue.emplace_back(h.first, true); break; }
            if (static_cast<float>(healed + 8) + health <= 20.0f) {
                healed += 8;
                m_queue.emplace_back(h.first, true);
            }
        }
    }
}

void Throwpot::selectSlot(JNIEnv* env, int slot) {
    JniRef mc(env, mu::minecraft(env));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    JniRef inv(env, mu::field(env, player.get(), g_api.f(4, 0x10)));
    if (inv.isNull()) return;   // RECON guard: FUN_1800e8240 has no null test
    const jfieldID cur = g_api.f(6, 0x30);
    if (!m_scroll.bValue) { env->SetIntField(inv.get(), cur, slot); return; }
    // Scroll: walk one slot per Scroll Delay, writing every intermediate slot. The inventory
    // is read again for the first GetIntField and before every SetIntField (0x1800e8467,
    // 0x1800e855e).
    int i;
    { JniRef inv2(env, mu::field(env, player.get(), g_api.f(4, 0x10)));
      i = env->GetIntField(inv2.get(), cur); }
    for (;;) {
        for (;;) {
            { JniRef inv3(env, mu::field(env, player.get(), g_api.f(4, 0x10)));
              env->SetIntField(inv3.get(), cur, i); }
            Sleep(static_cast<DWORD>(m_scrollDelay.iValue));
            if (slot <= i) break;
            ++i;
        }
        if (i <= slot) break;
        --i;
    }
}

} // namespace payload
