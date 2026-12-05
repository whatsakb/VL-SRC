#include "Bridge.h"
#include <cstdio>
#include <cstdlib>

#pragma comment(lib, "ws2_32.lib")

Connection::~Connection() {
    if (m_client != INVALID_SOCKET) closesocket(m_client);
    if (m_listen != INVALID_SOCKET) closesocket(m_listen);
}

// FUN_14017e130
bool Connection::listen(int port) {
    m_port = port;
    m_buf.assign(0xa00000, 0);

    WSADATA wsa;
    int r = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (r != 0) {
        printf("WSAStartup failed with error: %d\n", r);
        return false;
    }

    addrinfo hints = {};
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags    = AI_PASSIVE;

    char portStr[16];
    _itoa_s(port, portStr, 10);
    addrinfo* res = nullptr;
    r = getaddrinfo(nullptr, portStr, &hints, &res);
    if (r != 0) {
        printf("getaddrinfo failed with error: %d\n", r);
        WSACleanup();
        return false;
    }

    m_listen = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (m_listen == INVALID_SOCKET) {
        printf("socket failed with error: %ld\n", WSAGetLastError());
        freeaddrinfo(res);
        WSACleanup();
        return false;
    }

    if (bind(m_listen, res->ai_addr, (int)res->ai_addrlen) == SOCKET_ERROR) {
        printf("bind failed with error: %d\n", WSAGetLastError());
        freeaddrinfo(res);
        closesocket(m_listen);
        m_listen = INVALID_SOCKET;
        WSACleanup();
        return false;
    }
    freeaddrinfo(res);

    if (::listen(m_listen, SOMAXCONN) == SOCKET_ERROR) {
        printf("listen failed with error: %d\n", WSAGetLastError());
        closesocket(m_listen);
        m_listen = INVALID_SOCKET;
        WSACleanup();
        return false;
    }
    return true;
}

// FUN_14017e3a0
void Connection::accept() {
    if (m_client != INVALID_SOCKET) return;
    m_client = ::accept(m_listen, nullptr, nullptr);
    if (m_client == INVALID_SOCKET) {
        printf("accept failed with error: %d\n", WSAGetLastError());
        closesocket(m_listen);
        WSACleanup();
    } else {
        closesocket(m_listen);
    }
    m_listen = INVALID_SOCKET;
}

// FUN_14017e420
void Connection::close() {
    if (shutdown(m_client, SD_SEND) == SOCKET_ERROR)
        printf("shutdown failed with error: %d\n", WSAGetLastError());
    closesocket(m_client);
    m_client = INVALID_SOCKET;
    WSACleanup();
}

// FUN_14017e490
void Connection::sendLine(const char* s) {
    send(m_client, s, (int)strlen(s), 0);
    send(m_client, "\n", 1, 0);
}

// FUN_14017e510 (takes the std::string by value and destroys it)
void Connection::sendString(const std::string& s) { sendLine(s.c_str()); }

// FUN_14017e550: 10-byte buffer, sprintf("%i")
void Connection::sendInt(int v) {
    char buf[16] = {};
    sprintf_s(buf, "%i", v);
    sendLine(buf);
}

// FUN_14017e5c0: "%i\n" header (DAT_14043e37c) and the payload in one send, no trailing newline.
void Connection::sendBlob(const char* data, int len) {
    char hdr[0x400] = {};
    sprintf_s(hdr, "%i\n", len);
    std::string out(hdr);
    out.append(data, (size_t)len);
    send(m_client, out.data(), (int)out.size(), 0);
}

// FUN_14017e750: byte-at-a-time recv(MSG_WAITALL) until '\n' or the socket fails.
// Initial buffer 0x32000; the binary grows it by a fixed 0x32000 on overflow.
std::string Connection::recvLine() {
    std::string line;
    line.reserve(0x32000);
    char c = 0;
    int got = 1;
    while (got > 0) {
        got = recv(m_client, &c, 1, MSG_WAITALL);
        if (c == '\n') break;
        line.push_back(c);
    }
    // the binary returns the buffer as a C string: anything after an embedded NUL is lost
    return std::string(line.c_str());
}

// FUN_14017e960
int Connection::recvInt() { return atoi(recvLine().c_str()); }

// FUN_14017e8c0
const int* Connection::recvInts() {
    int len = 0;
    return reinterpret_cast<const int*>(recvBlob(len));
}

const char* Connection::recvBlob(int& len) {
    len = 0;
    recv(m_client, (char*)&len, 4, MSG_WAITALL);
    if (len == 0) return nullptr;
    // +1: room for the terminator the callers' strdup (FUN_1402e7c94) relies on
    if ((size_t)len + 1 > m_buf.size()) m_buf.resize((size_t)len + 1);
    recv(m_client, m_buf.data(), len, MSG_WAITALL);
    m_buf[(size_t)len] = 0;
    return m_buf.data();
}

// ---------------------------------------------------------------------------------------
namespace Bridge {

static Connection* g_main    = nullptr;   // main object (DAT_1404fd920) +8
static Connection* g_overlay = nullptr;   // DAT_1404fced8

Connection* main() { return g_main; }
void        setMain(Connection* c) { g_main = c; }
Connection* overlay() { return g_overlay; }

// FUN_140026f50
bool openOverlay(int port) {
    g_overlay = new Connection();
    return g_overlay->listen(port);
}

// FUN_140026fb0
void pingOverlay() {
    if (!g_overlay) return;
    g_overlay->accept();
    g_overlay->sendInt(100);
}

} // namespace Bridge
