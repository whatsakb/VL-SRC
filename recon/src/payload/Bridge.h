#pragma once
// The payload's end of the exe <-> payload connection. See PAYLOAD_UNDERSTANDING.md §29 and
// recon/PROTOCOL.md (the exe's end). Same line protocol on both sides: every value is
// decimal text + "\n".
#include <winsock2.h>
#include "Jni.h"
#include <cstdlib>
#include <atomic>
#include <string>
#include <vector>
#include <map>

namespace payload {

class PayloadModule;

// FUN_180164990(obj, port): connect to 127.0.0.1:port, TCP_NODELAY on.
//   +0x00 port   +0x08 SOCKET   +0x10 send buffer (0x500000)   +0x18 reply to request 300
class Connection {
public:
    explicit Connection(int port);
    ~Connection();
    bool ok() const { return m_sock != INVALID_SOCKET; }

    void        sendLine(const std::string& s);   // FUN_180164c90: bytes, then "\n"
    void        sendInt(int v);                   // FUN_180164c10: itoa + sendLine
    void        sendRaw(const void* p, int n);    // plain send() (message 110 reply)
    // FUN_180164d30: sendLine with every byte XOR (low byte of handshakeValue).
    void        sendXorLine(const std::string& s);
    std::string recvLine();                       // FUN_180164b20: recv 1 byte until '\n'
    std::string recvRaw(int n);                   // one recv(n), as FUN_18016e640's tail does
    int         recvInt() { return std::atoi(recvLine().c_str()); }

