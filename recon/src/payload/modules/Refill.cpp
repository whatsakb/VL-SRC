// Payload-side Refill -- module id 0x6.
//
// slot 2 (FUN_1800e1e80): if not running (+0x278) mark running and start FUN_1800e1210.
//
// FUN_1800e1210 (worker, srand(time)):
//   empty = FUN_1800e07a0: hotbar slots 0-8 that are empty -- null stack, toString
//           containing "tile.air", or display name "Air".
//   if empty: slots = FUN_1800e0ac0: main-inventory indices 9..35 holding a heal pot
//           (Type Both/Pots) or soup (Type Both/Soup). Walk order: Horizontal = 9,10,11..;
//           Vertical = column-major (i += 9, every third step i -= 17).
//   if slots:
//     tap keyBindInventory (acc 22 +0x28): down, onTick, up.
//     wait for the inventory: up to 11 x Sleep(10) until FUN_1800fc0f0 (GuiContainer open);
//     Sleep(100); if open:
//       Scatter: pivot = rand() % (container.inventorySlots.size() - 1)  (DAT_1802d053c);
//                std::shuffle(slots, rand) once + rand()%5 more times; sort by FUN_1800e0660 =
//                dist(a, pivot) < dist(b, pivot) + 1 over the 9-wide grid.
//       Mouse control: hold LEFT SHIFT (SendInput keyboard VK 0xA0), Sleep(50).
//       for each slot, at most `empty` of them, while a screen is open:
//         Mouse control off: queue (0, slot) for slot 6, which shift-clicks it on the game
//                            thread (FUN_1800fc2e0); Sleep(10) before, Sleep(Delay) after.
//         Mouse control on : FUN_1800e05e0 (re-press shift, Sleep 50) + FUN_1800fe600 = move
//                            the real cursor onto the slot and click it.
//       Mouse control: Sleep(50), release shift.
//   wait for the queue to drain (Sleep 5); Sleep(100); if the container is still open set
//   +0x279 so slot 6 closes it. Detach; clear +0x278.
//
// slot 6 (FUN_1800e0eb0): if +0x279 clear, pop one queued click and, if a container is open,
//   playerController.windowClick(windowId, slot, 0, mode 1 / ClickType.QUICK_MOVE, player)
//   (acc 12 +0x28; ClickType from acc 25 +0x10 on >= 0x11). Else close: when
//   mc.currentScreen != null, player.closeScreen() (acc 4 +0x60); clear +0x279.
#include "Refill.h"
#include "ModuleUtil.h"
#include "../Api.h"
#include "../Helpers.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <utility>
#include <vector>

namespace payload {

Refill::Refill() : PayloadModule(0x6) {
    m_delay.type = Setting::Int;   m_delay.idx = 0;  m_delay.iValue = 100;
    m_type.type  = Setting::Enum;  m_type.idx  = 5;  // option values {0,1,2}
    m_mode.type  = Setting::Enum;  m_mode.idx  = 6;  // option values {0,1,2}
    m_mouseControl.type = Setting::Bool; m_mouseControl.idx = 7; m_mouseControl.bValue = false;
    addSetting(&m_delay);
    addSetting(&m_type);
    addSetting(&m_mode);
    addSetting(&m_mouseControl);
}

void Refill::onEnable() {
    bool expected = false;
    if (!m_busy.compare_exchange_strong(expected, true)) return;
    HANDLE h = static_cast<HANDLE>(trackedThread(&Refill::workerThunk, this));
    if (h) CloseHandle(h);
}

unsigned long __stdcall Refill::workerThunk(void* p) {
    auto* self = static_cast<Refill*>(p);
    std::srand(static_cast<unsigned>(std::time(nullptr)));
    JNIEnv* env = nullptr;
    if (g_vm && g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) == JNI_OK) {
        self->run(env);
        g_vm->DetachCurrentThread();
    }
    self->m_busy = false;
    return 0;
}

// FUN_1800e07a0
static int emptyHotbarSlots(JNIEnv* env, jobject player) {
    std::vector<JniRef> stacks = mu::inventoryStacks(env, player);
    int n = 0;
    for (int i = 0; i < 9 && i < static_cast<int>(stacks.size()); ++i) {
        jobject s = stacks[i].get();
        if (s && mu::str(env, s).find("tile.air") == std::string::npos &&
            mu::displayName(env, s) != "Air")                  // 4-byte compare incl. NUL
            continue;
        ++n;
    }
    return n;
}

