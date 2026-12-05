// The payload's end of the exe connection. Provenance per function below; overview in
// PAYLOAD_UNDERSTANDING.md §29.
#include "Trace.h"
#include "Bridge.h"
#include "ImGuiHost.h"
#include "Helpers.h"
#include "PayloadModule.h"
#include "Api.h"
#include "Macros.h"
#include "modules/ItemFilters.h"
#include <ws2tcpip.h>
#include <cctype>
#include <cstring>

namespace payload {

std::vector<PayloadModule*> g_modules;
TextGuiFeed g_textGui;
OverlayProvider g_overlay[5] = {};
RenderSnapshot* g_renderSnapshot = new RenderSnapshot();   // zeroed; the original's block is
                                                          // operator new + ctor (0x180105720)
std::vector<Macro> g_macros;
std::vector<SearchBlock> g_searchBlocks;
std::atomic<bool> g_macrosDirty{false};
std::atomic<bool> g_searchBlocksDirty{false};
std::atomic<bool> g_searchBlocksResized{false};   // list +0x18

// --- wire (FUN_180164990 / c90 / c10 / b20) ------------------------------------------------
Connection::Connection(int port) {
    WSADATA wsa;
    WSAStartup(0x202, &wsa);
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;            // the original leaves family 0
    hints.ai_socktype = SOCK_STREAM;        // 1
    hints.ai_protocol = IPPROTO_TCP;        // 6
    addrinfo* res = nullptr;
    const std::string p = std::to_string(port);
    if (getaddrinfo("127.0.0.1", p.c_str(), &hints, &res) != 0) return;
    for (addrinfo* a = res; a; a = a->ai_next) {
        m_sock = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (m_sock == INVALID_SOCKET) break;
        if (connect(m_sock, a->ai_addr, static_cast<int>(a->ai_addrlen)) != SOCKET_ERROR) break;
        closesocket(m_sock);
        m_sock = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (m_sock != INVALID_SOCKET) {
        const char on = 1;
        setsockopt(m_sock, IPPROTO_TCP, TCP_NODELAY, &on, 1);
    }
}

// FUN_180164ed0 (and the inline copy for the outbound channel at 0x18000a0a4): shutdown(1),
// closesocket, then WSACleanup (0x180164f59 / 0x18000a0c4), balancing the WSAStartup in the
// constructor. The optional "101" (r8b != 0) is sent only by the unload thread FUN_18000a190.
Connection::~Connection() {
    if (m_sock != INVALID_SOCKET) { shutdown(m_sock, SD_SEND); closesocket(m_sock); }
    WSACleanup();
}

// FUN_180164c90 takes a C string: the length is strlen (0x180164cb0), so it stops at a NUL.
void Connection::sendLine(const std::string& s) {
    send(m_sock, s.c_str(), static_cast<int>(std::strlen(s.c_str())), 0);
    send(m_sock, "\n", 1, 0);
}

void Connection::sendRaw(const void* p, int n) {
    send(m_sock, static_cast<const char*>(p), n, 0);
}

void Connection::sendInt(int v) { sendLine(std::to_string(v)); }

// The tail of FUN_18016e640 (0x18016e73f): malloc(n + 1), ONE recv(n) (no loop on a short
// read), buf[n] = 0, then the buffer is used as a C string -- so it ends at the first NUL.
std::string Connection::recvRaw(int n) {
    std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
    const int got = n > 0 ? recv(m_sock, &out[0], n, 0) : 0;
    out.resize(got > 0 ? static_cast<size_t>(got) : 0);
    out.resize(std::strlen(out.c_str()));
    return out;
}

// FUN_180164b20: the byte buffer starts at 0 (0x180164b3f); each pass recv()s one byte, stops
// on '\n', otherwise appends the byte and only THEN tests recv's result (0x180164bd6 jg). So a
// failed / closed recv appends the stale byte once (0 at the start of a line -> "") and ends
// the line. The result is a C string (NUL-terminated at 0x180164be8).
std::string Connection::recvLine() {
    std::string out;
    char ch = 0;
    for (;;) {
        const int r = recv(m_sock, &ch, 1, 0);
        if (ch == '\n') break;
        out.push_back(ch);
        if (r <= 0) break;
    }
    out.resize(std::strlen(out.c_str()));
    return out;
}

PayloadModule* findModule(int id) {
    for (PayloadModule* m : g_modules) if (m->id() == id) return m;
    return nullptr;
}

// --- handlers ----------------------------------------------------------------------------

// FUN_1800fe4d0: may a key-bind toggle apply right now? External-overlay mode (state+0x11): GetForegroundWindow() == game window
// (not reproduced; +0x11 is written only by the dead variant A). Otherwise FUN_180139950:
// version > 0x19 ? mc.mouseHelper.mouseGrabbed (accessor 0 +0x98 -> accessor 55 +0x10) :
// mc.inGameHasFocus (accessor 0 +0x10). No ExceptionCheck / ExceptionClear in either
// function (V6_review B1): a pending exception stays pending.
static bool keyToggleAllowed(JNIEnv* env) {
    jobject mc = env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
    if (!mc) return false;   // RECON guard: GetBooleanField / GetObjectField on null
    bool r;
    if (g_api.version() > 0x19) {
        jobject mh = env->GetObjectField(mc, g_api.f(0, 0x98));
        r = mh && env->GetBooleanField(mh, g_api.f(55, 0x10));   // RECON guard: mh
        if (mh) env->DeleteLocalRef(mh);
    } else {
        r = env->GetBooleanField(mc, g_api.f(0, 0x10));
    }
    env->DeleteLocalRef(mc);
    return r;
}

// DAT_1802d6f10 + 0x12 is markModuleToggled() / moduleToggled() (Api.cpp), also read by the
// shutdown JVM_GC gate FUN_180136980.

// 101, FUN_18015ce20: module id, on, fromKey.
static void onToggle(Connection& c, JNIEnv* env) {
    const int id = c.recvInt();
    const bool on = c.recvInt() != 0;
    const bool fromKey = c.recvInt() != 0;
    PayloadModule* m = findModule(id);
    VTRACE("101 toggle id=%d on=%d key=%d found=%d", id, on, fromKey, m != nullptr);
    // Unknown module: the original replies "0" even when !fromKey, when the exe is not
    // waiting for a reply. Reproduced.
    if (!m || (fromKey && !keyToggleAllowed(env))) { c.sendLine("0"); return; }
    if (m->id() > 0 && !moduleToggled()) {   // 0x18015cf76 / 0x18015cffb
        // The original calls the app's vtable slot 2 once here (app = DAT_1802e1c30, vtable
        // 0x1801dee28 [2] = 0x180012100 = _guard_check_icall, an empty function): a no-op.
        markModuleToggled();
    }
    if (on) { m->onEnable();  if (env) m->onEnableJni(env); }
    else    { m->onDisable(); if (env) m->onDisableJni(env); }
    m->setEnabled(on);
    if (fromKey) c.sendLine("1");
}

// 102 / 103, FUN_18015ca50 / FUN_18015acf0: module id, setting idx, value.
static void onSetValue(Connection& c, bool isBool) {
    const int id = c.recvInt();
    const int idx = c.recvInt();
    const int v = c.recvInt();
    VTRACE("%d set id=%d idx=%d v=%d", isBool ? 103 : 102, id, idx, v);
    PayloadModule* m = findModule(id);
    if (!m) return;
    // FUN_18015ca50 walks the module's INT list (+0x218), FUN_18015acf0 its BOOL list
    // (+0x230). FUN_180017590 files a Range (type 3) by putting its two inner halves (idx and
    // idx+500, +0x230 / +0x238) into the int list instead of the range itself, so a 102 for a
    // range half lands on the half. Ints go through vtable+0x28 (slot 5: FUN_1801638d0 for a
    // plain int, FUN_180164960 for a half) -- setIntValue.
    for (Setting* s : m->settings()) {
        if (isBool) {
            if (s->type == Setting::Bool && s->idx == idx) s->bValue = v != 0;   // +0x240
        } else if (s->type == Setting::Int) {
            if (s->idx == idx) s->setIntValue(v);
        } else if (s->type == Setting::Range) {
            if (s->rangeLo && s->rangeLo->idx == idx) s->rangeLo->setIntValue(v);
            if (s->rangeHi && s->rangeHi->idx == idx) s->rangeHi->setIntValue(v);
        }
    }
}

// 104, FUN_18015b1a0: count, key, then each name XOR key; FUN_180103210 decodes,
// lower-cases and appends. The list is cleared first (FUN_180103540).
static void onFriends(Connection& c) {
    const int n = c.recvInt();
    const int key = c.recvInt();
    g_friends.clear();
    for (int i = 0; i < n; ++i) {
        std::string s = c.recvLine();
        // FUN_180103210: XOR strlen(line) bytes of a strdup copy with the key's low byte, then
        // tolower until the first NUL (0x180103283) -- a byte equal to the key ends the name.
        for (char& ch : s) ch = static_cast<char>(ch ^ key);
        s.resize(std::strlen(s.c_str()));
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        g_friends.push_back(s);
    }
}

// FUN_18015d060 0x18015d116 / FUN_18015adf0: the FIRST entry of module +0x260 whose +0x20c
// equals idx, whatever its type. +0x260 holds every setting in add order (FUN_180017590);
// a Range is followed there by its lo / hi halves (lo shares the Range's idx, hi = idx+500).
// With an unknown module id 112 dereferences null (it searches "module 0") and 114 returns;
// here the message is just consumed.
// DEVIATION: when the first match is not of type t1 / t2 the original still writes its
// +0x264 / +0x22c.. fields (aliasing other members); the recon writes nothing. No module
// has such an idx overlap (R2_infra M1), so this is unreachable with the current modules.
static Setting* findSetting(int modId, int idx, Setting::Type t1, Setting::Type t2) {
    PayloadModule* m = findModule(modId);
    if (!m) return nullptr;
    Setting* hit = nullptr;
    for (Setting* s : m->settings()) {
        if (s->idx == idx) { hit = s; break; }
        if (s->type == Setting::Range) {
            if (s->rangeLo && s->rangeLo->idx == idx) { hit = s->rangeLo; break; }
            if (s->rangeHi && s->rangeHi->idx == idx) { hit = s->rangeHi; break; }
        }
    }
    if (hit && (hit->type == t1 || hit->type == t2)) return hit;
    return nullptr;
}

// 111 walks the whitelist list +0x248 instead (FUN_18015d180), which holds only whitelist
// settings, so the first idx match among the whitelists is the original's pick.
static Setting* findWhitelist(int modId, int idx) {
    PayloadModule* m = findModule(modId);
    if (!m) return nullptr;
    for (Setting* s : m->settings())
        if (s->type == Setting::Whitelist && s->idx == idx) return s;
    return nullptr;
}

// 105, FUN_18015b310: count, then per macro: item (^ 0x0B), id, delay, double-click, dc delay.
static void onMacros(Connection& c) {
    const int n = c.recvInt();
    std::vector<Macro> list;
    for (int i = 0; i < n; ++i) {
        Macro m;
        m.item = c.recvLine();
        for (char& ch : m.item) ch = static_cast<char>(ch ^ 0x0B);
        // Stored as a C string at entry +0x400 (0x18015b476): a 0x0B byte becomes NUL and ends it.
        m.item.resize(std::strlen(m.item.c_str()));
        m.id = c.recvLine();
        m.delay = c.recvInt();
        m.doubleClick = c.recvInt() != 0;
        m.dcDelay = c.recvInt();
        list.push_back(std::move(m));
    }
    g_macros = std::move(list);        // the old entries are freed (FUN_180137050)
    g_macrosDirty = true;              // *(list + 0x18) = 1
}

// 106, FUN_18015b6c0: count, then macro ids to fire. They go to FUN_180137c70, which (once,
// guarded by DAT_1802d6f25) copies the matching macros and runs them on a new thread
// (FUN_180137110), see Macros.cpp.
static void onFireMacros(Connection& c) {
    const int n = c.recvInt();
    std::vector<std::string> ids;
    for (int i = 0; i < n; ++i) ids.push_back(c.recvLine());
    fireMacros(ids);
}

// 108, FUN_18015b8f0: the exe asks for the name under the crosshair. Outside external mode:
// pointedEntity(reach 4.5) -> Entity +0x118 -> accessor 31 +0x10 -> stripControlCodes,
// each byte ^ 9, sent as one line. No entity (or external mode): an empty line.
// FUN_1800f7c10 is called with only the env (0x18015b990); it reads Minecraft itself, so the
// handler fetches no player (V6_review B2).
static void onMiddleClickFriend(Connection& c, JNIEnv* env) {
    std::string out;
    if (env) {   // RECON guard
        JniRef e = JniRef::adopt(env, pointedEntity(env, nullptr, 4.5));
        if (!e.isNull()) {
            JniRef text(env, env->CallObjectMethod(e.get(), g_game.mEntityNameText));
            JniRef str(env, text.isNull() ? nullptr
                                          : env->CallObjectMethod(text.get(), g_game.mTextToString));
            JniRef clean(env, str.isNull() ? nullptr
                                           : env->CallStaticObjectMethod(g_game.cStringUtils,
                                                 g_game.mStripControlCodes, str.get()));
            if (!clean.isNull()) {
                const char* u = env->GetStringUTFChars(static_cast<jstring>(clean.get()), nullptr);
                out = u ? u : "";
                if (u) env->ReleaseStringUTFChars(static_cast<jstring>(clean.get()), u);
                // RECON guard: n > 0xff ends the process in the original (range check
                // FUN_18018eab0 after the memcpy into the 0x100 buffer).
                if (out.size() > 0xff) out.resize(0xff);
                for (char& ch : out) ch = static_cast<char>(ch ^ 9);
                // The length sent is strlen AFTER the XOR (0x18015bc02): a tab ends the name.
                out.resize(std::strlen(out.c_str()));
            }
        }
    }
    c.sendLine(out);
}

// 110, FUN_18015b280: the exe's "Sync settings". Reply: a 4-byte native-endian length, then
// the bytes of ImGui::SaveIniSettingsToMemory (FUN_18010d800) -- the in-game GUI's layout --
// or length 0 while that GUI is not initialised (DAT_1802d6fec). The exe stores it in the
// profile (its bridge request 20 serves it back). guiSaveIni() (ImGuiHost.cpp) is empty
// unless the GUI was built (VAPE_HAVE_IMGUI) and has initialised.
static void onSyncSettings(Connection& c) {
    const std::string ini = guiSaveIni();
    const int len = static_cast<int>(ini.size());
    c.sendRaw(&len, 4);
    c.sendRaw(ini.data(), len);   // sent even when len is 0 (0x18015b2ed)
}

// 111, FUN_18015d180: module id, idx, enabled, count, items. Items go through FUN_1800ffbb0:
// skipped if already present (compared BEFORE lower-casing), then lower-cased and appended.
static void onWhitelist(Connection& c) {
    const int mod = c.recvInt();
    const int idx = c.recvInt();
    const bool on = c.recvInt() != 0;
    Setting* s = findWhitelist(mod, idx);
    if (s) { s->wlEnabled = on; s->items.clear(); }
    const int n = c.recvInt();
    for (int i = 0; i < n; ++i) {
        std::string item = c.recvLine();
        if (!s) continue;
        bool dup = false;
        for (const std::string& have : s->items) if (have == item) { dup = true; break; }
        if (dup) continue;
        for (char& ch : item) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        s->items.push_back(item);
    }
}

// 112, FUN_18015d060: module id, idx, selected option.
static void onEnum(Connection& c) {
    const int mod = c.recvInt();
    const int idx = c.recvInt();
    const int sel = c.recvInt();
    if (Setting* s = findSetting(mod, idx, Setting::Enum, Setting::Color)) s->selected = sel;
}

// FUN_180162570(env, name): the block id whose item's display name, lower-cased, equals
// `name`. Three branches, on DAT_1802d6f50 (g_api.version()) and DAT_1802d6f01
// (g_api.vanilla(), ctx+0x54). Every Java object the original keeps is in a 0x20-byte holder
// (JniRef: live counter ++, NewGlobalRef when non-null); the raw local refs the calls return
// are never deleted, as in the original. Holders are destroyed in the original's order (a
// reassigned `= JniRef()` marks an early destroy). No exception checks anywhere (0 vtable
// +0x720 calls). The Iterable / Iterator accessors are the DAT_1802d6f10+0x11 == 0 variant
// (acc 72 +0x10, acc 73 +0x10 / +0x18, table DAT_1802e1cb0); the +0x11 != 0 variant
// (DAT_1802e1bb0 +0x48 +0x18 / +0x50 +0x18 / +0x20) is not reproduced (Jni.h, variant B).
//
// version < 0x1a (0x1801625cb..0x180162c5a):
//   map  = GetStaticObjectField(accClass 8, acc 8 +0x38)        (0x1801625de, BLOCK_TO_ITEM)
//   keys = map.(acc 54 +0x18)() ; iter = keys.(acc 72 +0x10)()  (keySet / iterator)
//   while iter.(acc 73 +0x10)():                                (hasNext; false -> 0)
//     key  = iter.(acc 73 +0x18)() ; val = map.(acc 54 +0x10)(key)  (next / get, raw key)
//     key, val held; stack = NewObject(accClass 7, acc 7 +0x30, val) held (vtable 0x1801db460)
//     id   = CallStaticIntMethod(accClass 28, acc 28 +0x18, key)     (getIdFromBlock)
//     text = FUN_1801424e0(stack, buf, 0) (itemfilter::displayName); tolower
//     equal -> return id
// version >= 0x1a, vanilla (0x180162c6c..0x1801630d0):
//   blk = GetStaticObjectField(accClass 78, acc 78 +0x10)       (Registry.BLOCK)
//   for i in 0..999: b = blk.(acc 79 +0x18)(i) (getByValue); name chain below;
//     equal -> return i (the index; no getId call on this path)
// version >= 0x1a, not vanilla (0x1801630d5..0x180163847):
//   active = GetStaticObjectField(accClass 80, acc 80 +0x10)    (RegistryManager.ACTIVE)
//   reg    = active.(acc 80 +0x18)(class 0x148 = Block)         (getRegistry; active dropped)
//   it     = reg.(acc 72 +0x10)(); blk = GetStaticObjectField(accClass 78, acc 78 +0x10)
//   while it.(acc 73 +0x10)(): b = it.(acc 73 +0x18)(); name chain below;
//     id = blk.(acc 79 +0x10)(b) (getId, every pass, before the compare); equal -> return id
//   hasNext false -> 0
// name chain (>= 0x1a, inline, not FUN_1801424e0): item = b.(acc 28 +0x28)() (asItem),
//   text = item.(acc 8 +0x20)() (getName), s = text.(acc 31 +0x10)() (getFormattedText /
//   getString); GetStringUTFLength, GetStringUTFChars, memcpy n bytes into a 0x100-byte
//   memset buffer, buf[n] = 0, ReleaseStringUTFChars; the text holder is dropped before the
//   tolower loop. The original's stack buffer overflows for n >= 0x100; std::string does not.
// Lower-casing: the original passes the signed char to the UCRT tolower (ASCII-only while
// the locale is unchanged); the unsigned-char std::tolower below gives the same bytes.
// Compare: byte loop to the first NUL against `name` (0x180162f42 / 0x180163640).

// >= 0x1a name chain (0x180162d5c..0x180162f36 / 0x180163407..0x1801635f9).
static std::string blockItemName(JNIEnv* env, const JniRef& block, JniRef& item) {
    item = JniRef(env, env->CallObjectMethod(block.get(), g_api.m(28, 0x28)));   // asItem
    JniRef text(env, env->CallObjectMethod(item.get(), g_api.m(8, 0x20)));      // getName
    jstring s = static_cast<jstring>(env->CallObjectMethod(text.get(), g_api.m(31, 0x10)));
    std::string buf;
    if (s) {   // RECON guard: GetStringUTFLength / Chars on null crash in the original
        const jsize n = env->GetStringUTFLength(s);                // vtable +0x540
        const char* u = env->GetStringUTFChars(s, nullptr);        // vtable +0x548
        buf.assign(u, static_cast<size_t>(n));                     // FUN_180192d80 (memcpy n)
        env->ReleaseStringUTFChars(s, u);                          // vtable +0x550
        buf.resize(std::strlen(buf.c_str()));                      // used as a C string
    }
    text = JniRef();   // 0x180162f0a / 0x1801635cc: text holder destroyed before tolower
    for (char& ch : buf) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return buf;
}

static int blockIdByName(JNIEnv* env, const std::string& name) {
    if (!env) return 0;   // RECON guard: the recon may run the 113 handler without a JNIEnv
    if (g_api.version() < 0x1a) {
        JniRef map(env, env->GetStaticObjectField(g_api.accClass(8), g_api.f(8, 0x38)));
        JniRef keys(env, env->CallObjectMethod(map.get(), g_api.m(54, 0x18)));
        JniRef iter(env, env->CallObjectMethod(keys.get(), g_api.m(72, 0x10)));
        while (env->CallBooleanMethod(iter.get(), g_api.m(73, 0x10))) {        // 0x180162783
            jobject key = env->CallObjectMethod(iter.get(), g_api.m(73, 0x18));  // 0x1801627d5
            jobject val = env->CallObjectMethod(map.get(), g_api.m(54, 0x10), key);   // 0x1801627fe
            JniRef keyH(env, key);
            JniRef valH(env, val);
            JniRef stack(env, env->NewObject(g_api.accClass(7), g_api.m(7, 0x30), valH.get()));
            const jint id = env->CallStaticIntMethod(g_api.accClass(28), g_api.m(28, 0x18),
                                                     keyH.get());               // 0x180162917
            std::string buf = itemfilter::displayName(env, stack.get());   // FUN_1801424e0(.., 0)
            for (char& ch : buf) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (buf == name) return id;   // holders: stack, val, key, iter, keys, map
        }
        return 0;                         // 0x180162c58
    }
    if (g_api.vanilla()) {                // DAT_1802d6f01 != 0 (0x180162c5f)
        JniRef blk(env, env->GetStaticObjectField(g_api.accClass(78), g_api.f(78, 0x10)));
        for (jint i = 0; i < 1000; ++i) {                                       // 0x180162ff8
            JniRef block(env, env->CallObjectMethod(blk.get(), g_api.m(79, 0x18), i));
            JniRef item;
            const std::string buf = blockItemName(env, block, item);
            if (buf == name) return i;    // holders: item, block, blk (0x180163009..)
        }
        return 0;
    }
    JniRef active(env, env->GetStaticObjectField(g_api.accClass(80), g_api.f(80, 0x10)));
    JniRef reg(env, env->CallObjectMethod(active.get(), g_api.m(80, 0x18), g_api.cls(0x148)));
    active = JniRef();                    // 0x18016321e: dropped once reg is held
    JniRef it(env, env->CallObjectMethod(reg.get(), g_api.m(72, 0x10)));
    JniRef blk(env, env->GetStaticObjectField(g_api.accClass(78), g_api.f(78, 0x10)));
    while (env->CallBooleanMethod(it.get(), g_api.m(73, 0x10))) {               // 0x180163374
        JniRef block(env, env->CallObjectMethod(it.get(), g_api.m(73, 0x18)));
        JniRef item;
        const std::string buf = blockItemName(env, block, item);
        const jint id = env->CallIntMethod(blk.get(), g_api.m(79, 0x10), block.get());  // 0x180163624
        if (buf == name) return id;       // holders: item, block, blk, it, reg
    }
    return 0;                             // 0x180163380 -> 0x180163764
}

// 107 (FUN_18015c290) / 113 (FUN_18015c620): count, then per block: block id, id, [113 only:
// name], enabled, r, g, b. 107 is the older form without the name.
static void onSearchBlocks(Connection& c, JNIEnv* env, bool withName) {
    const int n = c.recvInt();
    std::vector<SearchBlock> list;
    for (int i = 0; i < n; ++i) {
        SearchBlock b;
        b.blockId = c.recvInt();
        b.id = c.recvLine();
        if (withName) b.name = c.recvLine();
        b.enabled = c.recvInt() != 0;
        b.r = c.recvInt(); b.g = c.recvInt(); b.b = c.recvInt();
        // FUN_18015c620 0x18015c811, after all seven lines of the entry are read: version >= 0xf
        // (1.8.9+) lower-cases the stored name (+4), then FUN_180162570(env, name) replaces the
        // block id (+0) when it returns non-zero (0x18015c84c). 107 has no such step.
        if (withName && g_api.version() >= 0xf) {
            for (char& ch : b.name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (const int id = blockIdByName(env, b.name)) b.blockId = id;
        }
        list.push_back(std::move(b));
    }
    // FUN_1801621d0: same count -> copy enabled / r / g / b onto the entries with the same
    // block id (entry +0) and keep the list; different count -> +0x18 (resized) = 1, replace
    // the list, +0x19 (dirty) = 1. +0x18 is otherwise written 0 on every receive.
    if (list.size() == g_searchBlocks.size()) {
        g_searchBlocksResized = false;
        for (SearchBlock& cur : g_searchBlocks)
            for (const SearchBlock& in : list)
                if (cur.blockId == in.blockId) { cur.enabled = in.enabled; cur.r = in.r; cur.g = in.g; cur.b = in.b; }
    } else {
        g_searchBlocksResized = true;
        g_searchBlocks = std::move(list);
        g_searchBlocksDirty = true;
    }
}

// 114, FUN_18015adf0: module id, idx, hue, sat, vib, opacity (each * 100), rainbow.
static void onColor(Connection& c) {
    const int mod = c.recvInt();
    const int idx = c.recvInt();
    const int h = c.recvInt(), sa = c.recvInt(), v = c.recvInt(), a = c.recvInt();
    const bool rainbow = c.recvInt() != 0;
    if (Setting* s = findSetting(mod, idx, Setting::Enum, Setting::Color)) {
        // cvtdq2pd / divsd 100.0 / cvtpd2ps (0x18015ae97..): divided in double, then narrowed.
        s->h = static_cast<float>(h / 100.0); s->s = static_cast<float>(sa / 100.0);
        s->v = static_cast<float>(v / 100.0);
        s->rainbow = rainbow;
        s->a = static_cast<float>(a / 100.0);
    }
}

// 1000/1001/1002/1004: reply = int32 byte length, then the payload (raw send, not lines).
// 1002 (FUN_18015d370): length 4, then (uint32)DAT_18a2f8598 + 0x28 (32-bit add, 0x18015d39b),
// i.e. the low 32 bits of the snapshot's address, computed on every request and independent
// of Nametags or slot 7 having run. The exe sign-extends it (movsxd at 0x1400bc2fa) for
// ReadProcessMemory, so it only works while the block lies below 2 GB (an original limit).
static void onOverlayRequest(int id, Connection& c) {
    std::vector<int> words;
    if (id == 1002)
        words.push_back(static_cast<int>(static_cast<uint32_t>(
            reinterpret_cast<uintptr_t>(g_renderSnapshot->modelview))));
    else if (OverlayProvider p = g_overlay[id - 1000]) words = p();
    if (words.empty()) words.push_back(0);
#ifdef VAPE_TRACE
    { static int t[5] = {}; const int k = (id - 1000) % 5; if (t[k] < 400 && (t[k]++ % 80) == 0)
        VTRACE("overlay %d -> %zu words, w0=%d snapshot=%p", id, words.size(), words[0], (void*)g_renderSnapshot->modelview); }
#endif
    const int bytes = static_cast<int>(words.size() * sizeof(int));
    c.sendRaw(&bytes, 4);
    c.sendRaw(words.data(), bytes);
}

// 1003, FUN_18015cb60: x, y; then once (until +0x2a8 is set) reply "1" and read count entries
// of (module id, colour, display name). id > 0: module(id)+0x210 = colour, names[id] = name.
// Every later 1003 replies "0".
static void onTextGuiFeed(Connection& c) {
    g_textGui.x = c.recvInt();
    g_textGui.y = c.recvInt();
    if (g_textGui.received) { c.sendLine("0"); return; }
    c.sendLine("1");
    const int n = c.recvInt();
    for (int i = 0; i < n; ++i) {
        const int mid = c.recvInt();
        const int colour = c.recvInt();
        std::string name = c.recvLine();
        if (mid > 0) {
            if (PayloadModule* m = findModule(mid)) m->setListColor(static_cast<unsigned>(colour));
            g_textGui.names[mid] = name;
        }
    }
    g_textGui.received = true;
}

bool dispatch(int id, Connection& c, JNIEnv* env) {
    switch (id) {
    case 101: onToggle(c, env); return true;
    case 102: onSetValue(c, false); return true;
    case 103: onSetValue(c, true); return true;
    case 104: onFriends(c); return true;
    case 105: onMacros(c); return true;
    case 106: onFireMacros(c); return true;
    case 107: onSearchBlocks(c, env, false); return true;
    case 108: onMiddleClickFriend(c, env); return true;
    case 110: onSyncSettings(c); return true;
    case 111: onWhitelist(c); return true;
    case 112: onEnum(c); return true;
    case 113: onSearchBlocks(c, env, true); return true;
    case 114: onColor(c); return true;
    case 1000: case 1001: case 1002: case 1004: onOverlayRequest(id, c); return true;
    case 1003: onTextGuiFeed(c); return true;
    default:
        return false;
    }
}

// --- startup (FUN_180009b20) ---------------------------------------------------------------
bool handshake(Connection& c, const std::string& gameVersion) {
    if (!c.ok()) return false;   // RECON guard (see Entry.cpp run)
    c.sendInt(300);
    c.handshakeValue = c.recvInt();
    c.sendInt(500);
    c.sendLine(gameVersion);
    return true;
}

// FUN_180164d30: strlen of the input, XOR that many bytes with the low byte of +0x18, send
// exactly that many bytes (a byte that XORs to NUL is still sent), then "\n".
void Connection::sendXorLine(const std::string& s) {
    std::string x(s.c_str());
    const char k = static_cast<char>(handshakeValue & 0xff);
    for (char& ch : x) ch = static_cast<char>(ch ^ k);
    send(m_sock, x.data(), static_cast<int>(x.size()), 0);
    send(m_sock, "\n", 1, 0);
}

// FUN_180009800 has no ExceptionCheck (V6_review B3); FUN_180009b20 clears pending
// exceptions right after it (0x180009e34 loop, Entry.cpp).
void reportUsername(Connection& c, JNIEnv* env) {
    jobject mc = env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
    // RECON guard: mc / session / name null tests (the original calls through them).
    jobject session = mc ? env->GetObjectField(mc, g_api.f(0, 0x80)) : nullptr;
    jstring name = session ? static_cast<jstring>(env->GetObjectField(session, g_api.f(45, 0x10)))
                           : nullptr;
    char buf[0x800] = {};
    if (name) {
        // GetStringUTFRegion(name, 0, GetStringUTFLength(name), buf) (0x180009966 / 0x180009987).
        const jsize n = env->GetStringUTFLength(name);
        env->GetStringUTFRegion(name, 0, n < 0x7ff ? n : 0x7ff, buf);   // RECON guard: clamp
    }
    c.sendInt(21);
    c.sendXorLine(buf);
}

// FUN_18015d620. No check that the connect worked, and an id FUN_18015d6b0 does not know
// (null handler, 0x18015d675) just reads the next line as an id. With a dead socket every
// recvLine is "" -> id 0 -> unknown, so the original spins here until the process ends;
// reproduced. Afterwards FUN_180164ed0(conn, 0): close without sending "101" (~Connection).
void pushLoop(int port, JNIEnv* env) {
    Connection c(port);
    for (;;) {
        const int id = c.recvInt();
        if (id == 100) break;
        dispatch(id, c, env);
    }
}

// The session loop inlined in FUN_180009b20 (0x180009f53..0x180009fa6): same as the push loop.
void initialSync(Connection& c, JNIEnv* env) {
    for (;;) {
        const int id = c.recvInt();
        if (id == 100) break;            // end of the exe's initial push
        dispatch(id, c, env);
    }
}

} // namespace payload
