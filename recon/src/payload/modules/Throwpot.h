#pragma once
#include "../PayloadModule.h"
#include <atomic>
#include <utility>
#include <vector>

namespace payload {

// Module id 0x5, vtable 0x1801db030, ctor FUN_1800e72b0. A one-shot action: enabling it
// (slot 2) starts one worker run that throws the selected hotbar heals and returns.
// Settings (ctor order of registration: bool1, bool0, int0, int1, enum5, enum6):
//   int  idx 0  100   Delay         (DAT_1802e8488, ms between items)
//   int  idx 1  25    Scroll Delay  (DAT_1802e8490, parent = Scroll: its +0x218 = bool idx 0)
//   bool idx 0  false Scroll        (DAT_1802e8498)
//   bool idx 1  false Random        (DAT_1802e84a0)
//   enum idx 5  {0,1,2}  Type  Both / Pots / Soup      (DAT_1802e84a8)
//   enum idx 6  {0,1}    Mode  Dynamic / Single        (DAT_1802e84c8)
// Names are the exe's (recon/src/modules/misc/Throwpot.cpp); the payload only carries idx.
class Throwpot : public PayloadModule {
public:
    Throwpot();
    void onEnable() override;          // slot 2, FUN_1800e8e70

private:
    static unsigned long __stdcall workerThunk(void* self);   // FUN_1800e8e00
    void run(JNIEnv* env);                                    // FUN_1800e8720
    void collect(JNIEnv* env, jobject player);                // FUN_1800e76b0
    void selectSlot(JNIEnv* env, int slot);                   // FUN_1800e8240

    Setting m_delay, m_scrollDelay, m_scroll, m_random, m_type, m_mode;
    std::atomic<bool> m_busy{false};                // +0x278
    // DAT_1802e2ba8..bb0: (hotbar slot, isSoup) per item to use, in order.
    std::vector<std::pair<int, bool>> m_queue;
};

} // namespace payload
