#include "Config.h"
#include "Module.h"
#include "ModuleManager.h"
#include "Setting.h"
#include "../gui/GUI.h"
#include "../modules/misc/Macros.h"
#include "../modules/misc/Search.h"
#include "Profiles.h"
#include "SearchBlocks.h"
#include "Sync.h"
#include "../render/OverlayFeeds.h"
#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <chrono>
#include <sstream>
#include <iomanip>
#include <cstdio>

Config& Config::get() {
    static Config instance;
    return instance;
}

// --------------------------------------------------------------------------
// Path: the current profile's file
// --------------------------------------------------------------------------
std::string Config::getPath() {
    // The current profile's file (see Profiles.h; local storage location UNVERIFIED). The
    // original has no profile-less settings file (FUN_1401665b0 always writes into a profile
    // object); the former %APPDATA%\Vape\guisettings fallback is gone (save() creates the
    // "default" profile first, like FUN_140165780).
    if (Profiles::get().current()) return Profiles::get().pathOf(Profiles::get().current());
    return {};
}

// --------------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------------
std::string Config::escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if      (c == '"')  out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if ((unsigned char)c < 0x20) {        // nlohmann: other control chars as \u00XX
            char buf[8]; snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c); out += buf;
        }
        else                out += c;
    }
    return out;
}

std::string Config::jsonString(const std::string& s) {
    return "\"" + escapeJson(s) + "\"";
}

std::string Config::jsonBool(bool v) { return v ? "true" : "false"; }

std::string Config::jsonInt(int v) {
    return std::to_string(v);
}

// FUN_14001fb80 builds a json number_float (double) from a float; nlohmann dumps it
// round-trip. "%.9g" is the shortest precision that round-trips every float (was 4 fixed
// decimals, which changed colour h/s/v/o and search r/g/b on reload).
std::string Config::jsonFloat(float v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.9g", (double)v);
    return buf;
}

// "{k1: v1, k2: v2, ...}" from a key-sorted map (nlohmann object_t is a std::map).
static std::string jsonObject(const std::map<std::string, std::string>& m) {
    std::string out = "{";
    for (auto& kv : m) {
        if (out.size() > 1) out += ", ";
        out += Config::jsonString(kv.first) + ": " + kv.second;
    }
    return out + "}";
}

