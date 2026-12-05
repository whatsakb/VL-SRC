// Payload-side ChestSteal -- reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0x10 (VERIFIED, PAYLOAD_UNDERSTANDING.md §14.2: idx multiset 0,2,3,4,5)
//   ctor        FUN_18001c550      vtable 0x1801d9da8
//   slot 6      FUN_18001c9e0  onLivingUpdate (480 lines)
//   slot 25     FUN_18001c860  scalar deleting destructor (nothing module-specific)
//   helpers     FUN_1800fdfc0 check-in-menu, FUN_180104a50 chest inventory, FUN_1801416a0
//               player inventory slot, FUN_1801426e0 ItemStack "empty", FUN_1800fc2e0 shift-
//               click, FUN_18001d750 std::shuffle(rand), FUN_18001d880 + FUN_18001c8a0 sort
//
// Per update, while a chest GUI is open: collect the chest slots holding a non-empty,
// non-blacklisted stack; optionally shuffle them and order them by grid distance from the
// last slot taken; shift-click the first one once the rolled Delay has passed since the last
// click. When nothing is left (or the player's inventory has no free slot) the module waits
// rand()%100 + 100 ms and closes the screen, unless Keep open is set.
#include "ItemFilters.h"
#include "ChestSteal.h"
#include "../Api.h"
#include "../Helpers.h"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace payload {

