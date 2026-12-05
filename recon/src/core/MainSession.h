#pragma once
#include <windows.h>
#include <string>

// The exe's end of the MAIN connection to the in-game payload (base port, default 2000), and
// the two side channels the payload opens during startup. Message formats are derived from
// the payload's half (recon/src/payload, PAYLOAD_UNDERSTANDING.md §29-§36, recon/PROTOCOL.md
// "Startup and name mapping").
//
// The original's reader (2026-12-03 review, EXE_review_bridge.md): server object of the
// settings-API kind (FUN_14017ae00 base; +8 Connection, +0x10 a second request object that
// every handler's slot 2 writes to and FUN_1400d7910 flushes -- not analysed, out of scope),
// loop FUN_14017ae60: while +0x18 and recvInt != 101: handler = factory FUN_14017b0d0(id);
// null -> printf("unhandled packet %i\n") and Sleep(100) forever; else slot 0 (read), slot 2.
// After a handler, if +0x19 is set: for every queued handler slot 3 then slot 1 (reply to the
// payload), clear the queue and +0x19. Factory ids: 8, 9, 21, 42, 43, 44, 100, 200, 202, 203,
// 300, 400, 500. Known slot 0s: 300 FUN_140153010 replies the server's int (the key; its
// source is not recovered), 200 FUN_140153060 sets +0x19 (answer the queued requests),
// 100 FUN_140154850 clears +0x18 (ends the loop), 400 FUN_140153080 (verdict), 21 / 42
// FUN_1401534e0 read one line, 500 FUN_1401544d0 reads the version line (then compares it
// with "1.8.9m" / "1.7.10m" and on a match calls FUN_140155620, virtualized). The mapping
// replies are produced through the second request object, so the original's name source is
// not in the exe; MappingTable below remains a RECON SUBSTITUTE.
//
// Payload order (FUN_180009b20, variant B -- the only reachable app):
//   1. version check FUN_180025630 on the main socket:  400, verdict
//        200 ok | 201 unsupported (window path, session stops) |
//        202 Forge version not in the payload's map: n, then n version strings (stops)
//   2. 300 -> the exe replies an int; its low byte is the XOR key (payload conn+0x18)
//   3. 500, the game version line (FUN_180025c80, e.g. "1.8.9")
//   4. app ctor FUN_180171580 -- the name-mapping passes (see MappingTable below):
//        request pass: 42 xor(class) [vanilla only]; 8|43 xor(class) xor(field);
//                      9|44 xor(class) xor(method)            (no reply yet)
//        200 -> the exe answers every queued request, in order, one xor'd line each:
//              42 -> runtime class name; 8/43 -> runtime field name;
//              9/44 -> "runtime name:descriptor" (the payload keeps the part before ':'
//              and NEEDS the ':' -- without it the name comes out empty, FUN_180025f00)
//        (vanilla runs this twice: classes, 200, then members, 200)
//   5. 21, xor(account name)                                   (FUN_180009800)
//   6. the payload connects port+1 (push thread FUN_18000a210) and port+2 (outbound,
//      DAT_1802e1c48), then sends 100 and enters its session loop: it dispatches every
//      message the exe sends on this socket until it reads 100, which UNLOADS it.
// So the exe must not send 100 after its initial push; 100 is the unload command.
namespace MainSession {

// Start the listeners (main = basePort, overlay/push = basePort+1, settings API =
// basePort+2) and run one session on a background thread.
void start(int basePort = 2000);

// Unload the payload (FUN_14019bc80): unless the loading-screen error flag is set, 100 on the
// overlay/push connection (FUN_140026fb0, ends its push loop), then 100 on main (ends its
// session loop) and a blocking recvInt for the payload's final "101"; then main is closed.
// No-op without a session. Blocks until the payload has torn down.
void stop();

// RECON TEST AID: true once the main (basePort) and overlay (basePort+1) listeners are open.
bool        waitListening(DWORD timeoutMs);
bool        established();       // the handshake finished and Bridge::main() is set
std::string gameVersion();       // the 500 line
std::string accountName();       // the 21 line, decoded

} // namespace MainSession