bool Config::readFile(const std::string& path, std::string& out) {
    std::ifstream f(path);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool Config::writeFile(const std::string& path, const std::string& data) {
    std::ofstream f(path);
    if (!f) return false;
    f << data;
    return true;
}

// --------------------------------------------------------------------------
// Minimal JSON value extractors (flat-key only, sufficient for our schema)
// --------------------------------------------------------------------------
static std::string findValue(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\":";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos += needle.size();
    while (pos < json.size() && json[pos] == ' ') ++pos;
    return json.substr(pos);
}

// The balanced {...} value of "key" in `json` ("" when absent or not an object).
static std::string objectAt(const std::string& json, const std::string& key) {
    std::string v = findValue(json, key);
    size_t i = v.find_first_not_of(" \t\r\n");
    if (i == std::string::npos || v[i] != '{') return {};
    int depth = 0;
    bool str = false;
    for (size_t k = i; k < v.size(); ++k) {
        char ch = v[k];
        if (str) { if (ch == '\\') ++k; else if (ch == '"') str = false; continue; }
        if (ch == '"') str = true;
        else if (ch == '{') ++depth;
        else if (ch == '}' && --depth == 0) return v.substr(i, k - i + 1);
    }
    return {};
}

bool Config::jsonGetBool(const std::string& json, const std::string& key, bool& out) {
    std::string v = findValue(json, key);
    if (v.empty()) return false;
    if (v[0] == 't') { out = true;  return true; }
    if (v[0] == 'f') { out = false; return true; }
    return false;
}

bool Config::jsonGetInt(const std::string& json, const std::string& key, int& out) {
    std::string v = findValue(json, key);
    if (v.empty() || v[0] == '"') return false;
    char* end = nullptr;
    long n = strtol(v.c_str(), &end, 10);
    if (end == v.c_str()) return false;       // not a number (e.g. an older array/object value)
    out = (int)n;
    return true;
}

bool Config::jsonGetFloat(const std::string& json, const std::string& key, float& out) {
    std::string v = findValue(json, key);
    if (v.empty() || v[0] == '"') return false;
    char* end = nullptr;
    float f = strtof(v.c_str(), &end);
    if (end == v.c_str()) return false;
    out = f;
    return true;
}

// Decodes the JSON string value -- escapes \" \\ \/ \b \f \n \r \t and \u+4 hex (as UTF-8),
// as nlohmann does. The former version stopped at the first quote and kept escapes raw.
bool Config::jsonGetString(const std::string& json, const std::string& key, std::string& out) {
    std::string v = findValue(json, key);
    if (v.empty() || v[0] != '"') return false;
    std::string r;
    for (size_t i = 1; i < v.size(); ++i) {
        char c = v[i];
        if (c == '"') { out = r; return true; }
        if (c != '\\') { r += c; continue; }
        if (++i >= v.size()) break;
        switch (v[i]) {
        case 'n': r += '\n'; break;
        case 'r': r += '\r'; break;
        case 't': r += '\t'; break;
        case 'b': r += '\b'; break;
        case 'f': r += '\f'; break;
        case 'u': {
            if (i + 4 >= v.size()) return false;
            unsigned cp = (unsigned)strtoul(v.substr(i + 1, 4).c_str(), nullptr, 16);
            i += 4;
            if (cp < 0x80) r += (char)cp;
            else if (cp < 0x800) { r += (char)(0xc0 | (cp >> 6)); r += (char)(0x80 | (cp & 0x3f)); }
            else { r += (char)(0xe0 | (cp >> 12)); r += (char)(0x80 | ((cp >> 6) & 0x3f)); r += (char)(0x80 | (cp & 0x3f)); }
            break;
        }
        default: r += v[i]; break;   // quote, backslash, slash
        }
    }
    return false;
}

// --------------------------------------------------------------------------
// Save
// --------------------------------------------------------------------------
void Config::save() {
    // FUN_140165780 (the only path that saves outside a profile click / profile creation):
    // with no current profile it first creates "default" (FUN_140166090, ctor flag +0x20 = 1),
    // adds it (FUN_140158820), makes it current (FUN_140158f20), then saves the current one.
    if (!Profiles::get().current()) Profiles::get().addDefault();
    std::string path = getPath();
    if (path.empty()) return;

    std::map<std::string, std::string> root;

    // "modules" (FUN_1400b9ba0): { <entry name>: entry vtable[0], ..., "favorites": [names] }.
    // Module save FUN_1400b2790: "bind" (+0x348), "bind_on_hold" (+0x21a), "sliders" {name:
    // vtable+0x38 value = FUN_140180e70: int +0x264, or (int)(float +0x260 * 100.0f) when the
    // +0x25a flag is set -- a range contributes its inner "<name>" and "<name>max" ints},
    // "checks" {name: +0x248 (FUN_14001c410)}, "components" {"<name><parent>\n": setting
    // vtable+0x10 JSON for every setting whose save is non-null}. The enabled state is not
    // part of the profile.
    std::map<std::string, std::string> modules;
    for (auto& mod : ModuleManager::get().getModules())
        modules[mod->getName()] = moduleJson(mod.get());
    // FUN_1400b9ba0 saves EVERY registry entry by name with its vtable[0]. vtable[0] is the
    // base save FUN_1400b2790 (and vtable[1] the base load FUN_1400b2ed0) for all ten
    // non-module entries: Home 0x140446e08, Profiles 0x140446868, Options 0x140446e78,
    // Friends 0x140442ff8, Macros 0x140443240, Sync settings 0x140447528, Hide 0x140446d00,
    // In-Game GUI 0x140446d70, Self Destruct 0x140447438, Search Blocks 0x140446c58 (the entry
    // half of FUN_14016c8c0's object, +0x230). Their binds (+0x348), bools and the GUI Theme
    // component {"index": ...} (FUN_140034190) go in here.
    for (auto& f : ModuleManager::get().getFeatures())
        modules[f->getName()] = moduleJson(f.get());
    {
        // manager list +0x18, names +0x16 (FUN_1400244a0), in list order (a json array)
        std::string favs;
        for (Module* m : GUI::get().favorites()) favs += (favs.empty() ? "" : ", ") + jsonString(m->getName());
        modules["favorites"] = "[" + favs + "]";
    }
    root["modules"] = jsonObject(modules);
    saveRest(root);

    std::string out = "{\n";
    for (auto& kv : root) {
        if (out.size() > 2) out += ",\n";
        out += "  " + jsonString(kv.first) + ": " + kv.second;
    }
    out += "\n}\n";
    writeFile(path, out);
    saveAccount();
}

// GUI Theme (FUN_1400333f0, a colour-type setting, vtable 0x140443120) keeps the INTERNAL
// theme index at +0x64c (Cherry, Fire, Gold, Mint, Cobalt, Amethyst, Watermelon; colour table
// DAT_1404e8a50); the recon's EnumSetting holds the dropdown's display index.
static const int kThemeDisplayToInternal[7] = { 0, 4, 3, 2, 1, 6, 5 };
static int themeInternal(int display) { return (display >= 0 && display < 7) ? kThemeDisplayToInternal[display] : 4; }
static int themeDisplay(int internal) {
    for (int d = 0; d < 7; ++d) if (kThemeDisplayToInternal[d] == internal) return d;
    return 1;
}

// FUN_1400b2790: the base registry-entry save (module vtable[0]) as one JSON object.
std::string Config::moduleJson(Module* mod) {
    {
        // std::map: key-sorted like the nlohmann objects; a repeated key keeps the last value
        // written (operator[] + assignment).
        std::map<std::string, std::string> sliders, checks, comps;
        auto add = [](std::map<std::string, std::string>& dst, const std::string& k, const std::string& v) {
            dst[k] = v;
        };
        for (auto& sptr : mod->getSettings()) {
            Setting* st = sptr.get();
            // "%s%s\n": name (+0xc) + the +0x228 parent's name, "" (DAT_140424f22) without one
            // (FUN_1400b2790 components loop). +0x228 is written by setChild FUN_14001c090, by
            // the enum-option link FUN_140022c10 (calls FUN_14001c090) and by the group ctor
            // FUN_140025dc0. TTD: "Players ColorPlayers\n", "Target priorityTargeting options".
            const Setting* par = st->parentSetting ? st->parentSetting : st->parentEnum;
            const std::string ckey = st->name + (par ? par->name : std::string()) + "\n";
            if (auto* b = dynamic_cast<BoolSetting*>(st))
                add(checks, st->name, jsonBool(b->value));
            else if (auto* fs = dynamic_cast<FloatSetting*>(st))
                add(sliders, st->name, jsonInt((int)(fs->value * 100.0f)));
            else if (auto* i = dynamic_cast<IntSetting*>(st))
                add(sliders, st->name, jsonInt(i->value));
            else if (auto* r = dynamic_cast<RangeSetting*>(st)) {
                // The range's inner settings (FUN_1401647c0, vtable 0x140446910) have their own
                // +0x38 = FUN_140165470: (int)(float +0x260 * 1000.0f) (MULSS / CVTTSS2SI),
                // hundredths flag or not (+0x260 holds the real value, e.g. 3.1 or 8.0).
                // Was lo*100 (hundredths) / lo*1 (others).
                add(sliders, st->name, jsonInt((int)(r->lo * 1000.0f)));
                add(sliders, st->name + "max", jsonInt((int)(r->hi * 1000.0f)));
            } else if (st == ModuleManager::get().optTheme)          // FUN_140034190
                add(comps, ckey, "{\"index\": " + jsonInt(themeInternal(ModuleManager::get().optTheme->value)) + "}");
            else if (auto* e = dynamic_cast<EnumSetting*>(st))        // FUN_140022900
                add(comps, ckey, "{\"selected\": " + jsonString(e->options[e->value]) + "}");
            else if (auto* c = dynamic_cast<ColorSetting*>(st))       // FUN_14001ed90
                add(comps, ckey, "{\"h\": " + jsonFloat(c->hue) + ", \"o\": " + jsonFloat(c->alpha) +
                                 ", \"rainbow\": " + jsonBool(c->rainbow) + ", \"s\": " +
                                 jsonFloat(c->sat) + ", \"v\": " + jsonFloat(c->vib) + "}");
            else if (auto* w = dynamic_cast<ItemWhitelistSetting*>(st)) {   // FUN_140029980
                std::string arr;
                for (auto& item : w->items) arr += (arr.empty() ? "" : ", ") + jsonString(item);
                add(comps, ckey, "{\"enabled\": " + jsonBool(w->enabled) + ", \"strings\": [" + arr + "]}");
            }
        }
        return "{\"bind\": " + jsonInt(mod->getKeybind())
             + ", \"bind_on_hold\": " + jsonBool(mod->holdMode)
             + ", \"checks\": " + jsonObject(checks) + ", \"components\": " + jsonObject(comps)
             + ", \"sliders\": " + jsonObject(sliders) + "}";
    }
}

void Config::saveRest(std::map<std::string, std::string>& root) {
    // Root keys written by FUN_1401665b0: "macros", "search", "modules", "tgx", "tgy",
    // "guisettings" (an opaque string carried on the profile object, +0x28) and
    // "original_uuid". The Options-page binds, GUI Theme and the other GUI-settings feature
    // values are, in the binary, entries of "modules" (FUN_1400b9ba0 saves every registry entry
    // by name). Self Destruct / In-Game GUI / Options / Hide are now written there (see save());
    // the former root stand-ins "bindgui", "bindhide", "bindclose", "guitheme" and "gui" are no
    // longer written (load still reads them from older files, before the entries).
    // "tgx" / "tgy": FUN_140027b00 / FUN_140027b10 = DAT_1404fcef0 +0x18 / +0x1c (ints).
    root["tgx"] = jsonInt((int)GUI::get().m_textGuiX);
    root["tgy"] = jsonInt((int)GUI::get().m_textGuiY);

    // "guisettings": the opaque string at profile+0x28, written only when set. +0x28 is
    // filled by FUN_140167880 from the payload's message-110 reply (Sync settings,
    // FUN_1401815d0) and by the load FUN_140166eb0; request 20 serves it (FUN_140167750).
    // (The recon's former "gui" stand-in is no longer written; see load.)
    if (Profile* cp = Profiles::get().current())
        if (cp->hasGuiSettings) root["guisettings"] = jsonString(cp->guiSettings);

    // "macros" (FUN_1401665b0, Macros entry +0x4f8): { "<id>" (+0): { "bind" (+0x310), "dc"
    // (+0x318), "dcdelay" (+0x314), "delay" (FUN_1400ac860), "item" (+8) } }
    {
        std::map<std::string, std::string> macros;
        for (auto& m : Macros::get().list())
            macros[m->id] = jsonObject({ { "bind", jsonInt(m->key) }, { "dc", jsonBool(m->doubleClick) },
                                         { "dcdelay", jsonInt(m->dcDelay) }, { "delay", jsonInt(m->delay) },
                                         { "item", jsonString(m->item) } });
        root["macros"] = jsonObject(macros);
    }

    // "original_uuid": FUN_1401665b0 copies it from the profile's previous JSON when present.
    // Only a downloaded public profile carries one (not reconstructed), so it never occurs here.

    // FUN_140166ce0 (profile metadata): "is_public" (+0x68), "uuid" (FUN_1401678b0: +0x48,
    // generated by FUN_140165fe0 when empty), "name" (the profile name), "updated" (+0x70 =
    // FUN_14018f4f0: _Xtime_get_ticks / 10000 = ms since 1970, json number).
    if (Profile* cp = Profiles::get().current()) {
        if (cp->uuid.empty()) cp->uuid = newProfileUuid();
        cp->updated = static_cast<unsigned long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        root["is_public"] = jsonBool(cp->isPublic);
        root["uuid"]      = jsonString(cp->uuid);
        root["name"]      = jsonString(cp->name);
        root["updated"]   = std::to_string(cp->updated);
    }

    // "search": the Search Blocks feature's vtable+0x10 (FUN_14016ec10):
    //   { "<id>": { "b": +0x28*255, "block": name (+8), "enabled": +0x10, "g": +0x24*255,
    //               "r": +0x20*255 } }  (MULSS by 255.0f, stored as a json float)
    {
        std::map<std::string, std::string> search;
        for (auto& b : SearchBlocks::get().list())
            search[b->id] = jsonObject({ { "b", jsonFloat(b->b * 255.0f) }, { "block", jsonString(b->name) },
                                         { "enabled", jsonBool(b->enabled) }, { "g", jsonFloat(b->g * 255.0f) },
                                         { "r", jsonFloat(b->r * 255.0f) } });
        root["search"] = jsonObject(search);
    }
}

// --------------------------------------------------------------------------
// Account-level document (stand-in)
// --------------------------------------------------------------------------
// FUN_1401582f0 (called only from FUN_140165780, which sends it to the server as message
// 0x32; its callers are FUN_140162d30 and FUN_1401815d0) builds the ACCOUNT document
// {"selecteduuid", "profiles", "friends", "otherdata": {"global_options": <global>.vtable[0]}}.
// The "global" entry (FUN_140032170, vtable 0x1404430b0) saves with FUN_140032370 and loads
// with FUN_140032530; FUN_140158850 (account document received, 0x33/0x34) feeds
// otherdata.global_options to vtable[1]. So "enabled_states" is account-level, not part of a
// profile. The account document lives on the server (cloud sync is not reconstructed); the
// recon keeps only {"otherdata": {"global_options": ...}, "selecteduuid": ...} in a local
// stand-in file, %APPDATA%\Vape\account (location UNVERIFIED, like the profile files).
// "profiles" and "friends" are not written (server-side / not reconstructed).
// RECON: 0x140165780 -- the recon writes the stand-in whenever it saves the current profile;
// the original sends the account document from its two callers only: the sync thread
// FUN_140162d30 (3 s after a Public/Private toggle, DAT_1404fdc79) and the "Sync settings"
// action FUN_1401815d0 (60 s cooldown). Nothing else saves a profile: FUN_1401665b0's only
// other callers are the profile click (FUN_140162320) and the profile ctor FUN_1401660f0.
std::string Config::accountPath() {
    char appdata[MAX_PATH] = {};
    if (!GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH)) return {};
    std::string dir = std::string(appdata) + "\\Vape";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\account";
}

