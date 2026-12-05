// Payload-side Blink -- module id 0x14.
//
// Mechanism (existing behaviour, documented): the variant-B app ctor FUN_180171580 inline-
// hooks ws2_32!WSASend and ws2_32!WSARecv in the game process with FUN_1801035c0, saving
// the originals in DAT_1802e1bf8 / DAT_1802e1c00. The client's Netty event loop does all
// socket I/O through these.
//
//   WSASend detour (FUN_18015a3c0):
//     if a flush was requested (DAT_1802d6f56) -> flush first (FUN_18015a830).
//     if ANY enabled module's slot 16 returns true: deep-copy the WSABUF array, report the
//       summed length through lpNumberOfBytesSent, push the copy onto the queue
//       (DAT_1802e6630 deque, FUN_18015a970) and return 0 -- the game believes it sent.
//     else call the original.
//   WSARecv detour (FUN_18015a700):
//     flush if requested; call slot 23 on every enabled module; tail-call the original.
//   flush (FUN_18015a830): replay every queued send through the original WSASend in order,
//     free it, clear DAT_1802d6f56.
//
//   slot 16 = enabled && Direction != Bi-Directional && !releasing   -> queue outgoing
//   slot 23 = while (enabled && Direction == Bi-Directional && !releasing) Sleep(50)
//     i.e. in Bi-Directional mode the receive call blocks the event-loop thread, which holds
//     both directions; in Outgoing-only mode sends are queued and receives flow.
//   slot 4  = releasing = true; if the queue is non-empty, request a flush and spin
//             (Sleep 10) until the next detour call performs it.
//
// The hooks are installed by Hooks.cpp installAppHooks (needs MinHook at build time).
#include "Blink.h"
#include "../Bridge.h"
#include <windows.h>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace payload {

WsaSendFn g_origWsaSend = nullptr;
WsaRecvFn g_origWsaRecv = nullptr;

namespace {

struct QueuedSend {                 // 0x38-byte entry
    SOCKET s;                       // +0x00
    std::vector<std::vector<char>> bufs;   // +0x28 copies, +0x08 count
    DWORD sent;                     // +0x0c
    DWORD flags;                    // +0x10
    LPWSAOVERLAPPED ov;             // +0x18
    LPWSAOVERLAPPED_COMPLETION_ROUTINE cr;  // +0x20
};

std::mutex g_qLock;
std::deque<std::unique_ptr<QueuedSend>> g_queue;  // DAT_1802e6630.. (count DAT_1802e6648)
std::atomic<bool> g_flushRequested{false};        // DAT_1802d6f56

size_t queued() { std::lock_guard<std::mutex> g(g_qLock); return g_queue.size(); }

void flush() {                                    // FUN_18015a830
    std::deque<std::unique_ptr<QueuedSend>> q;
    { std::lock_guard<std::mutex> g(g_qLock); q.swap(g_queue); }
    for (auto& e : q) {
        std::vector<WSABUF> wb;
        for (auto& b : e->bufs) wb.push_back({static_cast<ULONG>(b.size()), b.data()});
        if (g_origWsaSend)
            g_origWsaSend(e->s, wb.data(), static_cast<DWORD>(wb.size()), &e->sent, e->flags,
                          e->ov, e->cr);
    }
    g_flushRequested = false;
}

} // namespace

Blink::Blink() : PayloadModule(0x14) {
    m_direction.type = Setting::Enum; m_direction.idx = 0; m_direction.selected = 0;  // {0,1}
    addSetting(&m_direction);
}

void Blink::onEnable() { m_releasing = false; }

void Blink::onDisable() {
    m_releasing = true;
    if (queued() != 0) {
        g_flushRequested = true;
        while (g_flushRequested) Sleep(10);
    }
}

bool Blink::holdOutgoing() const {
    return m_direction.selected != 1 && enabled() && !m_releasing;
}

void Blink::onReceive() {
    while (enabled() && m_direction.selected == 1 && !m_releasing) Sleep(0x32);
}

// RECON (unload safety): the original detours end in a call to the saved WSASend / WSARecv;
// its image is never unmapped. The recon DLL is FreeLibrary'd, and a game thread blocked in
// WSARecv under the detour then returns into unmapped code (javaw 0xc0000005 in
// payload_recon.dll_unloaded at blinkWsaRecv+0x10c, Event Log 2026-12-03). So each detour is
// split: this "pre" part runs the same logic and returns, and a stub outside the DLL
// (Hooks.cpp makePassThunk) then JUMPS to the original -- no frame of this DLL stays on the
// stack of a blocked call. Return 1 = handled (stub returns 0), 0 = pass to the original.
int blinkWsaSend(SOCKET s, LPWSABUF bufs, DWORD count, LPDWORD sent, DWORD flags,
                        LPWSAOVERLAPPED ov, LPWSAOVERLAPPED_COMPLETION_ROUTINE cr) {
    if (g_flushRequested) flush();
    // FUN_18015a3c0: slot 16 (+0x80) on EVERY enabled module (no short-circuit); hold if any.
    bool hold = false;
    for (PayloadModule* m : g_modules)
        if (m->enabled() && m->holdOutgoing()) hold = true;
    if (hold) {
        auto e = std::make_unique<QueuedSend>();
        DWORD total = 0;
        for (DWORD i = 0; i < count; ++i) {
            total += bufs[i].len;
            e->bufs.emplace_back(bufs[i].buf, bufs[i].buf + bufs[i].len);
        }
        *sent = total;
        e->s = s; e->sent = total; e->flags = flags; e->ov = ov; e->cr = cr;
        std::lock_guard<std::mutex> g(g_qLock);
        g_queue.push_back(std::move(e));
        return 1;   // held: the thunk returns 0 to the caller (the original's `return 0`)
    }
    return 0;       // pass: the thunk jumps to the original WSASend (the original's tail call)
}

int blinkWsaRecv(SOCKET, LPWSABUF, DWORD, LPDWORD, LPDWORD, LPWSAOVERLAPPED,
                 LPWSAOVERLAPPED_COMPLETION_ROUTINE) {
    if (g_flushRequested) flush();
    // FUN_18015a700: slot 23 (+0xb8) on every enabled module.
    for (PayloadModule* m : g_modules)
        if (m->enabled()) m->onReceive();
    return 0;       // always passes on to the original WSARecv (via the stub's jump)
}

} // namespace payload
