#include <algorithm>
#include <functional>
// See MainSession.h. RECON SUBSTITUTE for the original exe's virtualized handler: the message
// formats are the payload's (cited per step); the policies marked "recon choice" are not
// recoverable from either binary.
#include "MainSession.h"
#include "../render/LoadingScreen.h"
#include "Bridge.h"
#include "ModuleManager.h"
#include "Module.h"
#include "Setting.h"
#include "SettingsApi.h"
#include "Sync.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

namespace {

// ---------------------------------------------------------------------------------------
// Name mapping. RECON SUBSTITUTE: the original exe's tables are virtualized. This loads the
// standard MCP/SRG files for the version the payload reports (the 500 line) from
//     <exe dir>\mappings\<version>\
//         joined.srg   (MCP <= 1.12: CL:/FD:/MD: lines, notch -> deobf class + SRG member)
//      or joined.tsrg  (1.13+ tsrg v1: "notchClass deobfClass", then tab-indented
//                       "notchField srgField" / "notchMethod (notchDesc) srgMethod")
//         fields.csv / methods.csv   (MCP "searge,name,side,desc": SRG -> MCP name)
// and answers:
//     8  / 9   (Forge, SRG members, deobfuscated classes): the SRG name of the MCP member
//     42       (obfuscated vanilla): the notch class name
//     43 / 44  (obfuscated vanilla): the notch member name
// Anything not found (or no mapping folder) is answered with the requested name itself,
// which is right for a deobfuscated (development) client.
struct Member { std::string srg, notch, srgDesc, notchDesc; };

class MappingTable {
public:
    void load(const std::string& dir) {
        std::map<std::string, std::string> fieldNames = readCsv(dir + "\\fields.csv");
        std::map<std::string, std::string> methodNames = readCsv(dir + "\\methods.csv");
        if (!loadSrg(dir + "\\joined.srg", fieldNames, methodNames))
            loadTsrg(dir + "\\joined.tsrg", fieldNames, methodNames);
        printf("[MainSession] mappings from %s: %zu classes, %zu fields, %zu methods\n",
               dir.c_str(), m_classNotch.size(), m_fields.size(), m_methods.size());
    }

    std::string className(const std::string& deobf, bool notch) const {
        if (!notch) return deobf;
        auto it = m_classNotch.find(slashes(deobf));
        return it != m_classNotch.end() ? it->second : deobf;
    }
    std::string field(const std::string& owner, const std::string& mcp, bool notch) const {
        const Member* m = find(m_fields, owner, mcp, known(owner));
        if (!m) return mcp;
        return notch ? m->notch : m->srg;
    }
    // Always "name:desc" -- FUN_180025f00 takes the part before ':' and needs the ':'.
    std::string method(const std::string& owner, const std::string& mcp, bool notch) const {
        const Member* m = overload(owner, mcp);
        if (!m) m = find(m_methods, owner, mcp, known(owner));
        if (!m) return mcp + ":";
        return notch ? m->notch + ":" + m->notchDesc : m->srg + ":" + m->srgDesc;
    }

private:
    using Table = std::multimap<std::string, std::pair<std::string, Member>>;   // mcp -> (owner, m)

    // RECON SUBSTITUTE data. The request (owner + MCP name) carries no descriptor, but the
    // payload binds with the full descriptor it builds itself (FUN_180011e00 -> FUN_180106300,
    // GetMethodID in FUN_180026940 / FUN_180136000), so the original exe must answer the
    // overload that descriptor names. Where one owner declares two SRG methods with the same
    // MCP name, this picks the overload by its SRG parameter list:
    //   ItemPotion.getEffects: (ItemStack) func_77832_l, not (int) func_77834_f -- the payload
    //   asks for List getEffects(ItemStack) (accessor 24 +0x10, FUN_1801348f0).
    // (Found by binding every method on 1.8.9 and checking it against the recovered
    // descriptors; this was the only owner-level ambiguity that bound the wrong overload.)
    const Member* overload(const std::string& owner, const std::string& mcp) const {
        struct Pick { const char* owner; const char* mcp; const char* params; };
        static const Pick kPicks[] = {
            { "net/minecraft/item/ItemPotion", "getEffects", "(Lnet/minecraft/item/ItemStack;)" },
        };
        const std::string o = slashes(owner);
        for (const Pick& p : kPicks) {
            if (o != p.owner || mcp != p.mcp) continue;
            auto range = m_methods.equal_range(mcp);
            for (auto it = range.first; it != range.second; ++it)
                if (it->second.first == o && it->second.second.srgDesc.rfind(p.params, 0) == 0)
                    return &it->second.second;
        }
        return nullptr;
    }