// FUN_140032370: base save FUN_1400b2790 of the global entry, then "enabled_states" = the
// names (+0x16) of the manager's enabled list (manager+0x30) in list order. No gate on
// "Save module states".
std::string Config::globalOptionsJson() {
    ModuleManager& mm = ModuleManager::get();
    std::string obj = moduleJson(mm.global());
    std::string names;
    for (Module* m : mm.enabledList())
        names += (names.empty() ? "" : ", ") + jsonString(m->getName());
    obj.pop_back();                                   // reopen the object for the extra key
    obj += ", \"enabled_states\": [" + names + "]}";
    return obj;
}

// FUN_1401582f0 also writes "selecteduuid" = the current profile's uuid (FUN_1401678b0) when
// there is a current profile; FUN_140158850 makes the profile with that uuid current. The
// stand-in keeps it so the selected profile survives a restart (see Profiles::init).
void Config::saveAccount() {
    const std::string path = accountPath();
    if (path.empty()) return;
    std::string doc = "{\n  \"otherdata\": {\"global_options\": " + globalOptionsJson() + "}";
    if (Profile* cp = Profiles::get().current()) {
        if (cp->uuid.empty()) cp->uuid = newProfileUuid();
        doc += ",\n  \"selecteduuid\": " + jsonString(cp->uuid);
    }
    writeFile(path, doc + "\n}\n");
}

