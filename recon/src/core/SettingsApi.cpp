#include "Bridge.h"
#include "SettingsApi.h"
#include "ModuleManager.h"
#include "Friends.h"
#include "Profiles.h"
#include "Config.h"
#include "SearchBlocks.h"
#include "Sync.h"
#include "../modules/misc/Macros.h"
#include <windows.h>
#include <algorithm>
#include <cmath>

void keyNameMacro(int key, char* out);   // FUN_1400ac8c0 (gui/GUI.cpp)

namespace {

// ---- lookups --------------------------------------------------------------------------
// FUN_1400b9890: module whose +8 equals the id.
Module* moduleById(int id) {
    for (auto& m : ModuleManager::get().getModules())
        if (m->getId() == id) return m.get();
    return ModuleManager::get().featureById(id);   // pages/features (-9..0, 9)
}

// The binary keeps one list per setting kind on the module, each searched by idx (+0x210):
//   +0x4c8 bool (FUN_140153290), +0x4b0 int/float (FUN_1400b8030),
//   +0x490 enum/colour (FUN_140153760), +0x4e0 whitelist (FUN_140153b10).
template <typename... T>
Setting* findIn(Module* m, int idx) {
    if (!m) return nullptr;
    for (auto& s : m->getSettings())
        if (s->index == idx && (... || (dynamic_cast<T*>(s.get()) != nullptr))) return s.get();
    return nullptr;
}

// Setting +0x10c: the config key built by the setting base ctor, sprintf("%s%i%i", name, ctx, idx).
std::string configKey(const Module* m, const Setting* s) {
    char buf[0x100];
    sprintf_s(buf, "%s%i%i", s->name.c_str(), s->keyCtx >= 0 ? s->keyCtx : m->getId(), s->index);
    return buf;
}

// A range (FUN_140164850) owns two int settings built by FUN_140180ba0: "<name>" at idx and
// "<name>max" at idx+500. Both carry the float flag; their value is the bound x1000; min/max
// are the ctor's raw ints (hundredths when the range's float flag is set). Ground truth from
// the original exe's settings API (dumps/original_probe, 2026-12-02): e.g. Reach ->
// "Reach","Reach30",300,600,1,3100 and "Reachmax","Reachmax3500",300,600,1,3200.
RangeSetting* rangeHalf(Module* m, int idx, bool& hi) {
    if (!m) return nullptr;
    for (auto& s : m->getSettings()) {
        auto* r = dynamic_cast<RangeSetting*>(s.get());
        if (!r) continue;
        if (r->index == idx)       { hi = false; return r; }
        if (r->index + 500 == idx) { hi = true;  return r; }
    }
    return nullptr;
}

// ---- handlers (slot 0 of each handler object) -----------------------------------------

// 1 — FUN_140154870: setEnabled(id, v) → module vtable+0x38(v != 0, 0)
void setEnabled(Connection* c) {
    int id = c->recvInt();
    int v  = c->recvInt();
    if (Module* m = moduleById(id)) m->queueToggle(v != 0, false);
}

// 2 — FUN_140153e70: module name (+0x16). The binary passes NULL when the id is unknown.
void moduleName(Connection* c) {
    Module* m = moduleById(c->recvInt());
    c->sendLine(m ? m->getName().c_str() : "");
}

// 3 — FUN_140153d70: module +0x234 = the module key sprintf("%s%i", name, id). The original
// answers "AutoClicker1", "In-Game GUI-8", "Options-4" (settings-API probe, 2026-12-02).
void moduleDescription(Connection* c) {
    Module* m = moduleById(c->recvInt());
    c->sendLine(m ? m->moduleKey().c_str() : "");
}

// 4 — FUN_140153320: bool setting → name, key, value. Missing setting: "-", "-", 0.
void getBool(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    auto* b = static_cast<BoolSetting*>(findIn<BoolSetting>(m, idx));
    if (!b) {
        c->sendLine("-");                     // DAT_14043a754
        c->sendLine("-");                     // DAT_14043a744
        c->sendInt(0);
        return;
    }
    c->sendString(b->name);
    c->sendString(configKey(m, b));
    c->sendInt(b->value ? 1 : 0);             // FUN_14001c410
}

// 5 — FUN_140154170: int setting → name, key, min (+0x230), max (+0x234), float flag
// (+0x25a), value (vtable+0x38; floats in hundredths). The binary does not null-check.
void getInt(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    Setting* s = findIn<IntSetting, FloatSetting>(m, idx);
    if (!s) {
        bool hi = false;
        RangeSetting* r = rangeHalf(m, idx, hi);
        if (!r) return;
        const std::string nm = hi ? r->name + "max" : r->name;
        char key[0x100];
        sprintf_s(key, "%s%i%i", nm.c_str(), r->keyCtx >= 0 ? r->keyCtx : m->getId(), idx);
        const float k = r->hundredths ? 100.0f : 1.0f;
        c->sendString(nm);
        c->sendString(key);
        c->sendInt((int)lroundf(r->absMin * k));
        c->sendInt((int)lroundf(r->absMax * k));
        c->sendInt(1);
        c->sendInt((int)lroundf((hi ? r->hi : r->lo) * 1000.0f));
        return;
    }
    c->sendString(s->name);
    c->sendString(configKey(m, s));
    if (auto* i = dynamic_cast<IntSetting*>(s)) {
        c->sendInt(i->min);
        c->sendInt(i->max);
        c->sendInt(i->floatFlag ? 1 : 0);
        c->sendInt(i->value);
    } else {
        auto* f = static_cast<FloatSetting*>(s);
        c->sendInt((int)(f->min * 100.0f));
        c->sendInt((int)(f->max * 100.0f));
        c->sendInt(1);
        c->sendInt((int)(f->value * 100.0f));
    }
}

// 6 — FUN_140154900: set bool through FUN_14001c430 (virtualized; it also syncs).
void setBool(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt(), v = c->recvInt();
    // The original echoes the write to the payload: "103 ctx idx v" (incl. -8's idx -1).
    if (Module* m = moduleById(id))
        if (auto* b = static_cast<BoolSetting*>(findIn<BoolSetting>(m, idx))) {
            b->value = v != 0;
            Sync::boolValue(m, b);
        }
}

// 7 — FUN_140154f70 → vtable+0x40 = FUN_140180eb0(v, 1): only a lower-bound check; floats
// take v/100; the "1" requests the (virtualized) sync FUN_140180f30.
void setInt(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt(), v = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    Setting* s = findIn<IntSetting, FloatSetting>(m, idx);
    if (!s) {
        // range halves: written in the same x1000 scale they are read in (original: write
        // 3150 to Reach lo reads back 3150)
        // and echoed for that half only ("102 3 0 3110" after writing 3110 to Reach lo)
        bool hi = false;
        if (RangeSetting* r = rangeHalf(m, idx, hi)) {
            float& b = hi ? r->hi : r->lo;
            // the halves are int settings: setter 0x140180eb0 stores only if the raw +0x230
            // minimum (the getInt "min" above) <= v, and echoes either way
            const int minRaw = (int)lroundf(r->absMin * (r->hundredths ? 100.0f : 1.0f));
            if (minRaw <= v) b = (float)v / 1000.0f;
            if (Connection* mc = Bridge::main()) {
                mc->sendInt(102); mc->sendInt(r->keyCtx >= 0 ? r->keyCtx : m->getId());
                mc->sendInt(idx); mc->sendInt((int)lroundf(b * 1000.0f));
            }
        }
        return;
    }
    if (auto* i = dynamic_cast<IntSetting*>(s)) {
        // echoed like bools: "102 ctx idx value" (original, 2026-12-02)
        if (i->min <= v) i->value = v;
        Sync::intValue(m, i);
    } else if (auto* f = dynamic_cast<FloatSetting*>(s)) {
        if ((int)(f->min * 100.0f) <= v) f->value = (float)v / 100.0f;
    }
}

// 8 — FUN_140153c50: macro by id → bind name, then its keys id"d", id"dc", id"dd"
// (+0x10, +0x210, +0x110, written by FUN_1400ac450).
void getMacro(Connection* c) {
    std::string id = c->recvLine();
    for (auto& mc : Macros::get().list()) {                      // FUN_1400af850: find-by-id (strcmp)
        if (mc->id != id) continue;
        char name[0x100];
        keyNameMacro(mc->key, name);
        c->sendLine(name);
        c->sendString(id + "d");
        c->sendString(id + "dc");
        c->sendString(id + "dd");
        return;
    }
}

// 9 — FUN_140152db0: add macro (id, item, bind) via FUN_1400ac450 (delay 50, dcdelay 50).
void addMacro(Connection* c) {
    std::string id   = c->recvLine();
    std::string item = c->recvLine();
    int bind = c->recvInt();
    auto mc = std::make_unique<Macro>();
    mc->id      = id;
    mc->item    = item;
    mc->delay   = 0x32;
    mc->dcDelay = 0x32;
    mc->key     = bind;
    {
        std::lock_guard<std::mutex> lk(Macros::get().listLock);
        Macros::get().list().push_back(std::move(mc));
    }
}

// 10 — FUN_140154720: remove macro by id (FUN_1400af900).
void removeMacro(Connection* c) {
    std::string id = c->recvLine();
    for (auto& mc : Macros::get().list())
        if (mc->id == id) { Macros::get().remove(mc.get()); return; }
}

// 11 — FUN_140154cb0: update macro (id, delay, dc, dcdelay).
void updateMacro(Connection* c) {
    std::string id = c->recvLine();
    int delay = c->recvInt(), dc = c->recvInt(), dcDelay = c->recvInt();
    for (auto& mc : Macros::get().list()) {
        if (mc->id != id) continue;
        mc->delay       = delay;
        mc->doubleClick = dc != 0;
        mc->dcDelay     = dcDelay;
        return;
    }
}

// 12 — FUN_140153ef0: search block by id → name, block id, hue/sat/val (*100).
void getSearchBlock(Connection* c) {
    SearchBlock* b = SearchBlocks::get().find(c->recvLine());
    if (!b) return;
    c->sendString(b->name);
    c->sendInt(b->blockId);
    c->sendInt((int)(b->hue * 100.0f));
    c->sendInt((int)(b->sat * 100.0f));
    c->sendInt((int)(b->val * 100.0f));
}

// 13 — FUN_140154d90: set search block colour (id, h, s, v in hundredths) → RGB.
void setSearchBlockColor(Connection* c) {
    std::string id = c->recvLine();
    float h = (float)c->recvInt() / 100.0f;
    float s = (float)c->recvInt() / 100.0f;
    float v = (float)c->recvInt() / 100.0f;
    if (SearchBlock* b = SearchBlocks::get().find(id)) {
        b->hue = h; b->sat = s; b->val = v;
        SearchBlocks::hsvToRgb(h, s, v, b->r, b->g, b->b);
    }
}

// 14 — FUN_140154790
void removeSearchBlock(Connection* c) {
    std::string id = c->recvLine();
    if (SearchBlocks::get().find(id)) SearchBlocks::get().remove(id);
}

// 15 — FUN_140152ee0: add search block (id, name) → FUN_14016f340(obj, name, id).
void addSearchBlock(Connection* c) {
    std::string id   = c->recvLine();
    std::string name = c->recvLine();
    SearchBlocks::get().add(name, id);
}

// 16 / 17 — FUN_140152d40 (FUN_14002d550 at 0x140152da6) / FUN_1401546b0 (FUN_14002d8f0 at
// 0x140154716, r8 = 0): friends; the trailing 0 = no resync (no 104).
void addFriend(Connection* c)    { Friends::get().add(c->recvLine(), false); }
void removeFriend(Connection* c) { Friends::get().remove(c->recvLine(), false); }

// 20 — FUN_140154040: the current profile's "guisettings" (FUN_140167750) as a blob, or
// " " (length 1) when there is no current profile.
void profileGuiSettings(Connection* c) {
    if (!Profiles::get().current()) {
        c->sendBlob(" ", 1);
        return;
    }
    // FUN_140167750: the profile JSON's "guisettings", or "" (DAT_140425066/67/71) when the
    // JSON is null / not an object / lacks it; sent with its strlen.
    Profile* p = Profiles::get().current();
    const std::string s = p->hasGuiSettings ? std::string(p->guiSettings.c_str()) : std::string();
    c->sendBlob(s.c_str(), (int)s.size());
}

// 21 — FUN_140153ba0: whitelist text (+0x350).
void getWhitelist(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    // The original replies with the setting's name ("Item whitelist", "Blacklisted items";
    // settings-API probe, 2026-12-02).
    if (auto* w = static_cast<ItemWhitelistSetting*>(findIn<ItemWhitelistSetting>(m, idx)))
        c->sendString(w->name);
}

// 22 — FUN_140154b90: (id, idx, enabled, count, items...) — clear, then add each item
// without the per-item sync (FUN_140029670(.., 0)); duplicates are skipped.
void setWhitelist(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    auto* w = static_cast<ItemWhitelistSetting*>(findIn<ItemWhitelistSetting>(m, idx));
    int enabled = c->recvInt();
    int count   = c->recvInt();
    if (w) { w->enabled = enabled != 0; w->items.clear(); }
    for (int i = 0; i < count; ++i) {
        std::string it = c->recvLine();
        if (w && std::find(w->items.begin(), w->items.end(), it) == w->items.end())
            w->items.push_back(it);
    }
}

// 23 — FUN_140153980: enum → name, key, selected (+0x26c), count (+0x268), options (+0x260).
void getEnum(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    auto* e = dynamic_cast<EnumSetting*>(findIn<EnumSetting, ColorSetting>(m, idx));
    if (!e) return;
    c->sendString(e->name);
    c->sendString(configKey(m, e));
    if (!e->serveOptions) { c->sendInt(0); c->sendInt(0); return; }   // GUI Theme, see Setting.h
    c->sendInt(e->value);
    c->sendInt((int)e->options.size());
    for (const std::string& o : e->options) c->sendString(o);
}

// 24 — FUN_140154af0 → FUN_1400228b0: set the selected option (no range check, no sync).
void setEnum(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt(), v = c->recvInt();
    if (Module* m = moduleById(id))
        if (auto* e = dynamic_cast<EnumSetting*>(findIn<EnumSetting, ColorSetting>(m, idx)))
            e->value = v;
}

// 25 — FUN_140153df0: module category (+0x4a8; the filter at 0x140177fbc compares it with the
// selected tab), 0 for an unknown id. The payload stores the reply at module +0x214 and its
// in-game GUI uses it as the window index (Combat / Render / Utility).
void moduleCategory(Connection* c) {
    Module* m = moduleById(c->recvInt());
    c->sendInt(m ? m->binaryCategory() : 0);
}

// 26 — FUN_1401537f0: colour → name, key, hue (+0x230), saturation (+0x234), vibrance (+0x238), *100.
void getColor(Connection* c) {
    int id = c->recvInt(), idx = c->recvInt();
    Module* m = moduleById(id);
    if (!m) return;
    auto* col = dynamic_cast<ColorSetting*>(findIn<EnumSetting, ColorSetting>(m, idx));
    if (!col) return;
    c->sendString(col->name);
    c->sendString(configKey(m, col));
    c->sendInt((int)(col->hue * 100.0f));
    c->sendInt((int)(col->sat * 100.0f));
    c->sendInt((int)(col->vib * 100.0f));
}

// 27 — FUN_1401549b0: reads four ints and does nothing with them.
// FAITHFUL ORIGINAL BUG (do not "fix" by reading 5): the payload's sender FUN_180164350 sends
// FIVE values after the id (module, idx, h*100, s*100, v*100). The unread v*100 is then taken by
// the loop FUN_14017bae0 as the next request id: 0 ends the API loop, 100 (no handler) parks it
// in Sleep(100) forever, after which in-game actions waiting on port+2 replies hang.
void setColorStub(Connection* c) {
    for (int i = 0; i < 4; ++i) c->recvInt();
}

using Handler = void (*)(Connection*);

// FUN_14017bbc0
Handler handlerFor(int id) {
    switch (id) {
    case 1:  return setEnabled;
    case 2:  return moduleName;
    case 3:  return moduleDescription;
    case 4:  return getBool;
    case 5:  return getInt;
    case 6:  return setBool;
    case 7:  return setInt;
    case 8:  return getMacro;
    case 9:  return addMacro;
    case 10: return removeMacro;
    case 11: return updateMacro;
    case 12: return getSearchBlock;
    case 13: return setSearchBlockColor;
    case 14: return removeSearchBlock;
    case 15: return addSearchBlock;
    case 16: return addFriend;
    case 17: return removeFriend;
    case 20: return profileGuiSettings;
    case 21: return getWhitelist;
    case 22: return setWhitelist;
    case 23: return getEnum;
    case 24: return setEnum;
    case 25: return moduleCategory;
    case 26: return getColor;
    case 27: return setColorStub;
    default: return nullptr;   // 18, 19 and anything above 27
    }
}

} // namespace

namespace SettingsApi {

bool dispatch(int id, Connection* c) {
    Handler h = handlerFor(id);
    if (!h) return false;
    h(c);
    return true;
}

// FUN_14017bae0
void loop(Connection* c) {
    bool running = true;                  // +0x18 (FUN_14017ba80 sets it)
    while (running) {
        int id = c->recvInt();
        if (id == 0) break;
        if (!dispatch(id, c))
            for (;;) Sleep(100);          // the binary parks the thread on an unknown id
    }
}

// FUN_14019b5f0
void serve(int port) {
    Connection c;
    if (!c.listen(port)) return;
    c.accept();
    loop(&c);
    c.close();
}

} // namespace SettingsApi