    int handshakeValue = 0;                       // +0x18: the reply to 300; low byte = XOR key
private:
    SOCKET m_sock = INVALID_SOCKET;
};

// Macros (DAT_1802e1c30 + 0x18), replaced wholesale by message 105. Entry 0x518 bytes:
//   +0x400 item (wire bytes ^ 0x0B)  +0x500 delay  +0x504 double-click  +0x508 dc delay
//   +0x510 id (strdup)
struct Macro {
    std::string item, id; int delay = 0; bool doubleClick = false; int dcDelay = 0;
    // +0x000 / +0x100 / +0x200 / +0x300: four strings from settings-API 8 (FUN_18016e0e0):
    // the bind's key name, then the IDs of the Delay slider, the Double click checkbox and
    // the Double click Delay slider. In-game GUI only.
    std::string keyName, delayId, dcId, dcDelayId;
};
extern std::vector<Macro> g_macros;
// (DAT_1802e1c30 + 0x18) + 0x18: set by message 105; the in-game GUI's Macros window re-runs
// its per-macro sync (settings-API 8, FUN_18016e0e0) and clears it.
extern std::atomic<bool> g_macrosDirty;

// Search blocks (DAT_1802e1c30 + 0x20, swapped in by FUN_1801621d0). Entry 0x130 bytes:
//   +0x000 block id  +0x004 name[0x100]  +0x104 enabled  +0x108 id (strdup)  +0x110 r,g,b
// r/g/b are the exe's colour * 255, as ints.
struct SearchBlock {
    int blockId = 0; std::string name, id; bool enabled = true; int r = 0, g = 0, b = 0;
    // In-game GUI only: +0x11c / +0x120 / +0x124 hue, sat, value (settings-API 12, /100)
    // and +0x128 which of them the "Color" slider edits.
    float h = 0, s = 0, v = 0; int colorMode = 0;
};
extern std::vector<SearchBlock> g_searchBlocks;
// (DAT_1802e1c30 + 0x20) + 0x19: set by the list swap FUN_1801621d0 (107 / 113); the GUI's
// Search Blocks window re-runs settings-API 12 per block (FUN_18016e350) and clears it.
extern std::atomic<bool> g_searchBlocksDirty;
extern std::atomic<bool> g_searchBlocksResized;   // FUN_1801621d0 list +0x18 (count changed)

// Text-GUI state fed by message 1003 (lives in feature -4, DAT_1802e1c30+0x28):
//   +0x2a0 x  +0x2a4 y  +0x2a8 list received  +0x2b8 map<module id, display name>
struct TextGuiFeed { int x = 2, y = 2;   // ctor FUN_180027ea0 writes 2 / 2
    bool received = false; std::map<int, std::string> names; };
extern TextGuiFeed g_textGui;

// Overlay-mode replies (1000 / 1001 / 1002 / 1004): the exe asks, the payload answers with a
// 4-byte length then that many bytes of int32s. Each provider returns the int32 payload; the
// owning module installs it. Unset -> the reply the original gives for an empty list ({0}).
// 1002 has no provider: it always answers with the snapshot address below (see Bridge.cpp).
//   1000 Search (id 8, list at +0x278), FUN_18015bfd0: {n, then per entry whose +0x40 flag is
//        set: (int)x +0x28, (int)y +0x30, (int)z +0x38, (int)(double +0x20), int +0x1c}
//   1001 Nametags (id 0xa, vector +0x278), FUN_18015bd40: {W = total word count incl. itself,
//        then per entry: int +0, (int)(x+0x10 *1000), (int)(y+0x18 *1000), (int)(z+0x20 *1000),
//        (int)(double +0x08), k = int +0x2c, k ints from +0x30}
//   1004 ESP (id 0xf, +0x2d8 count, entries of 0x48 at +0x2e0), FUN_18015b030: {n, per box:
//        (int)+0x28, (int)+0x30, (int)+0x38, (int)+0x40 (doubles), int +0, +4, +8}
using OverlayProvider = std::vector<int> (*)();
extern OverlayProvider g_overlay[5];   // index = id - 1000

// Render snapshot: +0x28 / +0xa8 / +0x128 of the 0x1c0-byte object at DAT_18a2f8598
// (operator new at 0x180105720, ctor FUN_18015f760, which stores the pointer at 0x18015f7dc).
// Written at the top of Nametags slot 7 (glGetDoublev 0xba6 / 0xba7, glGetIntegerv 0xba2,
// 0x1800d2cff..0x1800d2d23). The exe reads these 0x110 bytes straight out of the game's
// memory at the address message 1002 returns. Heap-allocated at startup, as the original.
struct RenderSnapshot { double modelview[16]; double projection[16]; int viewport[4]; };
static_assert(sizeof(RenderSnapshot) == 0x110, "exe reads 0x110 bytes");
extern RenderSnapshot* g_renderSnapshot;

// Outbound channel to the exe (port + 2, DAT_1802e1c48; defined in Entry.cpp) and the in-game
// GUI open flag (DAT_1802d6f95; defined in modules/InGameGui.cpp).
extern Connection* g_outbound;
extern bool g_guiOpen;

// The module container (DAT_1802e1c30[1], a vector of module pointers).
extern std::vector<PayloadModule*> g_modules;
PayloadModule* findModule(int id);


// Startup, from FUN_180009b20 (variant B path):
//   send 300, recv int -> handshakeValue; send 500; send the game version line
//   (FUN_180025c80: "1.7.10" / "1.8.9" from the window title, else derived from
//   ForgeVersion); then the initial sync: dispatch pushed messages until id 100.
// The base port is DAT_1801f0330 (file default 2000), replaced by the thread parameter the
// manual mapper passes to `tim` when non-zero. Channels: port (this one), port+1 (push
// thread), port+2 (outbound, DAT_1802e1c48). CORRECTED 2026-12-02: an earlier note named
// DAT_1801f0344. Variant A (vanilla) instead sends 203 and a "0"/"1" flag; not reproduced.
bool handshake(Connection& c, const std::string& gameVersion);
// FUN_180009800 (variant B, after the registry is built): send 21, then the account name
// (Minecraft.session.username, accessors 0 +0x80 / 45 +0x10) as an XOR line.
void reportUsername(Connection& c, JNIEnv* env);
// FUN_18000a210 (thread): connect to port + 1 and run the push loop FUN_18015d620 until
// message 100; on exit FUN_180164ed0(conn, 0) closes without sending "101".
void pushLoop(int port, JNIEnv* env);
void initialSync(Connection& c, JNIEnv* env);

// FUN_18015d6b0 + handler: read the arguments of message `id` and apply them. Returns false
// for ids FUN_18015d6b0 does not know (null handler: anything but 101-108, 110-114,
// 1000-1004); the callers then read the next line as an id, as the original does.
bool dispatch(int id, Connection& c, JNIEnv* env);

} // namespace payload