// FUN_140158850 -> global vtable[1] = FUN_140032530: base load FUN_1400b2ed0, then, when the
// key "enabled_states" is present (even as an empty array): global+0x518 = 1 and every name
// is resolved over the whole registry (FUN_1400b97f0) and push_back'ed onto global+0x508
// (no clear first, no duplicate check; names that resolve to nothing are skipped).
// Called once at startup (the original loads the account document once, at login).
void Config::loadAccount() {
    std::string json;
    if (!readFile(accountPath(), json)) return;
    // FUN_140158850: "selected", then "selecteduuid" (each only when present; the later wins).
    // RECON: the legacy root "selected" is not read -- FUN_1401582f0 never writes it, and the
    // flat key search would hit an enum component's {"selected": ...} inside global_options.
    {
        std::string sel;
        jsonGetString(json, "selecteduuid", sel);
        Profiles::get().setSelectedUuid(sel);
    }
    ModuleManager& mm = ModuleManager::get();
    const std::string global = objectAt(objectAt(json, "otherdata"), "global_options");
    if (global.empty()) return;
    loadModule(mm.global(), global);
    const std::string arr = findValue(global, "enabled_states");
    if (arr.empty() || arr[0] != '[') return;
    mm.savedStatesLoaded = true;
    const size_t cb = arr.find(']');
    for (size_t q = 1; q < cb && cb != std::string::npos; ++q) {
        if (arr[q] != '"') continue;
        size_t qe = arr.find('"', q + 1);
        if (qe == std::string::npos || qe > cb) break;
        if (Module* m = mm.registryByName(arr.substr(q + 1, qe - q - 1)))
            mm.savedStates.push_back(m);
        q = qe;
    }
}