    static std::string slashes(std::string s) { for (char& c : s) if (c == '.') c = '/'; return s; }

    // Exact owner first. Recon choice: else the first class declaring a member with that MCP
    // name (the payload names members on subclasses, e.g. posX on the player class).
    // Exact owner first; otherwise any owner with that name (inherited members -- SRG has no
    // hierarchy), but only when the requested owner is itself a game class: a JDK owner
    // (e.g. java/util/function/Supplier.get) must come back unmapped, not as the first game
    // method that happens to be called "get" (NibbleArray.func_76582_a).
    bool known(const std::string& owner) const { return m_classNotch.count(slashes(owner)) != 0; }
    static const Member* find(const Table& t, const std::string& owner, const std::string& mcp,
                              bool gameOwner) {
        const std::string o = slashes(owner);
        auto range = t.equal_range(mcp);
        const Member* any = nullptr;
        for (auto it = range.first; it != range.second; ++it) {
            if (it->second.first == o) return &it->second.second;
            if (!any) any = &it->second.second;
        }
        return gameOwner ? any : nullptr;
    }

    static std::map<std::string, std::string> readCsv(const std::string& path) {
        std::map<std::string, std::string> out;
        std::ifstream f(path);
        std::string line;
        bool header = true;
        while (std::getline(f, line)) {
            if (header) { header = false; continue; }
            const size_t a = line.find(','); if (a == std::string::npos) continue;
            const size_t b = line.find(',', a + 1);
            out[line.substr(0, a)] = line.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
        }
        return out;
    }

    static std::string mcpOf(const std::map<std::string, std::string>& names, const std::string& srg) {
        auto it = names.find(srg);
        return it != names.end() ? it->second : srg;
    }

    bool loadSrg(const std::string& path, const std::map<std::string, std::string>& fn,
                 const std::map<std::string, std::string>& mn) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream ss(line);
            std::string tag; ss >> tag;
            if (tag == "CL:") {
                std::string notch, deobf; ss >> notch >> deobf;
                m_classNotch[deobf] = notch;
            } else if (tag == "FD:") {
                std::string l, r; ss >> l >> r;          // notchOwner/notch  deobfOwner/srg
                const size_t ls = l.rfind('/'), rs = r.rfind('/');
                if (ls == std::string::npos || rs == std::string::npos) continue;
                Member m; m.notch = l.substr(ls + 1); m.srg = r.substr(rs + 1);
                const std::string owner = r.substr(0, rs);
                m_fields.emplace(mcpOf(fn, m.srg), std::make_pair(owner, m));
            } else if (tag == "MD:") {
                std::string l, ld, r, rd; ss >> l >> ld >> r >> rd;
                const size_t ls = l.rfind('/'), rs = r.rfind('/');
                if (ls == std::string::npos || rs == std::string::npos) continue;
                Member m; m.notch = l.substr(ls + 1); m.notchDesc = ld;
                m.srg = r.substr(rs + 1); m.srgDesc = rd;
                const std::string owner = r.substr(0, rs);
                m_methods.emplace(mcpOf(mn, m.srg), std::make_pair(owner, m));
            }
        }
        return true;
    }

    // tsrg v1 only. The descriptors in it are notch-side; the SRG-side descriptor is left
    // empty (the payload discards it).
    bool loadTsrg(const std::string& path, const std::map<std::string, std::string>& fn,
                  const std::map<std::string, std::string>& mn) {
        std::ifstream f(path);
        if (!f) return false;
        std::string line, owner;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::istringstream ss(line);
            if (line[0] != '\t' && line[0] != ' ') {
                std::string notch, deobf; ss >> notch >> deobf;
                m_classNotch[deobf] = notch;
                owner = deobf;
                continue;
            }
            std::vector<std::string> t;
            for (std::string w; ss >> w;) t.push_back(w);
            Member m;
            if (t.size() == 2) {
                m.notch = t[0]; m.srg = t[1];
                m_fields.emplace(mcpOf(fn, m.srg), std::make_pair(owner, m));
            } else if (t.size() == 3) {
                m.notch = t[0]; m.notchDesc = t[1]; m.srg = t[2];
                m_methods.emplace(mcpOf(mn, m.srg), std::make_pair(owner, m));
            }
        }
        return true;
    }

    std::map<std::string, std::string> m_classNotch;   // deobf -> notch
    Table m_fields, m_methods;
};

