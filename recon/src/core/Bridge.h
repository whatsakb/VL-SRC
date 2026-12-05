#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <vector>

// Local TCP link between VapeLite.exe and the component that runs inside the game.
//
// VapeLite.exe is always the *server*: it listens on loopback-unspecified (getaddrinfo with
// AI_PASSIVE, NULL host) and accepts exactly one client. The in-game side connects to it.
// That in-game component is NOT part of VapeLite.exe — no Java/JNI code, class names or
// class files exist in the binary, and how it gets into the game is handled by code this dump
// does not contain (virtualized). The ports are also assigned there.
//
// The binary's connection object is 0xa00018 bytes:
//   +0x00 listen SOCKET, +0x08 client SOCKET (INVALID until accepted),
//   +0x10 receive buffer for recvInts (0xa00000 bytes), +0xa00010 port.
class Connection {
public:
    Connection() = default;
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    // FUN_14017e130: WSAStartup(2.2), getaddrinfo(NULL, port, PASSIVE/INET/STREAM/TCP),
    // socket, bind, listen(SOMAXCONN). Errors are printed with the binary's strings.
    bool listen(int port);

    // FUN_14017e3a0: accept once; called before every exchange and a no-op afterwards.
    // On success the listening socket is closed (one client per connection object).
    void accept();

    // FUN_14017e420: shutdown(SD_SEND), closesocket, WSACleanup.
    void close();

    bool connected() const { return m_client != INVALID_SOCKET; }

    // ---- send side
    void sendLine(const char* s);                       // FUN_14017e490: s, then "\n"
    void sendString(const std::string& s);              // FUN_14017e510
    void sendInt(int v);                                // FUN_14017e550: "%i" + "\n"
    void sendBlob(const char* data, int len);           // FUN_14017e5c0: "%i\n" len + raw bytes

    // ---- receive side
    std::string recvLine();                             // FUN_14017e750 / FUN_14017e9d0
    int         recvInt();                              // FUN_14017e960: atoi(recvLine())
    // FUN_14017e8c0: 4-byte byte count, then that many raw bytes into the +0x10 buffer.
    // Returns nullptr when the count is 0 (the binary's callers dereference it anyway).
    const int*  recvInts();
    // Same function as the callers use it: the count goes to `len` (FUN_1401815d0 local_130).
    const char* recvBlob(int& len);

private:
    SOCKET m_listen = INVALID_SOCKET;   // +0x00
    SOCKET m_client = INVALID_SOCKET;   // +0x08
    std::vector<char> m_buf;            // +0x10 (0xa00000)
    int    m_port   = 0;                // +0xa00010
};

// Global connections. In the original their ports are set by virtualized code; the payload
// fixes them relative to its base port (default 2000, payload DAT_1801f0330):
//   main+8           base     exe → game pushes (toggles, friends, macros, setting changes;
//                             Sync.h). Created in virtualized code; in the recon by
//                             MainSession (core/MainSession.h), which runs the handshake and
//                             name mapping first and then calls setMain.
//   DAT_1404fced8    base+1   overlay feed (render/OverlayFeeds.h), opened by FUN_140026f50;
//                             the payload's push thread FUN_18000a210 serves it.
//   FUN_14019b5f0    base+2   game → exe settings API requests (SettingsApi.h), port
//                             DAT_1404fe158; the payload's outbound channel DAT_1802e1c48.
namespace Bridge {
    Connection* main();                             // FUN_14019b560()+8
    void        setMain(Connection* c);
    Connection* overlay();
    bool        openOverlay(int port);              // FUN_140026f50
    void        pingOverlay();                      // FUN_140026fb0: accept, send 100
}