// --------------------------------------------------------------------------
// Load
// --------------------------------------------------------------------------
void Config::load() {
    std::string path = getPath();
    std::string json;
    if (!readFile(path, json)) return;

    // "modules": per module FUN_1400b2ed0 -- "bind", optional "bind_on_hold", then every
    // "sliders" entry through vtable+0x40(v, 1) and every "checks" entry through FUN_14001c430.
    // The "components" pass is virtualized; it is mirrored here with each setting's load slot
    // (enum FUN_1400229d0 by option name, colour FUN_14001f030, whitelist FUN_140029ab0).
    std::string modules = objectAt(json, "modules");
    for (auto& mod : ModuleManager::get().getModules()) {
        std::string modJson = objectAt(modules, mod->getName());
        if (modJson.empty()) continue;
        loadModule(mod.get(), modJson);
    }
    loadRest(json, modules);
}

// FUN_1400b2ed0: the base registry-entry load (module vtable[1]).
void Config::loadModule(Module* mod, const std::string& modJson) {
    {
        int bind = mod->getKeybind();
        jsonGetInt(modJson, "bind", bind);
        mod->setKeybind(bind);
        jsonGetBool(modJson, "bind_on_hold", mod->holdMode);
        const std::string sliders = objectAt(modJson, "sliders");
        const std::string checks  = objectAt(modJson, "checks");
        const std::string comps   = objectAt(modJson, "components");
        for (auto& sptr : mod->getSettings()) {
            Setting* st = sptr.get();
            // escaped form of "<name><parent name>\n": FUN_1400b2ed0 picks +0x228's name (+0xc)
            // or "" (DAT_140424f23) at 0x1400b350d..0x1400b3533.
            // UNSURE: the format call after 0x1400b353f is cut off in the devirtualized listing;
            // taken as the save side's "%s%s\n".
            const Setting* par = st->parentSetting ? st->parentSetting : st->parentEnum;
            const std::string ckey = st->name + (par ? par->name : std::string()) + "\\n";
            int v = 0;
            // Sliders: vtable+0x40 = FUN_140180eb0(v, 1): set only when +0x230 (min) <= v; a
            // +0x25a setting stores (float)((double)v / 100.0) (CVTSI2SD/DIVSD/CVTSD2SS); then,
            // whatever the min check gave, the sync FUN_140180f30 (virtualized; modelled as the
            // 102 echo, like SettingsApi setInt). Checks: FUN_14001c430 (virtualized setter
            // that also syncs; modelled as the 103 echo, like SettingsApi setBool).
            if (auto* b = dynamic_cast<BoolSetting*>(st)) {
                if (jsonGetBool(checks, st->name, b->value)) Sync::boolValue(mod, b);
            } else if (auto* fs = dynamic_cast<FloatSetting*>(st)) {
                // RECON: FloatSetting has no original counterpart (the original's float sliders are
                // int settings with +0x25a, handled as IntSetting::floatFlag) and no module
                // creates one (addFloat is uncalled); kept only as a dormant type.
                if (jsonGetInt(sliders, st->name, v) && (int)(fs->min * 100.0f) <= v)
                    fs->value = (float)((double)v / 100.0);
            } else if (auto* i = dynamic_cast<IntSetting*>(st)) {
                if (jsonGetInt(sliders, st->name, v)) {
                    if (i->min <= v) i->value = v;
                    Sync::intValue(mod, i);
                }
            } else if (auto* r = dynamic_cast<RangeSetting*>(st)) {
                // The inner settings' vtable+0x40 = FUN_140165490(v, 1): +0x260 = (float)v /
                // 1000.0f (CVTSI2SS / DIVSS), NO min check, then the sync FUN_140180f30.
                // Was v/100 or v/1 behind an absMin check.
                // Each inner half is its own registry setting: loaded and synced on its own.
                if (jsonGetInt(sliders, st->name, v))         { r->lo = (float)v / 1000.0f; Sync::rangeHalf(mod, r, false); }
                if (jsonGetInt(sliders, st->name + "max", v)) { r->hi = (float)v / 1000.0f; Sync::rangeHalf(mod, r, true); }
            } else if (st == ModuleManager::get().optTheme) {          // FUN_140034260
                int idx = 0;
                if (jsonGetInt(objectAt(comps, ckey), "index", idx))
                    ModuleManager::get().optTheme->value = themeDisplay(idx);
            } else if (auto* e = dynamic_cast<EnumSetting*>(st)) {
                std::string sel;
                if (jsonGetString(objectAt(comps, ckey), "selected", sel))
                    for (size_t o = 0; o < e->options.size(); ++o)
                        if (e->options[o] == sel) e->value = (int)o;
            } else if (auto* c = dynamic_cast<ColorSetting*>(st)) {
                const std::string obj = objectAt(comps, ckey);
                jsonGetFloat(obj, "h", c->hue);
                jsonGetFloat(obj, "s", c->sat);
                jsonGetFloat(obj, "v", c->vib);
                jsonGetFloat(obj, "o", c->alpha);
                jsonGetBool(obj, "rainbow", c->rainbow);
            } else if (auto* w = dynamic_cast<ItemWhitelistSetting*>(st)) {
                // FUN_140029ab0: clear +0x4b8 first, "enabled" (FUN_140029c20), append every
                // "strings" entry, then push message 111 (FUN_140029550).
                const std::string obj = objectAt(comps, ckey);
                if (!obj.empty()) {
                    w->items.clear();
                    jsonGetBool(obj, "enabled", w->enabled);
                    size_t p = obj.find("\"strings\":");
                    size_t ob = p == std::string::npos ? p : obj.find('[', p);
                    if (ob != std::string::npos) {
                        for (size_t q = ob + 1; q < obj.size() && obj[q] != ']'; ++q) {
                            if (obj[q] != '"') continue;
                            size_t qe = obj.find('"', q + 1);
                            if (qe == std::string::npos) break;
                            w->items.push_back(obj.substr(q + 1, qe - q - 1));
                            q = qe;
                        }
                    }
                    Sync::whitelist(mod, w);
                }
            }
        }
    }
}