std::string exeDir() {
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string s(buf);
    const size_t p = s.find_last_of("\\/");
    return p == std::string::npos ? "." : s.substr(0, p);
}

// ---------------------------------------------------------------------------------------
std::atomic<bool> g_established{false};
std::mutex        g_lock;
std::string       g_version, g_account;
Connection*       g_main = nullptr;
int               g_key = 0;

std::string xorLine(std::string s, int key) {
    for (char& c : s) c = static_cast<char>(c ^ static_cast<char>(key & 0xff));
    return s;
}

// The initial push. The original's sender is virtualized; its OUTPUT was captured by playing
// the payload against the original exe (native stand-in game, so the original's own payload
// cannot connect; dumps/original_probe/push_original.txt, two runs, 2026-12-02). Order:
//  1. every entry's settings as the profile JSON walks them -- "global" (-10) first (top-level
//     key "global" < "modules"), then all registry entries that own settings in byte order of
//     their names (AimAssist, AutoClicker, Blink, ..., Hide, Hitboxes, In-Game GUI, ...,
//     Options, ..., Self Destruct, ..., WTap); inside an entry its "sliders" (ints and range
//     halves "<name>"/"<name>max"), then "checks" (bools), then "components" (enums, colours,
//     whitelists; keys "<name>\n"), each group sorted by key;
//  2. 105 macros, 113 search blocks (the profile's own lists),
//  3. 104 friends, 105 macros, 113 search blocks.
// No 101 was observed (the account's profile had no module enabled), so whether and where
// enabled modules are announced is NOT verified; the trailing 101s below are kept so a module
// enabled before injection reaches the payload.
namespace {
using Emit = std::function<void()>;
using Group = std::vector<std::pair<std::string, Emit>>;

void sendGroup(Group& g) {
    std::sort(g.begin(), g.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& e : g) e.second();
}

void pushEntry(Connection* c, Module* m) {
    Group sliders, checks, comps;
    for (auto& sp : m->getSettings()) {
        Setting* p = sp.get();
        if (auto* b = dynamic_cast<BoolSetting*>(p))
            checks.push_back({ b->name, [=] { Sync::boolValue(m, b); } });
        else if (auto* i = dynamic_cast<IntSetting*>(p))
            sliders.push_back({ i->name, [=] { Sync::intValue(m, i); } });
        else if (auto* r = dynamic_cast<RangeSetting*>(p)) {
            // two slider keys, "<name>" (idx, lo) and "<name>max" (idx+500, hi), each sorted
            // on its own; same line format as Sync::rangeValue
            const int rid = r->keyCtx >= 0 ? r->keyCtx : m->getId();
            sliders.push_back({ r->name, [=] {
                c->sendInt(102); c->sendInt(rid); c->sendInt(r->index);
                c->sendInt((int)lroundf(r->lo * 1000.0f)); } });
            sliders.push_back({ r->name + "max", [=] {
                c->sendInt(102); c->sendInt(rid); c->sendInt(r->index + 500);
                c->sendInt((int)lroundf(r->hi * 1000.0f)); } });
        } else if (auto* e = dynamic_cast<EnumSetting*>(p)) {
            if (!e->serveOptions) {
                // GUI Theme is a colour setting in the binary (see Setting.h): pushed as
                // "114 -4 7 0 100 100 100 0" -- hue 0, sat/vib/opacity 1, no rainbow.
                comps.push_back({ e->name + "\n", [=] {
                    c->sendInt(114); c->sendInt(m->getId()); c->sendInt(e->index);
                    c->sendInt(0); c->sendInt(100); c->sendInt(100); c->sendInt(100); c->sendInt(0);
                } });
            } else {
                comps.push_back({ e->name + "\n", [=] { Sync::enumValue(m, e); } });
            }
        } else if (auto* col = dynamic_cast<ColorSetting*>(p))
            comps.push_back({ col->name + "\n", [=] { Sync::color(m, col); } });
        else if (auto* w = dynamic_cast<ItemWhitelistSetting*>(p))
            comps.push_back({ w->name + "\n", [=] { Sync::whitelist(m, w); } });
    }
    sendGroup(sliders);
    sendGroup(checks);
    sendGroup(comps);
}
} // namespace

