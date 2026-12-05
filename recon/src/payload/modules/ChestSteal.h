#pragma once
// Payload-side ChestSteal -- module id 0x10. See ChestSteal.cpp for provenance.
//
// Object layout (ctor FUN_18001c550):
//   +0x278  [0x4f] bool      idx 0  Check in menu        false
//   +0x288  [0x51] bool      idx 2  Keep open            false
//   +0x290  [0x52] bool      idx 3  Shuffle              false
//   +0x2a0  [0x54] range     idx 4  Delay  150..200      (floatFlag 0 -> stored x1000)
//   +0x2a8  [0x55] whitelist idx 5  Blacklisted items
//   +0x2b0  [0x56] i64  ms timestamp (ctor time; last click / close request)
//   +0x2b8  byte  "closing": the chest is done, close it after a short random wait
// Global DAT_1802d0538 (initial -1): the last slot taken, the anchor of the Shuffle order.
#include "../PayloadModule.h"
#include <cstdint>

namespace payload {

class ChestSteal : public PayloadModule {
public:
    ChestSteal();
    void onLivingUpdate(JNIEnv* env) override;  // slot 6, FUN_18001c9e0
    // slot 25 FUN_18001c860 = scalar deleting destructor -> ~PayloadModule

private:
    Setting m_checkInMenu;   // bool idx 0
    Setting m_keepOpen;      // bool idx 2
    Setting m_shuffle;       // bool idx 3
    Setting m_delay;         // range idx 4
    Setting m_blacklist;     // whitelist idx 5

    int64_t m_time = 0;      // +0x2b0
    bool    m_closing = false;  // +0x2b8
};

} // namespace payload
