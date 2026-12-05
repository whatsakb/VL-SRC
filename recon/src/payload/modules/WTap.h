#pragma once
#include "../PayloadModule.h"
#include <atomic>
#include <deque>
#include <mutex>

namespace payload {

// Module id 0x7. Settings (globals DAT_1802f5ff0 / 6000 / 5ff8, ctor inline in FUN_1800285b0):
//   int   idx 0  50          Press Delay      (ms, within a set)
//   range idx 1  1 .. 3500   Active distance  (/1000 -> blocks; exe default 0.01..3.5)
//   int   idx 2  200         Post Delay       (ms, after a set)
class WTap : public PayloadModule {
public:
    WTap();
    void onEnable() override;                   // slot 2, FUN_1800ecd90
    void onDisable() override;                  // slot 4, FUN_1800ecdd0
    void onLivingUpdate(JNIEnv* env) override;  // slot 6, FUN_1800ec0c0 -- drains the queue

private:
    static unsigned long __stdcall workerThunk(void* self);
    void worker();                              // FUN_1800ec540
    void queueKey(bool down);                   // FUN_1800ecde0

    Setting m_pressDelay;
    Setting m_activeDistance;
    Setting m_postDelay;

    std::atomic<bool> m_running{false};         // DAT_1802d6f07
    bool              m_armed = false;          // DAT_1802e835c
    std::mutex        m_qLock;
    std::deque<bool>  m_queue;                  // DAT_1802e2d18.. (a byte deque)
};

} // namespace payload