// FUN_1800e0ac0
// Type / Mode are re-read at each use, as FUN_1800e0ac0 does (0x1800e0c65, 0x1800e0c9c,
// 0x1800e0d74..0x1800e0d8a).
static std::vector<int> candidateSlots(JNIEnv* env, jobject player, const Setting& type,
                                       const Setting& mode) {
    std::vector<int> out;
    std::vector<JniRef> stacks = mu::inventoryStacks(env, player);
    int i = 9, step = 0;
    do {
        // RECON guard: i >= size throws out_of_range in the original (FUN_18001d730).
        if (i < static_cast<int>(stacks.size()) && stacks[i].get()) {
            jobject stack = stacks[i].get();
            // No ExceptionCheck in FUN_1800e0ac0 (0 vtable+0x720 calls).
            jobject item = env->CallObjectMethod(stack, g_api.m(7, 0x20));
            if (item) {
                env->DeleteLocalRef(item);
                if ((type.selected == 0 || type.selected == 1) && mu::isHealPotion(env, stack)) out.push_back(i);
                if ((type.selected == 0 || type.selected == 2) && mu::isSoup(env, stack)) out.push_back(i);
            }
        }
        if (mode.selected == 1) {
            i += 9;
            if (++step == 3) { i -= 26; step = 0; }   // i = old + 9 - 26 = old - 17
        } else {
            ++i;
        }
    } while (i < 0x24);
    return out;
}

namespace {
// Same original helpers ChestSteal.cpp transliterates (FUN_18001d750 / FUN_18001d880 are
// shared by both modules in the binary).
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


int s_pivot = 0;   // DAT_1802d053c, the Scatter anchor

// FUN_1800e0660: dist(a, pivot) < dist(b, pivot) + 1 over the 9-wide grid (sqrt; the pivot's
// row is (pivot - pivot % 9) / 9, = pivot / 9 for the non-negative pivot).
bool nearerPivot(int a, int b) {
    const int px = s_pivot % 9, py = (s_pivot - px) / 9;
    const double dxa = a % 9 - px, dya = a / 9 - py, dxb = b % 9 - px, dyb = b / 9 - py;
    const double da = std::sqrt(dya * dya + dxa * dxa);
    const double db = std::sqrt(dyb * dyb + dxb * dxb);
    return da < db + 1.0;
}
} // namespace

static void shiftKey(bool down) {                     // the inline SendInput copies
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = VK_LSHIFT;
    in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &in, sizeof(INPUT));
}

// FUN_1800fe600(screen, slot, delay): click a GuiContainer slot with the real cursor.
// Slot pixel = (guiLeft + slot.xPos) * scale, (guiTop + slot.yPos) * scale, where scale is
// ScaledResolution's (largest factor <= guiScale keeping >= 320x240). Movement time is 50 ms,
// or 0 when the previous slot was < 2 cells away, else dist*10 + 50. The landing point is
// walked inside the 16x16 slot (see the body).
// Then WM_LBUTTONDOWN / Sleep(10) / WM_LBUTTONUP to the foreground window at the cursor.
static int s_lastSlot = -1;          // DAT_1802d0694
// DAT_18a2f8a08: compared by identity with param_1, which in the original is the ADDRESS of
// the worker's pre-loop screen holder (&local_90) -- stable for the whole run, so the last
// slot survives between clicks. The recon passes the address of its pre-loop JniRef.
static const void* s_lastHolder = nullptr;