void pushInitialState(Connection* c) {
    ModuleManager& mm = ModuleManager::get();
    if (Module* g = mm.global()) pushEntry(c, g);
    std::vector<Module*> entries;
    for (auto& m : mm.getModules())  entries.push_back(m.get());
    for (auto& f : mm.getFeatures()) entries.push_back(f.get());
    std::sort(entries.begin(), entries.end(),
              [](Module* a, Module* b) { return a->getName() < b->getName(); });
    for (Module* m : entries) pushEntry(c, m);
    Sync::macros();
    Sync::searchBlocks();
    Sync::friends();
    Sync::macros();
    Sync::searchBlocks();
    // RECON (not observed, UNSURE): announce modules enabled before injection. The captured
    // pushes had no module enabled, so whether / where the original sends 101 here is unknown.
    for (auto& m : mm.getModules()) {
        if (m->getId() <= 0 || !m->isEnabled()) continue;
        c->sendInt(101);
        c->sendInt(m->getId());
        c->sendLine("1");
        c->sendLine("0");                              // not from a key: no reply
    }
}

std::atomic<bool> g_listening{false};

void session(int basePort) {
    MappingTable map;
    auto* main = new Connection();
    if (!main->listen(basePort)) { delete main; return; }
    // The payload connects port+1 and port+2 right after its 21 line (before sending 100),
    // so both must already be listening. port+1 is the overlay/push channel (FUN_140026f50:
    // its requests 1000-1004 and closing 100 are what the payload's push loop FUN_18015d620
    // serves); port+2 is the settings API (FUN_14019b5f0), which the payload's outbound
    // channel DAT_1802e1c48 talks to.
    Bridge::openOverlay(basePort + 1);
    std::thread(SettingsApi::serve, basePort + 2).detach();      // FUN_14019b6d0 (its "already started" guard is moot: session() runs once)
    g_listening = true;

    main->accept();
    if (!main->connected()) return;

    // 1. version check (FUN_180025630)
    int id = main->recvInt();
    if (id == 400) {
        const int verdict = main->recvInt();
        // FUN_140153080 (the exe's handler of this verdict): 200 -> stage 8 (FUN_1400ab540);
        // 202 -> error text "Unsupported forge version.\nUse one of the following
        // supported:\n\n" + each version + "\n" (DAT_14043a690), then "\n"; 201 -> error
        // "Minecraft Forge is required to run" (FUN_1400ab580; FUN_1401945b0 shows it under
        // "Error while loading" while the startup screen is up).
        if (verdict == 200) LoadingScreen::get().setStage(8);
        if (verdict == 202) {
            const int n = main->recvInt();
            std::string list;
            std::string text = "Unsupported forge version.\nUse one of the following supported:\n\n";
            for (int k = 0; k < n; ++k) {
                const std::string v = main->recvLine();
                list += v + " ";
                text += v + "\n";
            }
            text += "\n";
            if (text.size() > 0x7ff) text.resize(0x7ff);   // 0x800 buffer in the binary
            LoadingScreen::get().setError(text.c_str());
            printf("[MainSession] unsupported Forge version; payload supports: %s\n", list.c_str());
        }
        if (verdict == 201) LoadingScreen::get().setError("Minecraft Forge is required to run");
        // FUN_140153080 only stores the verdict and reports it; the reader loop goes on to the
        // next id whatever the verdict (after 201/202 the payload stops, so that read fails ->
        // id 0 -> "unhandled packet 0" below).
        if (verdict != 200) printf("[MainSession] version check failed (%d)\n", verdict);
        id = main->recvInt();
    }
    // 2. 300 -> key. The original's 300 handler FUN_140153010 replies an int held by the
    // reader object (its source is not recovered). Recon choice: a random 10..20 like
    // Sync::friends' key; any value whose low byte is < 0x20 keeps XOR'd printable text free
    // of '\n' and '\0'.
    // An id other than 300 here: the factory's null case (FUN_14017ae60), see the loop below.
    if (id != 300) { printf("unhandled packet %i\n", id); for (;;) Sleep(100); }
    {
        static std::mt19937 rng{ std::random_device{}() };
        g_key = std::uniform_int_distribution<int>(10, 20)(rng);
    }
    main->sendInt(g_key);
    // 3. 500 + version line
    if (main->recvInt() != 500) { main->close(); return; }
    {
        std::lock_guard<std::mutex> lk(g_lock);
        g_version = main->recvLine();
    }
    map.load(exeDir() + "\\mappings\\" + g_version);

    // 4. mapping passes, then 5. 21 + account
    struct Request { int op; std::string owner, name; };
    std::vector<Request> queue;
    for (;;) {
        id = main->recvInt();
        if (id == 42) {
            queue.push_back({id, xorLine(main->recvLine(), g_key), ""});
        } else if (id == 8 || id == 9 || id == 43 || id == 44) {
            Request r{id, xorLine(main->recvLine(), g_key), ""};
            r.name = xorLine(main->recvLine(), g_key);
            queue.push_back(r);
        } else if (id == 200) {
            for (const Request& r : queue) {
                std::string reply;
                switch (r.op) {
                case 42: reply = map.className(r.owner, true); break;
                case 8:  reply = map.field(r.owner, r.name, false); break;
                case 43: reply = map.field(r.owner, r.name, true); break;
                case 9:  reply = map.method(r.owner, r.name, false); break;
                case 44: reply = map.method(r.owner, r.name, true); break;
                }
                main->sendString(xorLine(reply, g_key));
            }
            queue.clear();
        } else if (id == 21) {
            std::lock_guard<std::mutex> lk(g_lock);
            g_account = xorLine(main->recvLine(), g_key);
            break;
        } else {
            // FUN_14017ae60: an id the factory FUN_14017b0d0 does not know parks the reader.
            // RECON: an id the factory does know (100/202/203/300/400/500) arriving out of
            // the payload's order also lands here; the original would dispatch it.
            printf("unhandled packet %i\n", id);
            for (;;) Sleep(100);
        }
    }
    // 6. the payload's 100: it is now in its session loop.
    if (main->recvInt() != 100) { main->close(); return; }
    g_main = main;
    Bridge::setMain(main);
    g_established = true;
    printf("[MainSession] session up: %s, account %s\n", g_version.c_str(), g_account.c_str());
    pushInitialState(main);
}

} // namespace

