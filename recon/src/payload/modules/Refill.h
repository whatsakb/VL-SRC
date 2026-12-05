#pragma once
#include "../PayloadModule.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <utility>

namespace payload {

// Module id 0x6, vtable 0x1801daae8, ctor FUN_1800e0320 (§25.1/§25.2: was "AutoArmor").
// A one-shot action like Throwpot: slot 2 runs one refill pass on a worker thread.
// Settings (registration order int0, enum5, enum6, bool7):
//   int  idx 0  100       Delay          (DAT_1802e8438, ms between moves)
//   enum idx 5  {0,1,2}   Type  Both / Pots / Soup            (DAT_1802e8440)
//   enum idx 6  {0,1,2}   Mode  Horizontal / Vertical / Scatter (DAT_1802e8460)
//   bool idx 7  false     Mouse control  (DAT_1802e8480)
class Refill : public PayloadModule {
public:
    Refill();
    void onEnable() override;                    // slot 2, FUN_1800e1e80
    void onLivingUpdate(JNIEnv* env) override;   // slot 6, FUN_1800e0eb0

private:
    static unsigned long __stdcall workerThunk(void* self);   // FUN_1800e1210
    void run(JNIEnv* env);

    Setting m_delay, m_type, m_mode, m_mouseControl;
    std::atomic<bool> m_busy{false};        // +0x278
    std::atomic<bool> m_closePending{false};// +0x279: worker done, slot 6 closes the screen
    std::mutex m_qLock;
    std::deque<std::pair<int, int>> m_queue;   // DAT_1802e28d0 deque: (windowId 0, slot)
};

} // namespace payload