static void mouseClickSlot(JNIEnv* env, const void* holder, jobject screen, int slot, int delay) {
    if (holder != s_lastHolder) s_lastSlot = -1;
    int moveMs = 50;
    bool sameRow = false;
    if (s_lastSlot != -1) {
        sameRow = s_lastSlot / 9 == slot / 9;
        const double dx = slot % 9 - s_lastSlot % 9;
        const double dy = slot / 9 - s_lastSlot / 9;
        const double d = std::sqrt(dx * dx + dy * dy);
        moveMs = d >= 2.0 ? static_cast<int>(d * 10.0 + 50.0) : 0;
    }
    JniRef container(env, mu::field(env, screen, g_api.f(37, 0x40)));
    JniRef slots(env, mu::field(env, container.get(), g_api.f(85, 0x18)));
    if (slots.isNull()) return;   // RECON guard: List.get on null in the original
    JniRef slotObj(env, mu::listGet(env, slots.get(), slot));
    JniRef mc(env, mu::minecraft(env));
    JniRef gs(env, mu::field(env, mc.get(), g_api.f(0, 0x50)));
    int guiScale = env->GetIntField(gs.get(), g_api.f(22, 0x68));
    // FUN_1801396b0 / FUN_180139800 (lines 172-173): > 0x19 mainWindow (acc 0 +0xb0)
    // .width / .height (acc 71 +0x10 / +0x18); else displayWidth / displayHeight.
    int w, h;
    if (g_api.version() > 0x19) {
        JniRef win(env, mu::field(env, mc.get(), g_api.f(0, 0xb0)));
        w = win.isNull() ? 0 : env->GetIntField(win.get(), g_api.f(71, 0x10));
        h = win.isNull() ? 0 : env->GetIntField(win.get(), g_api.f(71, 0x18));
    } else {
        w = env->GetIntField(mc.get(), g_api.f(0, 0x70));
        h = env->GetIntField(mc.get(), g_api.f(0, 0x78));
    }
    int scale = 1;
    if (guiScale == 0) guiScale = 1000;
    for (int k = 2; scale < guiScale && w / k >= 320 && h / k >= 240; ++k) ++scale;
    const int left = env->GetIntField(screen, g_api.f(37, 0x10));
    const int top  = env->GetIntField(screen, g_api.f(37, 0x18));
    const int sx = env->GetIntField(slotObj.get(), g_api.f(38, 0x18));
    const int sy = env->GetIntField(slotObj.get(), g_api.f(38, 0x20));
    const int bx = (sx + left) * scale, by = (sy + top) * scale;
    // Landing point (literal). X and Y are persistent across calls (function statics,
    // initialised once on first use) and walk inside the slot's 3..13 / 3..13 px band:
    //   X (DAT_18a2f8f64): step = (rand()/8191.75 - 2) * scale; on the same row as the
    //     previous click X is re-rolled to bx + (rand()%16)*scale and the step is 0;
    //     X = min(bx + 13s, max(bx + 3s, X + step)).
    //   Y (DAT_18a2f8f6c) drifts by DAT_18a2f8a00: y = Y + drift; if y leaves [by+3s, by+13s],
    //     there is no previous slot, or rand()%7 == 0, the drift direction (DAT_18a2f89fd)
    //     flips and the drift is zeroed. The NEW drift is +/- rand()/16383.5 * s (used next
    //     time); Y = min(by + 13s, max(by + 3s, y)).
    static bool xInit = false, yInit = false, dirUp = false;
    static int X = 0, Y = 0, drift = 0;
    int step = static_cast<int>((std::rand() / 8191.75 - 2.0) * scale);   // step rand() first
    if (!xInit) { X = (std::rand() % 16) * scale + bx; xInit = true; }
    if (sameRow) { X = (std::rand() % 16) * scale + bx; step = 0; }
    X = (std::min)(bx + 13 * scale, (std::max)(bx + 3 * scale, X + step));
    if (!yInit) { Y = (std::rand() % 16) * scale + by; yInit = true; }
    int y = drift + Y;
    const int yHi = by + 16 * scale - 3 * scale;
    if (y < by + 3 * scale || y > yHi || s_lastSlot == -1 || std::rand() % 7 == 0) {
        dirUp = !dirUp;
        drift = 0;
    }
    drift = static_cast<int>((dirUp ? std::rand() / 16383.5 : -(std::rand() / 16383.5)) * scale);
    Y = (std::min)(yHi, (std::max)(by + 3 * scale, y));
    mu::moveCursor(X, Y, delay);
    Sleep(static_cast<DWORD>(moveMs));
    HWND wnd = GetForegroundWindow();
    POINT p; GetCursorPos(&p); ScreenToClient(wnd, &p);
    const LPARAM lp = MAKELPARAM(p.x, p.y);
    SendMessageW(wnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    Sleep(10);
    SendMessageW(wnd, WM_LBUTTONUP, MK_LBUTTON, lp);
    s_lastSlot = slot;
    s_lastHolder = holder;
}

void Refill::run(JNIEnv* env) {
    JniRef mc(env, mu::minecraft(env));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    JniRef gs(env, mu::field(env, mc.get(), g_api.f(0, 0x50)));
    JniRef invKey(env, mu::field(env, gs.get(), g_api.f(22, 0x28)));
    // RECON guard: FUN_1800e1210 has no player null test; a null player falls through to the
    // common tail (queue drain, Sleep(100), close) like every other path.
    const int empty = player.isNull() ? 0 : emptyHotbarSlots(env, player.get());
    if (empty != 0) {
        std::vector<int> slots = candidateSlots(env, player.get(), m_type, m_mode);
        if (!slots.empty()) {
            mu::setKeyState(env, invKey.get(), true);
            mu::keyTick(env, invKey.get());
            mu::setKeyState(env, invKey.get(), false);
            // 0x1800e1519..0x1800e153f: 11 checks, 11 Sleep(10) when it never opens.
            for (int t = 0; !mu::containerOpen(env); ) { Sleep(10); if (++t > 10) break; }
            Sleep(100);
            if (mu::containerOpen(env)) {
                JniRef screen(env, mu::field(env, mc.get(), g_api.f(0, 0x58)));
                if (m_mode.selected == 2) {                       // Scatter
                    JniRef cont(env, mu::field(env, screen.get(), g_api.f(37, 0x40)));
                    JniRef list(env, mu::field(env, cont.get(), g_api.f(85, 0x18)));
                    const int size = list.isNull() ? 0 : mu::listSize(env, list.get());
                    // DAT_1802d053c = rand() % (size - 1). rand() is always called (FUN_1800e1210),
                    // so the following shuffles see the same rand() sequence. NOTE: size <= 1
                    // divides by zero in the original; guarded here (RECON guard).
                    const int rnd = std::rand();
                    s_pivot = size > 1 ? rnd % (size - 1) : 0;
                    // FUN_18001d750 (rand-driven shuffle): once, then
                    // `for (i = 0; i < rand() % 5; ++i)` more times (count re-rolled each test).
                    shuffleRand(slots);
                    for (int r = 0; r < std::rand() % 5; ++r) shuffleRand(slots);
                    if (!slots.empty())                                          // FUN_18001d880
                        sortSlots(slots.data(), slots.data() + slots.size(),
                                  static_cast<ptrdiff_t>(slots.size()), nearerPivot);
                }
                // Mouse control (+0x240 of DAT_1802e8480) is re-read at every use, as the
                // original does (0x1800e18f4, 0x1800e194c, 0x1800e1a4d, 0x1800e1b43,
                // 0x1800e1b8a, 0x1800e1baa, and inside FUN_1800e05e0).
                if (m_mouseControl.bValue) { shiftKey(true); Sleep(50); }
                int done = 0;
                for (int s : slots) {
                    if (!m_mouseControl.bValue) Sleep(10);
                    JniRef scr(env, mu::field(env, mc.get(), g_api.f(0, 0x58)));
                    if (scr.isNull()) break;                  // null test only; clicks use
                                                              // the holder built before the loop
                    const int delay = m_delay.iValue;                            // 0x1800e1a40
                    if (!m_mouseControl.bValue) {
                        std::lock_guard<std::mutex> g(m_qLock);
                        m_queue.emplace_back(0, s);
                    } else {
                        if (m_mouseControl.bValue) { shiftKey(true); Sleep(50); }   // FUN_1800e05e0
                        mouseClickSlot(env, &screen, screen.get(), s, delay);   // 0x1800e1b30
                    }
                    if (!m_mouseControl.bValue) Sleep(static_cast<DWORD>(m_delay.iValue));
                    if (++done >= empty) break;
                }
                if (m_mouseControl.bValue) Sleep(50);
                if (m_mouseControl.bValue) shiftKey(false);
            }
        }
    }
    for (;;) {
        { std::lock_guard<std::mutex> g(m_qLock); if (m_queue.empty()) break; }
        Sleep(5);
    }
    Sleep(100);
    if (mu::containerOpen(env)) m_closePending = true;
}

// FUN_1800fc2e0(env, windowId, slot): shift-click.
static void quickMove(JNIEnv* env, int windowId, int slot) {
    JniRef mc(env, mu::minecraft(env));
    JniRef pc(env, mu::field(env, mc.get(), g_api.f(0, 0x30)));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    if (pc.isNull() || player.isNull()) return;   // RECON guard: FUN_1800fc2e0 has no null test
    jobject r = nullptr;
    if (g_api.version() < 0x11) {
        r = env->CallObjectMethod(pc.get(), g_api.m(12, 0x28), windowId, slot, 0, 1, player.get());
    } else {
        jobject quick = env->GetStaticObjectField(g_api.accClass(25), g_api.f(25, 0x10));
        r = env->CallObjectMethod(pc.get(), g_api.m(12, 0x28), windowId, slot, 0, quick, player.get());
        if (quick) env->DeleteLocalRef(quick);
    }
    // No ExceptionCheck/ExceptionClear in FUN_1800fc2e0 (0 vtable+0x720 calls).
    if (r) env->DeleteLocalRef(r);
}

void Refill::onLivingUpdate(JNIEnv* env) {
    if (!m_closePending) {
        std::pair<int, int> q;
        {
            std::lock_guard<std::mutex> g(m_qLock);
            if (m_queue.empty()) return;
            q = m_queue.front();
            m_queue.pop_front();
        }
        if (mu::containerOpen(env)) quickMove(env, q.first, q.second);
        return;
    }
    JniRef mc(env, mu::minecraft(env));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    JniRef screen(env, mu::field(env, mc.get(), g_api.f(0, 0x58)));
    // RECON guard: the player null test is the recon's (FUN_1800e0eb0 tests only the screen).
    if (!screen.isNull() && !player.isNull()) {
        env->CallVoidMethod(player.get(), g_api.m(4, 0x60));      // closeScreen
        // No ExceptionCheck/ExceptionClear in FUN_1800e0eb0 (0 vtable+0x720 calls).
    }
    m_closePending = false;
}

} // namespace payload