void Config::loadRest(const std::string& json, const std::string& modules) {
    {
        // FUN_1400b9df0: only when "favorites" is present -- clear manager+0x18, then every
        // name resolved over the whole registry (FUN_1400b97f0), unresolved names skipped.
        size_t fp = modules.find("\"favorites\":");
        size_t ob = fp == std::string::npos ? fp : modules.find('[', fp);
        size_t cb = ob == std::string::npos ? ob : modules.find(']', ob);
        if (cb != std::string::npos) {
            auto& favs = GUI::get().favorites();
            favs.clear();
            for (size_t q = ob + 1; q < cb; ++q) {
                if (modules[q] != '"') continue;
                size_t qe = modules.find('"', q + 1);
                if (qe == std::string::npos || qe > cb) break;
                if (Module* m = ModuleManager::get().registryByName(modules.substr(q + 1, qe - q - 1)))
                    favs.push_back(m);
                q = qe;
            }
        }
    }

    // RECON migration: "bindgui" / "bindhide" / "bindclose" / "guitheme" are not keys of the
    // binary (older recon files only); the "modules" entries loaded below win.
    int bindGui = GUI::get().getBindGuiKey(), bindHide = GUI::get().getBindHideKey(),
        bindClose = GUI::get().getBindCloseKey();
    jsonGetInt(json, "bindgui",   bindGui);
    jsonGetInt(json, "bindhide",  bindHide);
    jsonGetInt(json, "bindclose", bindClose);
    GUI::get().setBindGuiKey(bindGui);
    GUI::get().setBindHideKey(bindHide);
    GUI::get().setBindCloseKey(bindClose);

    int guiTheme = GUI::get().m_guiTheme;
    if (jsonGetInt(json, "guitheme", guiTheme))
        GUI::get().m_guiTheme = guiTheme;

    // RECON migration: older recon files carry a "gui" stand-in (no longer written).
    std::string guiSettings;
    if (jsonGetString(json, "gui", guiSettings))
        parseGuiSettings(guiSettings);
    // FUN_140166eb0: +0x28 = strdup(json["guisettings"]).
    if (Profile* cp = Profiles::get().current()) {
        std::string gs;
        cp->hasGuiSettings = jsonGetString(json, "guisettings", gs);
        cp->guiSettings = cp->hasGuiSettings ? std::string(gs.c_str()) : std::string();
    }
    // the verified "tgx" / "tgy".
    int tgx = (int)GUI::get().m_textGuiX, tgy = (int)GUI::get().m_textGuiY;
    jsonGetInt(json, "tgx", tgx);
    jsonGetInt(json, "tgy", tgy);
    GUI::get().m_textGuiX = (float)tgx;
    GUI::get().m_textGuiY = (float)tgy;
    if (TextGuiFeed* f = OverlayFeeds::textGui()) { f->x = tgx; f->y = tgy; }

    // "is_public"
    bool pub = false;
    if (Profiles::get().current() && jsonGetBool(json, "is_public", pub))
        Profiles::get().current()->isPublic = pub;
    // FUN_140166eb0: "uuid" -> +0x48, "is_public" -> +0x68, "updated" -> +0x70, then
    // "original_updated" -> +0x70 (each only when present).
    if (Profile* cp = Profiles::get().current()) {
        jsonGetString(json, "uuid", cp->uuid);
        std::string u = findValue(json, "updated");
        if (!u.empty() && u[0] != '"') cp->updated = strtoull(u.c_str(), nullptr, 10);
        u = findValue(json, "original_updated");
        if (!u.empty() && u[0] != '"') cp->updated = strtoull(u.c_str(), nullptr, 10);
    }

    // "macros": FUN_140166eb0 clears the Macros page list and rebuilds it.
    std::unique_lock<std::mutex> macroLock(Macros::get().listLock);
    Macros::get().list().clear();
    Macros::get().selected = nullptr;
    Macros::get().settingsOpen = false;
    size_t mp = json.find("\"macros\":");
    if (mp != std::string::npos) {
        size_t open = json.find('{', mp);
        int depth = 0;
        size_t i = open;
        for (; open != std::string::npos && i < json.size(); ++i) {
            if (json[i] == '{') ++depth;
            else if (json[i] == '}' && --depth == 0) break;
        }
        if (open != std::string::npos && i < json.size()) {
            std::string body = json.substr(open + 1, i - open - 1);
            size_t q = 0;
            while ((q = body.find('"', q)) != std::string::npos) {
                size_t qe = body.find('"', q + 1);
                size_t ob = body.find('{', qe);
                size_t cb = body.find('}', ob);
                if (qe == std::string::npos || ob == std::string::npos || cb == std::string::npos) break;
                std::string obj = body.substr(ob, cb - ob + 1);
                auto m = std::make_unique<Macro>();
                m->id = body.substr(q + 1, qe - q - 1);
                jsonGetString(obj, "item", m->item);
                jsonGetInt(obj, "delay", m->delay);
                jsonGetInt(obj, "bind", m->key);
                jsonGetBool(obj, "dc", m->doubleClick);
                jsonGetInt(obj, "dcdelay", m->dcDelay);
                Macros::get().list().push_back(std::move(m));
                q = cb + 1;
            }
        }
    }
    macroLock.unlock();
    // FUN_140166eb0 then sets Macros+0x528 = 1 (UNSURE: reader not identified; no recon field)
    // and pushes the list, message 105 (FUN_1400acc80).
    Sync::macros();

    // "search": FUN_14016ef90 clears the block list, rebuilds every entry with
    // FUN_14016f5b0(obj, block, id, r, g, b) ("enabled" defaults to true), marks the list
    // loaded (+0x748) and pushes it to the game (message 113).
    SearchBlocks::get().list().clear();
    size_t sp = json.find("\"search\":");
    if (sp != std::string::npos) {
        size_t open = json.find('{', sp);
        int depth = 0;
        size_t i = open;
        for (; open != std::string::npos && i < json.size(); ++i) {
            if (json[i] == '{') ++depth;
            else if (json[i] == '}' && --depth == 0) break;
        }
        if (open != std::string::npos && i < json.size()) {
            std::string body = json.substr(open + 1, i - open - 1);
            size_t q = 0;
            while ((q = body.find('"', q)) != std::string::npos) {
                size_t qe = body.find('"', q + 1);
                size_t ob = body.find('{', qe);
                size_t cb = body.find('}', ob);
                if (qe == std::string::npos || ob == std::string::npos || cb == std::string::npos) break;
                std::string obj = body.substr(ob, cb - ob + 1);
                std::string id = body.substr(q + 1, qe - q - 1), name;
                float r = 0, g = 0, b = 0;
                bool enabled = true;
                jsonGetString(obj, "block", name);
                jsonGetBool(obj, "enabled", enabled);
                jsonGetFloat(obj, "r", r);
                jsonGetFloat(obj, "g", g);
                jsonGetFloat(obj, "b", b);
                SearchBlocks::get().addLoaded(name, id, (int)r, (int)g, (int)b)->enabled = enabled;
                q = cb + 1;
            }
        }
    }
    GUI::get().pushOptionSettings();   // the registry entries own the Options/Hide/SD settings
    // The registry entries saved under "modules" (see save()) load with their vtable[1], the
    // base FUN_1400b2ed0 for every one; after the legacy root stand-ins so the entry values win.
    for (auto& f : ModuleManager::get().getFeatures()) {
        std::string fj = objectAt(modules, f->getName());
        if (!fj.empty()) loadModule(f.get(), fj);
    }
    GUI::get().pullOptionSettings();
    Sync::searchBlocks();
}