namespace {

int g_lastSlot = -1;   // DAT_1802d0538

int64_t nowMs() {      // _Xtime_get_ticks() / 10000
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string jstr(JNIEnv* env, jobject s) {
    if (!s) return {};
    const char* u = env->GetStringUTFChars(static_cast<jstring>(s), nullptr);
    std::string r(u ? u : "");
    if (u) env->ReleaseStringUTFChars(static_cast<jstring>(s), u);
    return r;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// accessor 31 +0x18 getUnformattedText, when bound (FUN_18016a210 / FUN_1801341a0).
std::string componentText(JNIEnv* env, jobject comp) {
    jmethodID m = g_api.m(31, 0x18);
    if (!comp || !m) return {};
    jobject s = env->CallObjectMethod(comp, m);
    std::string r = jstr(env, s);
    if (s) env->DeleteLocalRef(s);
    return r;
}

// FUN_1801426e0: shared with the item filters (itemfilter::stackEmpty: GetStringUTFLength +
// GetStringUTFRegion read of toString, 0x18014274c / 0x18014276f / 0x180142784).
static bool stackEmpty(JNIEnv* env, jobject stack) { return itemfilter::stackEmpty(env, stack); }

// FUN_1800fb020 -- the shared stack list matcher, see ItemFilters.h.
bool blacklisted(JNIEnv* env, jobject stack, const Setting& list) {
    return itemfilter::stackListed(env, stack, list);
}

// FUN_180104a50: the chest's IInventory. < 0x1a GuiChest.lowerChestInventory (accessor 83
// +0x10); else screen.container (accessor 37 +0x40) .lowerChestInventory (accessor 88 +0x10).
jobject chestInventory(JNIEnv* env, jobject screen) {
    if (g_api.version() < 0x1a) return env->GetObjectField(screen, g_api.f(83, 0x10));
    jobject cont = env->GetObjectField(screen, g_api.f(37, 0x40));
    if (!cont) return nullptr;   // RECON guard: not in FUN_180104a50 (COVERAGE.md spot check)
    jobject inv = env->GetObjectField(cont, g_api.f(88, 0x10));
    env->DeleteLocalRef(cont);
    return inv;
}

// FUN_1800fdfc0 "Check in menu": true when the open container looks like a real chest.
//   localized = lower(new ChatComponentTranslation("container.chest", {}).getUnformattedText())
//               (accessor 87 +0x10 <init>(String, Object[]) on class-table entry 0x358)
//   modern (> 0x19): screen.title (accessor 33 +0x28).getString() == localized  -- the title
//               is NOT lower-cased in the original, so a capitalised title never matches
//   legacy: name = lower(< 0xe: inv.getInventoryName (84 +0x20)
//                        else : inv.getDisplayName (86 +0x20) -> getUnformattedText)
//           custom = < 0xe: inv.hasCustomInventoryName (84 +0x28) else hasCustomName (86 +0x18)
//           real chest = !custom || name == localized
bool looksLikeChest(JNIEnv* env, jobject screen) {
    jclass tr = g_api.cls(0x358);
    jmethodID ctor = g_api.m(87, 0x10);
    if (!tr || !ctor) return true;   // NOTE: recon guard -- unresolved on this version
    jstring key = env->NewStringUTF("container.chest");
    // NewObjectArray(0, class table 0x20 = java/lang/Object, null) (0x1800fe040)
    jobjectArray none = env->NewObjectArray(0, g_api.cls(0x20), nullptr);
    jobject comp = env->NewObject(tr, ctor, key, none);
    const std::string localized = lower(componentText(env, comp));
    if (comp) env->DeleteLocalRef(comp);
    env->DeleteLocalRef(none);
    env->DeleteLocalRef(key);

    // FUN_1800fdfc0 reads two globals: the modern test is DAT_1802d72d0 (cmp 0x1a / jl at
    // 0x1800fe0e6); the legacy name (FUN_1801341a0, 0x1801341ba) and hasCustomName (0x1800fe326)
    // tests read DAT_1802d6f50.
    const int v = g_api.version();
    if (g_api.version72d0() > 0x19) {
        jobject title = env->GetObjectField(screen, g_api.f(33, 0x28));
        jobject s = title ? env->CallObjectMethod(title, g_api.m(31, 0x10)) : nullptr;
        const bool same = jstr(env, s) == localized;
        if (s) env->DeleteLocalRef(s);
        if (title) env->DeleteLocalRef(title);
        return same;
    }
    jobject inv = chestInventory(env, screen);
    if (!inv) return true;
    std::string name;
    bool custom;
    if (v < 0xe) {
        jobject n = env->CallObjectMethod(inv, g_api.m(84, 0x20));
        name = jstr(env, n);
        if (n) env->DeleteLocalRef(n);
        custom = env->CallBooleanMethod(inv, g_api.m(84, 0x28)) != JNI_FALSE;
    } else {
        // FUN_1801341a0 reads the name only while DAT_1802d6f50 < 0x1a (0x1801341ba); at >= 0x1a
        // the buffer stays empty. hasCustomName is still called (0x1800fe326).
        if (v < 0x1a) {
            jobject c = env->CallObjectMethod(inv, g_api.m(86, 0x20));
            name = componentText(env, c);
            if (c) env->DeleteLocalRef(c);
        }
        custom = env->CallBooleanMethod(inv, g_api.m(86, 0x18)) != JNI_FALSE;
    }
    env->DeleteLocalRef(inv);
    return !custom || lower(name) == localized;
}

// FUN_1801416a0 + holder vtable[0] (= FUN_1801426e0): is player-inventory slot i empty?
// < 0x13: InventoryPlayer.mainInventory (accessor 6 +0x10, ItemStack[]); else accessor 6
// +0x18 (a list) through accessor 47 +0x18 (List.toArray).
// QUIRK kept: only indices < length - 1 are read; anything past that is a null stack and so
// counts as EMPTY. With the 36-slot main inventory the scan 9..44 always reaches index 35,
// so the "inventory full -> close" branch below can never trigger on legacy versions.
bool invSlotEmpty(JNIEnv* env, jobject inventory, int i) {
    jobjectArray arr = nullptr;
    if (g_api.version() < 0x13) {
        arr = static_cast<jobjectArray>(env->GetObjectField(inventory, g_api.f(6, 0x10)));
    } else {
        jobject list = env->GetObjectField(inventory, g_api.f(6, 0x18));
        if (list) {
            arr = static_cast<jobjectArray>(env->CallObjectMethod(list, g_api.m(47, 0x18)));
            env->DeleteLocalRef(list);
        }
    }
    jobject stack = nullptr;
    if (arr) {
        if (i < env->GetArrayLength(arr) - 1) stack = env->GetObjectArrayElement(arr, i);
        env->DeleteLocalRef(arr);
    }
    const bool empty = stackEmpty(env, stack);
    if (stack) env->DeleteLocalRef(stack);
    return empty;
}

// FUN_18001d750: the original's std::shuffle(first, last, rand-URNG), transliterated so the
// rand() consumption does not depend on the recon's STL (MSVC _Rng_from_urng, 15 bits):
//   for i in 1..n-1: draw ret/mask (15 bits per rand(), rand() > 0x7fff rejected) until
//   mask >= i; accept when ret/(i+1) < mask/(i+1) || mask%(i+1) == i, else redraw;
//   j = ret % (i+1); swap(v[i], v[j]) when j != i.
void shuffleRand(std::vector<int>& v) {
    const uint64_t n = v.size();
    if (n == 0) return;                                        // 0x18001d77f
    for (uint64_t i = 1; i < n; ++i) {
        const uint64_t range = i + 1;
        uint64_t ret, mask;
        for (;;) {
            ret = 0; mask = 0;
            do {
                ret = (ret << 14) << 1;
                uint64_t r;
                do { r = static_cast<uint32_t>(std::rand()); } while (r > 0x7fff);
                ret |= r;
                mask = ((mask << 14) << 1) | 0x7fff;
            } while (mask < i);                                  // 0x18001d7fc
            if (ret / range < mask / range || mask % range == i) break;   // 0x18001d814/0x18001d821
        }
        const uint64_t j = ret % range;
        if (j != i) std::swap(v[i], v[j]);
    }
}

// FUN_18001c8a0: the Shuffle comparator. Slots are on a 9-wide grid; a sorts before b when
// its distance to the last slot taken is < b's distance + 1 (not a strict weak ordering --
// kept; see the sort call).
bool nearer(int a, int b) {
    const int ax = g_lastSlot % 9, ay = (g_lastSlot - ax) / 9;
    const double dxa = a % 9 - ax, dya = a / 9 - ay, dxb = b % 9 - ax, dyb = b / 9 - ay;
    const double da = std::sqrt(dya * dya + dxa * dxa);      // sqrt, not hypot (FUN_18001c8a0)
    const double db = std::sqrt(dyb * dyb + dxb * dxb);
    return da < db + 1.0;
}

// FUN_18001d880 = MSVC std::sort(first, last, pred), transliterated (with
// FUN_18001dcc0 partition, FUN_18001df70 median guess, FUN_18001de70 pop-heap hole) so the
// result does not depend on the recon's STL and its debug comparator checks. Every loop is
// bounded, so the non-strict comparator cannot run off the range.
using SlotPred = bool (*)(int, int);

void med3(int* a, int* b, int* c, SlotPred pred) {             // _Med3_unchecked
    if (pred(*b, *a)) std::swap(*a, *b);
    if (pred(*c, *b)) {
        std::swap(*b, *c);
        if (pred(*b, *a)) std::swap(*a, *b);
    }
}

void guessMedian(int* first, int* mid, int* last, SlotPred pred) {   // FUN_18001df70
    const ptrdiff_t count = last - first;
    if (count > 40) {                                               // 0x18001df94
        const ptrdiff_t step = (count + 1) >> 3, two = step << 1;
        med3(first, first + step, first + two, pred);
        med3(mid - step, mid, mid + step, pred);
        med3(last - two, last - step, last, pred);
        med3(first + step, mid, last - step, pred);
    } else {
        med3(first, mid, last, pred);
    }
}

std::pair<int*, int*> partitionSlots(int* first, int* last, SlotPred pred) {   // FUN_18001dcc0
    int* mid = first + ((last - first) >> 1);
    guessMedian(first, mid, last - 1, pred);
    int* pfirst = mid;
    int* plast = pfirst + 1;
    while (first < pfirst && !pred(pfirst[-1], *pfirst) && !pred(*pfirst, pfirst[-1])) --pfirst;
    while (plast < last && !pred(*plast, *pfirst) && !pred(*pfirst, *plast)) ++plast;
    int* gfirst = plast;
    int* glast = pfirst;
    for (;;) {
        for (; gfirst < last; ++gfirst) {
            if (pred(*pfirst, *gfirst)) continue;
            if (pred(*gfirst, *pfirst)) break;
            if (plast != gfirst) std::swap(*plast, *gfirst);
            ++plast;
        }
        for (; first < glast; --glast) {
            if (pred(glast[-1], *pfirst)) continue;
            if (pred(*pfirst, glast[-1])) break;
            if (--pfirst != glast - 1) std::swap(*pfirst, glast[-1]);
        }
        if (glast == first && gfirst == last) return {pfirst, plast};
        if (glast == first) {
            if (plast != gfirst) std::swap(*pfirst, *plast);
            ++plast;
            std::swap(*pfirst, *gfirst);
            ++pfirst;
            ++gfirst;
        } else if (gfirst == last) {
            if (--glast != --pfirst) std::swap(*glast, *pfirst);
            std::swap(*pfirst, *--plast);
        } else {
            std::swap(*gfirst, *--glast);
            ++gfirst;
        }
    }
}

void pushHeapByIndex(int* first, ptrdiff_t hole, ptrdiff_t top, int val, SlotPred pred) {
    for (ptrdiff_t idx = (hole - 1) >> 1; top < hole && pred(first[idx], val);
         idx = (hole - 1) >> 1) {
        first[hole] = first[idx];
        hole = idx;
    }
    first[hole] = val;
}

void popHeapHoleByIndex(int* first, ptrdiff_t hole, ptrdiff_t bottom, int val,
                        SlotPred pred) {                            // FUN_18001de70
    const ptrdiff_t top = hole;
    ptrdiff_t idx = hole;
    const ptrdiff_t maxNonLeaf = (bottom - 1) >> 1;
    while (idx < maxNonLeaf) {
        idx = 2 * idx + 2;
        if (pred(first[idx], first[idx - 1])) --idx;
        first[hole] = first[idx];
        hole = idx;
    }
    if (idx == maxNonLeaf && bottom % 2 == 0) {
        first[hole] = first[bottom - 1];
        hole = bottom - 1;
    }
    pushHeapByIndex(first, hole, top, val, pred);
}

void sortSlots(int* first, int* last, ptrdiff_t ideal, SlotPred pred) {   // FUN_18001d880
    while (last - first > 32) {                                     // 0x18001d8ac: bytes > 0x80
        if (ideal <= 0) {                                           // 0x18001d990: heap sort
            const ptrdiff_t bottom = last - first;
            for (ptrdiff_t hole = bottom >> 1; hole > 0;) {
                --hole;
                popHeapHoleByIndex(first, hole, bottom, first[hole], pred);
            }
            for (; last - first >= 2; --last) {
                const int val = last[-1];
                last[-1] = *first;
                popHeapHoleByIndex(first, 0, last - 1 - first, val, pred);
            }
            return;
        }
        const std::pair<int*, int*> m = partitionSlots(first, last, pred);
        ideal = (ideal >> 1) + (ideal >> 2);
        if (m.first - first < last - m.second) {
            sortSlots(first, m.first, ideal, pred);
            first = m.second;
        } else {
            sortSlots(m.second, last, ideal, pred);
            last = m.first;
        }
    }
    if (first == last) return;                                      // insertion sort
    for (int* next = first + 1; next != last; ++next) {
        const int val = *next;
        if (pred(val, *first)) {
            std::move_backward(first, next, next + 1);
            *first = val;
        } else {
            int* hole = next;
            for (int* prev = next - 1; pred(val, *prev); --prev) {
                *hole = *prev;
                hole = prev;
            }
            *hole = val;
        }
    }
}

// FUN_1800fc2e0: playerController.windowClick (accessor 12 +0x28) with button 0 and
// shift-click: < 0x11 mode int 1, else ClickType.QUICK_MOVE (accessor 25 +0x10, static).
void shiftClick(JNIEnv* env, jobject mc, jobject player, int windowId, int slot) {
    jobject pc = env->GetObjectField(mc, g_api.f(0, 0x30));
    if (!pc) return;
    jobject r;
    // The original tests FUN_180025b30() (the live Forge version, ctx+0x50) here, not a global;
    // on the variant-B path it equals DAT_1802d6f50 = g_api.version() (AN_approx.md 1b).
    // Resolved 2026-12-05 (R2_world U1): the only other DAT_1802d6f50 writer, the 0xd store
    // at 0x18015118c, is in FUN_1801505b0, which is dead (variant A only, COVERAGE.csv), and
    // g_api.version() mirrors ctx+0x50 itself (Forge read, or the title version on vanilla).
    if (g_api.version() < 0x11) {
        r = env->CallObjectMethod(pc, g_api.m(12, 0x28), windowId, slot, 0, 1, player);
    } else {
        jobject quick = env->GetStaticObjectField(g_api.accClass(25), g_api.f(25, 0x10));
        r = env->CallObjectMethod(pc, g_api.m(12, 0x28), windowId, slot, 0, quick, player);
        if (quick) env->DeleteLocalRef(quick);
    }
    if (r) env->DeleteLocalRef(r);
    env->DeleteLocalRef(pc);
}

} // namespace

ChestSteal::ChestSteal() : PayloadModule(0x10) {
    m_time = nowMs();                                                   // param_1[0x56]
    m_checkInMenu.type = Setting::Bool; m_checkInMenu.idx = 0; m_checkInMenu.bValue = false;
    m_keepOpen.type    = Setting::Bool; m_keepOpen.idx    = 2; m_keepOpen.bValue    = false;
    m_shuffle.type     = Setting::Bool; m_shuffle.idx     = 3; m_shuffle.bValue     = false;
    makeRange(&m_delay, 4, 150, 200, false);           // FUN_1801645e0(obj,4,0x96,200,0)
    m_blacklist.type = Setting::Whitelist; m_blacklist.idx = 5;      // FUN_1800ff260(obj,5)

    addSetting(&m_checkInMenu);
    addSetting(&m_keepOpen);
    addSetting(&m_shuffle);
    addSetting(&m_delay);
    addSetting(&m_blacklist);
}

// slot 6 -- FUN_18001c9e0
void ChestSteal::onLivingUpdate(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;

    if (m_closing) {
        // wait rand()%100 + 100 ms, then EntityPlayer.closeScreen (accessor 4 +0x60)
        if (std::rand() % 100 + 100 <= nowMs() - m_time) {
            JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
            if (!player.isNull()) env->CallVoidMethod(player.get(), g_api.m(4, 0x60));
            m_closing = false;
            g_lastSlot = -1;
        }
        return;
    }

    JniRef screen(env, env->GetObjectField(mc.get(), g_game.fCurrentScreen));
    if (screen.isNull() || !env->IsInstanceOf(screen.get(), g_api.cls(0x340))) return;  // GuiChest
    if (m_checkInMenu.bValue && !looksLikeChest(env, screen.get())) return;

    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
    if (player.isNull()) return;

    if (!m_keepOpen.bValue) {
        // Any free slot in player inventory 9..44? None -> close the chest.
        JniRef inv(env, env->GetObjectField(player.get(), g_api.f(4, 0x10)));
        bool free = false;
        for (int i = 9; i < 0x2d && !free; ++i) free = invSlotEmpty(env, inv.get(), i);
        if (!free) { m_closing = true; m_time = nowMs(); return; }
    }

    // LAB_18001d09c: candidate chest slots
    jobject chest = chestInventory(env, screen.get());
    if (!chest) return;   // RECON guard: FUN_18001c9e0 calls getSizeInventory on it unchecked
    std::vector<int> slots;
    // getSizeInventory (accessor 84 +0x10) is re-called for every loop test (0x18001d24c).
    for (int i = 0; i < env->CallIntMethod(chest, g_api.m(84, 0x10)); ++i) {
        jobject st = env->CallObjectMethod(chest, g_api.m(84, 0x18), i);  // getStackInSlot
        if (!stackEmpty(env, st) && (!m_blacklist.wlEnabled || !blacklisted(env, st, m_blacklist)))
            slots.push_back(i);
        if (st) env->DeleteLocalRef(st);
    }

    if (m_shuffle.bValue) {
        if (g_lastSlot == -9) {   // literal -9: dead (initial and reset value is -1)
            const int size = env->CallIntMethod(chest, g_api.m(84, 0x10));   // re-read, 0x18001d2a4
            g_lastSlot = size ? std::rand() % size : 0;   // NOTE: recon guard, the original idiv faults on 0
        }
        for (int i = 0; i < std::rand() % 5; ++i)                            // count re-rolled every pass
            shuffleRand(slots);                                              // FUN_18001d750
        if (!slots.empty())
            sortSlots(slots.data(), slots.data() + slots.size(),
                      static_cast<ptrdiff_t>(slots.size()), nearer);         // FUN_18001d880
    }

    if (slots.empty()) {
        if (!m_keepOpen.bValue) { m_closing = true; m_time = nowMs(); }
        g_lastSlot = -1;
    } else {
        // cvttss2si [half + 0x234] (0x18001d363 / 0x18001d372): the halves' display float.
        const int lo = static_cast<int>(m_delay.rangeLo->fDisp);
        const int hi = static_cast<int>(m_delay.rangeHi->fDisp);
        const int delay = hi - lo > 0 ? lo + 1 + randInt(0, hi - lo) : lo;
        if (delay <= nowMs() - m_time) {
            g_lastSlot = slots.front();
            jobject cont = env->GetObjectField(screen.get(), g_api.f(37, 0x40));
            const int windowId = cont ? env->GetIntField(cont, g_api.f(85, 0x10)) : 0;
            if (cont) env->DeleteLocalRef(cont);
            shiftClick(env, mc.get(), player.get(), windowId, slots.front());
            m_time = nowMs();
        }
    }
    env->DeleteLocalRef(chest);
    // No ExceptionCheck/ExceptionClear: FUN_18001c9e0 makes no such JNIEnv call.
}

} // namespace payload