namespace MainSession {

void start(int basePort) {
    std::thread(session, basePort).detach();
}

// FUN_14019bc80 (main object teardown), bridge part only. Gate: main+0x30 (established).
// The original first does a profile-related request (0x14019bca6..; not analysed, cloud
// request object), FUN_1400bb670 (DAT_1404fceee = 1) and TerminateThread on the session
// reader thread (FUN_14019b4b0(FUN_14019b400())). Then, with a main connection (main+8):
// unless the error flag DAT_1404fceec is set (FUN_1400ab570): FUN_140026fb0 (overlay accept
// + 100), 100 on main, and one blocking recvInt -- the payload's "101" from its unload thread
// FUN_18000a190 after its teardown; then FUN_14017e420 closes main in either case.
void stop() {
    if (!g_established.exchange(false)) return;
    if (g_main) {
        if (!LoadingScreen::get().hasError()) {   // FUN_1400ab570
            Bridge::pingOverlay();                // FUN_140026fb0: accept, 100 -> ends its push loop
            g_main->sendInt(100);                 // ends the payload's session loop (unload)
            g_main->recvInt();                    // waits for the payload's final "101"
        }
        g_main->close();                          // FUN_14017e420
    }
    Bridge::setMain(nullptr);
}

bool established() { return g_established; }

bool waitListening(DWORD timeoutMs) {
    const ULONGLONG end = GetTickCount64() + timeoutMs;
    while (!g_listening) {
        if (GetTickCount64() >= end) return false;
        Sleep(20);
    }
    return true;
}
std::string gameVersion() { std::lock_guard<std::mutex> lk(g_lock); return g_version; }
std::string accountName() { std::lock_guard<std::mutex> lk(g_lock); return g_account; }

} // namespace MainSession