// --------------------------------------------------------------------------
// GUI settings string: "textGui,chromaTextGui,x,y"
// --------------------------------------------------------------------------
std::string Config::serializeGuiSettings() const {
    char buf[80];
    snprintf(buf, sizeof(buf), "%d,%d,%.4f,%.4f,%d",
             (int)GUI::get().m_textGui,
             (int)GUI::get().m_chromaTextGui,
             GUI::get().m_textGuiX,
             GUI::get().m_textGuiY,
             GUI::get().m_textGuiMode);
    return buf;
}

void Config::parseGuiSettings(const std::string& s) {
    int tg = 0, ctg = 0, mode = 0;
    float x = 2.f, y = 0.5f;
    if (sscanf(s.c_str(), "%d,%d,%f,%f,%d", &tg, &ctg, &x, &y, &mode) >= 2) {
        GUI::get().m_textGui       = tg   != 0;
        GUI::get().m_chromaTextGui = ctg  != 0;
        GUI::get().m_textGuiX      = x;
        GUI::get().m_textGuiY      = y;
        GUI::get().m_textGuiMode   = mode;
    }
}

bool Config::readPublicFlag(const std::string& path) {
    std::string json;
    bool pub = false;
    if (readFile(path, json)) jsonGetBool(json, "is_public", pub);
    return pub;
}

