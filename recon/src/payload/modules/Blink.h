#pragma once
#include "../PayloadModule.h"
#include <winsock2.h>
#include <atomic>

namespace payload {

// Module id 0x14, vtable 0x1801d9cb8, inline ctor in FUN_1800285b0 (section 24.2). Size 0x298.
// Settings: enum idx 0 {0,1}  Direction  Outgoing only / Bi-Directional  (+0x278).
//   +0x280 -> option value 1 (Bi-Directional), +0x288 -> option value 0, +0x290 releasing.
//
// Blink is the only module overriding base slots 16 and 23, the two network queries the
// payload's ws2_32 detours ask every enabled module (see Blink.cpp). PayloadModule has no
// virtuals for them yet, so they are plain members here.
class Blink : public PayloadModule {
public:
    Blink();
    void onEnable() override;     // slot 2, FUN_18001c480: releasing = false
    void onDisable() override;    // slot 4, FUN_18001c490: release + wait for the flush

    bool holdOutgoing() const override;    // slot 16, FUN_18001c4d0
    void onReceive() override;             // slot 23, FUN_18001c500 (blocks the receiving thread)

private:
    Setting m_direction;
    std::atomic<bool> m_releasing{false};   // +0x290
};

// The detour bodies (FUN_18015a3c0 / FUN_18015a700). Installing them is the app ctor's job
// (FUN_180171580: FUN_1801035c0(WSASend, FUN_18015a3c0, &DAT_1802e1bf8) and the same for
// WSARecv / DAT_1802e1c00); the recon does not install them -- see Blink.cpp.
using WsaSendFn = int (WSAAPI*)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, LPWSAOVERLAPPED,
                                LPWSAOVERLAPPED_COMPLETION_ROUTINE);
using WsaRecvFn = int (WSAAPI*)(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, LPWSAOVERLAPPED,
                                LPWSAOVERLAPPED_COMPLETION_ROUTINE);
extern WsaSendFn g_origWsaSend;   // DAT_1802e1bf8
extern WsaRecvFn g_origWsaRecv;   // DAT_1802e1c00
int blinkWsaSend(SOCKET s, LPWSABUF bufs, DWORD count, LPDWORD sent, DWORD flags,
                        LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr);
int blinkWsaRecv(SOCKET s, LPWSABUF bufs, DWORD count, LPDWORD recvd, LPDWORD flags,
                        LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr);

} // namespace payload