void Config::readProfileMeta(const std::string& path, bool& isPublic, std::string& uuid) {
    std::string json;
    if (!readFile(path, json)) return;
    jsonGetBool(json, "is_public", isPublic);
    jsonGetString(json, "uuid", uuid);
}

// Replaces the value of root key `key` in a file written by save() (one key per line,
// "  \"key\": value[,]"), or adds the key when the file lacks it.
static void setRootValue(std::string& json, const std::string& key, const std::string& value) {
    const std::string needle = "\n  \"" + key + "\": ";
    size_t p = json.find(needle);
    if (p != std::string::npos) {
        p += needle.size();
        size_t e = json.find('\n', p);
        if (e == std::string::npos) return;
        if (e > p && json[e - 1] == ',') --e;
        json.replace(p, e - p, value);
        return;
    }
    size_t ob = json.find('{');
    if (ob == std::string::npos) return;
    const bool empty = json.find('"', ob) == std::string::npos;
    json.insert(ob + 1, needle + value + (empty ? "" : ","));
}

// FUN_140167a50: +0x68 = flag, then FUN_140166ce0 on that profile ("is_public", "uuid" --
// generated when empty --, "name", "updated" = now). For the current profile save() does the
// same; for another profile the recon patches those keys in its file (RECON: in the original
// they reach the server inside the account document's "profiles", FUN_1401582f0 /
// FUN_140167700, which is not reconstructed).
void Config::writeProfileMeta(Profile* p) {
    if (!p) return;
    const std::string path = Profiles::get().pathOf(p);
    std::string json;
    if (!readFile(path, json)) return;
    if (p->uuid.empty()) p->uuid = newProfileUuid();
    p->updated = static_cast<unsigned long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    setRootValue(json, "is_public", jsonBool(p->isPublic));
    setRootValue(json, "uuid", jsonString(p->uuid));
    setRootValue(json, "name", jsonString(p->name));
    setRootValue(json, "updated", std::to_string(p->updated));
    writeFile(path, json);
}
