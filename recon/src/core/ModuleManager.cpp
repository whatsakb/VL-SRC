#include "ModuleManager.h"
#include "Bridge.h"
#include "../gui/GUI.h"
#include <thread>
#include <mutex>
#include <atomic>
#include <ctime>
#include "Profiles.h"
#include "Config.h"
// Combat
#include "../modules/combat/AimAssist.h"
#include "../modules/combat/AutoClicker.h"
#include "../modules/combat/RightClicker.h"
#include "../modules/combat/Reach.h"
#include "../modules/combat/Velocity.h"
#include "../modules/combat/WTap.h"
// Movement
#include "../modules/movement/Sprint.h"
#include "../modules/movement/Blink.h"
#include "../modules/movement/JumpReset.h"
#include "../modules/movement/Scaffold.h"
// Visual
#include "../modules/visual/ESP.h"
#include "../modules/visual/Tracers.h"
#include "../modules/visual/Hitboxes.h"
#include "../modules/visual/Fullbright.h"
#include "../modules/visual/StorageESP.h"
#include "../modules/visual/Nametags.h"
// Misc
#include "../modules/misc/Throwpot.h"
#include "../modules/misc/ChestSteal.h"
#include "../modules/misc/Refill.h"
#include "../modules/misc/Search.h"
#include "../modules/misc/Macros.h"

ModuleManager& ModuleManager::get() {
    static ModuleManager instance;
    return instance;
}

void ModuleManager::init() {
    // Registry order. The registration (FUN_1400b3b30's callers) is virtualized; the order
    // is the ORIGINAL's live registry vector ([FUN_14019b560()+0x10]): the non-module entries
    // first (initFeatures), then the modules in ascending id order except RightClicker (19),
    // which follows Reach (3). dynamic: dumps/original_probe/registry_live_2026-12-03.json
    // (runtime_probes_2026-12-03.md, Probe 3). The module cards follow this order
    // (FUN_140177ba0 copies the vector without sorting).
    // AutoArmor is NOT registered: the original's registry has no entry for it (every id
    // from -12 to 22 queried, dumps/original_probe/module_ids_original.jsonl; the 30-entry
    // vector read above has none either). Only its icons are in the texture atlas.
    m_modules.push_back(std::make_unique<AutoClicker>());    // 1
    m_modules.push_back(std::make_unique<AimAssist>());      // 2
    m_modules.push_back(std::make_unique<Reach>());          // 3
    m_modules.push_back(std::make_unique<RightClicker>());   // 19
    m_modules.push_back(std::make_unique<Velocity>());       // 4
    m_modules.push_back(std::make_unique<Throwpot>());       // 5
    m_modules.push_back(std::make_unique<Refill>());         // 6
    m_modules.push_back(std::make_unique<WTap>());           // 7
    m_modules.push_back(std::make_unique<Search>());         // 8 (own vtable 0x1404473c8)
    m_modules.push_back(std::make_unique<Nametags>());       // 10
    m_modules.push_back(std::make_unique<Sprint>());         // 11
    m_modules.push_back(std::make_unique<Tracers>());        // 12
    m_modules.push_back(std::make_unique<Fullbright>());     // 13
    m_modules.push_back(std::make_unique<Scaffold>());       // 14
    m_modules.push_back(std::make_unique<ESP>());            // 15
    m_modules.push_back(std::make_unique<ChestSteal>());     // 16
    m_modules.push_back(std::make_unique<Hitboxes>());       // 17
    m_modules.push_back(std::make_unique<StorageESP>());     // 18
    m_modules.push_back(std::make_unique<Blink>());          // 20
    m_modules.push_back(std::make_unique<JumpReset>());      // 21

    // Module ids (+0x08) come from the virtualized registration. They are the wire ids, fixed
    // on the payload side by each module ctor (FUN_1800277a0(module, id); payload/Entry.cpp
    // buildRegistry), so they are set here from those. ESP's 0xf is also named by the exe
    // (FUN_140027bf0). Exe-only modules (no payload counterpart) stay -1 and are not synced.
    static const std::pair<const char*, int> kIds[] = {
        {"AutoClicker", 1}, {"AimAssist", 2}, {"Reach", 3}, {"Velocity", 4}, {"Throwpot", 5},
        {"Refill", 6}, {"WTap", 7}, {"Search", 8}, {"Nametags", 0xa}, {"Sprint", 0xb},
        {"Tracers", 0xc}, {"Fullbright", 0xd}, {"Scaffold", 0xe}, {"ESP", 0xf},
        {"ChestSteal", 0x10}, {"Hitboxes", 0x11}, {"StorageESP", 0x12}, {"RightClicker", 0x13},
        {"Blink", 0x14}, {"JumpReset", 0x15},
    };
    for (auto& m : m_modules)
        for (auto& p : kIds) if (m->getName() == p.first) { m->setId(p.second); break; }

    // Registration FUN_1400b85c0 (virtualized; TTD trace 2026-12-03, dumps/ttd/analysis
    // goal2_vm_functions.json): each module goes through FUN_1400b9780(vec, e, colour -> +0xc,
    // category -> FUN_1400b3700, toFavorites -> FUN_1400b9910 = append to the favorites list
    // +0x18), some then through FUN_1400b8550 (+0x219 = 1). Categories match binaryCategory().
    // FUN_1400b3720 (+0x338 = a function pointer into VM code) is not reproduced (UNSURE: role).
    struct Reg { const char* name; unsigned int color; bool fav; bool keep; };
    static const Reg kReg[] = {
        {"AutoClicker",  0xffe80000, true,  true },
        {"AimAssist",    0xffffe100, true,  true },
        {"Reach",        0xff19fcc3, true,  true },
        {"RightClicker", 0xffe80000, true,  false},
        {"Velocity",     0xff19b7fc, true,  true },
        {"Throwpot",     0x00000000, true,  false},
        {"Refill",       0x00000000, true,  false},
        {"WTap",         0xffac19fc, false, false},
        {"Search",       0xff3dc4ff, true,  false},
        {"Nametags",     0xffff3dc8, true,  true },
        {"Sprint",       0xff42f486, false, false},
        {"Tracers",      0xffcb42f4, false, false},
        {"Fullbright",   0xfff5e942, false, false},
        {"Scaffold",     0xff42f486, false, true },
        {"ESP",          0xfff5e942, false, false},
        {"ChestSteal",   0xffffff30, false, false},
        {"Hitboxes",     0xffc92c2c, false, false},
        {"StorageESP",   0xffffe14d, false, false},
        {"Blink",        0xffff2020, false, false},
        {"JumpReset",    0xffff0084, false, false},
    };
    auto& favs = GUI::get().favorites();
    favs.clear();
    for (auto& m : m_modules)
        for (auto& r : kReg) if (m->getName() == r.name) {
            m->regColor = r.color;
            if (r.keep) m->keepOnPrune = true;
            if (r.fav) favs.push_back(m.get());   // in registration order
            break;
        }
    initFeatures();
}

namespace {
// A registry entry that is not a module (see ModuleManager.h).
class FeatureEntry : public Module {
public:
    FeatureEntry(const char* name, int id, int rawCategory) : Module(name, Category::Misc) {
        setId(id);
        m_rawCategory = rawCategory;
    }
    void noSync() { m_noSync = true; }
    void keybindOnly() { m_keybindOnly = true; }
    void gate(BoolSetting* b) { m_enableGate = b; }
    // FUN_1401740d0 (Hide, In-Game GUI vtable+0x38): only while the entry's "Enable ..." bool
    // (+0x4f8) is on, forward to the base queue FUN_1400b3b30. Entries without a gate use the
    // base slot directly.
    void queueToggle(bool enabled, bool fromKey) override {
        if (m_enableGate && !m_enableGate->value) return;
        Module::queueToggle(enabled, fromKey);
    }
    BoolSetting* bool_(const char* n, int idx, bool def = false, const char* desc = "") {
        return addBool(n, def, desc, idx);
    }
    EnumSetting* enum_(const char* n, std::vector<std::string> o, int def, int idx) {
        return addEnum(n, std::move(o), def, "", idx);
    }
};
// Registry entry 0 (vtable 0x140447528). A toggle request (0, 1) sends 110 on the main
// connection; (0, 0) sends nothing (measured on the original, 2026-12-02). The payload
// answers with a 4-byte length and its in-game GUI layout (payload FUN_18015b280). The
// original does NOT wait for that reply on the toggle path: with 110 left unanswered it still
// sent the next toggles' 101s (same measurement): the reply is read by the worker thread.
// The layout goes to profile+0x28; request 20 (FUN_140167750) serves the profile JSON's
// "guisettings", which is only rewritten by a save -- in the original that save follows the
// cloud auth, which explains why the probe's request 20 did not return it.
// vtable+0x38 is FUN_140181970, which never calls the base queue FUN_1400b3b30: on an enable
// request it sets feature+0x4f8 (busy) and starts the sync worker (FUN_1401824f0 ->
// FUN_1401815d0). So no 101 is sent and +0x216 is never set (registry_live_2026-12-03.json:
// +0x15 = 0, enabled 0) -- the recon no longer marks it noSync or applies it as enabled.
// Ctor FUN_1401814f0: +0x11 = 1, +0x500 = _time64() - 60000 (so the first sync is not held
// back), +0x508 = the button's 25-ms spin timer.
// FUN_1401815d0 (worker, on its own thread):
//   secs = FUN_140181580 = (int)difftime(_time64(), +0x500);
//   secs < 60: label +0x116 = "Wait %ss" (60 - secs), Sleep(1000), "Sync settings" copied to
//     +0x16 (the name -- the label keeps "Wait Ns"), busy +0x4f8 = 0;
//   else: 110 on main, FUN_14017e8c0 reads the length-prefixed reply; when there is a current
//     profile and the length is not 0, profile+0x28 = strdup(reply) (FUN_140167880). Label
//     "Saving..."; then cloud authentication FUN_1400d7040 / FUN_1400d6260 ("Unable to
//     authenticate" on failure) and, on success, FUN_140165780 (save + upload) and "Saved";
//     busy = 0; +0x500 = _time64().
// RECON: cloud authentication and upload are out of scope; the local profile save stands in
// for FUN_140165780 and the label goes straight to "Saved".
class SyncSettingsEntry : public FeatureEntry {
public:
    SyncSettingsEntry() : FeatureEntry("Sync settings", 0, 0) {
        m_last = _time64(nullptr) - 60000;          // FUN_1401814f0
    }
    void queueToggle(bool enabled, bool) override {  // FUN_140181970
        if (!enabled || m_busy) return;
        m_busy = true;
        std::thread([this] { work(); }).detach();   // FUN_1401824f0 -> FUN_1401815d0
    }
    void processToggles() override {}               // never drains the toggle queue
    bool busy() const { return m_busy; }
    int  secs() const { return (int)difftime(_time64(nullptr), m_last); }   // FUN_140181580
    std::string label() { std::lock_guard<std::mutex> lk(m_labelLock); return m_label; }
private:
    void setLabel(const char* s) { std::lock_guard<std::mutex> lk(m_labelLock); m_label = s; }
    void work() {
        const int sec = secs();
        if (sec < 60) {
            char buf[256];
            snprintf(buf, sizeof(buf), "Wait %ss", std::to_string(60 - sec).c_str());
            setLabel(buf);
            Sleep(1000);                            // FUN_1401823e0(1000 ms)
            m_busy = false;
            return;
        }
        if (Connection* c = Bridge::main()) {
            c->sendInt(110);
            int len = 0;
            const char* blob = c->recvBlob(len);
            if (Profile* p = Profiles::get().current())
                if (len != 0 && blob) { p->guiSettings = blob; p->hasGuiSettings = true; }
        }
        setLabel("Saving...");
        Config::get().save();                       // RECON stand-in for FUN_140165780
        setLabel("Saved");
        m_busy = false;
        m_last = _time64(nullptr);                  // FUN_1400ac0d0(+0x500)
    }
    std::atomic<bool> m_busy{ false };             // +0x4f8
    std::atomic<__time64_t> m_last{ 0 };           // +0x500
    std::mutex  m_labelLock;
    std::string m_label;                           // +0x116
};
// Macros (-3, vtable 0x140443240): base vtable+0x38 (FUN_1400b3b30, queues into +0x478), but
// vtable+0x10 is FUN_1400afab0 instead of FUN_1400b37e0. FUN_1400afab0 only flushes the
// macro fire queue +0x510 as message 106 (FUN_1400aceb0) and never drains +0x478, so a
// Macros toggle is never applied and never sends 101 (it is not +0x15, which is 0 here:
// registry_live_2026-12-03.json). The +0x510 flush is Macros::update (fire part), run here
// in this entry's vtable+0x10 slot, i.e. at the Macros position of the registry loop
// FUN_1401980f0 (after Home/Profiles/Options/Friends, before Sync settings and the modules).
// The 105 list re-send (+0x52a) is done by the Macros page (FUN_1400ae7a0 -> FUN_1400acc80).
class MacrosEntry : public FeatureEntry {
public:
    MacrosEntry() : FeatureEntry("Macros", -3, 0) {}
    void processToggles() override { Macros::get().update(); }   // FUN_1400afab0
};
// Hide (ctor FUN_140173f90, vtable 0x140446d00): +0x14 keybind-only, +0x15 no 101, +0x11 set
// (meaning unknown). onEnable 0x140174080 = ShowWindow(FUN_14019a440(), SW_HIDE), onDisable
// 0x1401740a0 = ShowWindow(FUN_14019a440(), SW_SHOW). FUN_14019a440 returns DAT_1404fd910,
// the HWND of the ClickGUI window (stored by FUN_1401991f0 at 0x140199373 from the GLFW
// window), so Hide hides/re-shows the ClickGUI window, not the overlay.
class HideEntry : public FeatureEntry {
public:
    HideEntry() : FeatureEntry("Hide", -2, 0) { keybindOnly(); noSync(); }
    void onEnable() override  { ShowWindow(GUI::get().getWindow(), SW_HIDE); }
    void onDisable() override { ShowWindow(GUI::get().getWindow(), SW_SHOW); }
};
// Self Destruct (ctor FUN_14017dad0, vtable 0x140447438): +0x14, +0x15, +0x11 set; empty
// onEnable/onDisable. vtable+0x38 = FUN_14017e0d0: only while "Self Destruct bind" (+0x4f8)
// is on; an enable request first calls FUN_1400ab550 (sets the exit flag DAT_1404fcdcf that
// the watcher FUN_1400aa490 acts on), then the base queue FUN_1400b3b30.
class SelfDestructEntry : public FeatureEntry {
public:
    SelfDestructEntry() : FeatureEntry("Self Destruct", -9, 0) { keybindOnly(); noSync(); }
    void queueToggle(bool enabled, bool fromKey) override {
        if (!m_enableGate || !m_enableGate->value) return;
        if (enabled) ModuleManager::get().exitRequested = true;   // FUN_1400ab550
        Module::queueToggle(enabled, fromKey);
    }
};
} // namespace

Module* ModuleManager::featureById(int id) {
    for (auto& f : m_features) if (f->getId() == id) return f.get();
    return nullptr;
}

void ModuleManager::initFeatures() {
    auto add = [&](const char* n, int id, int cat) {
        m_features.push_back(std::make_unique<FeatureEntry>(n, id, cat));
        return static_cast<FeatureEntry*>(m_features.back().get());
    };
    // Vector order of the original registry: Home, Profiles, Options, Friends, Macros, Sync
    // settings, Hide, In-Game GUI, Self Destruct, Search Blocks (then the modules).
    // dynamic: dumps/original_probe/registry_live_2026-12-03.json (entries 0-9).
    add("Home",        -6, 0);
    add("Profiles",    -7, 0);
    // Defaults: the original served every bool below as 0 and Mode as 0 (FUN_14017a470 passes
    // default 0 for each bool). GUI Theme: FUN_1400333f0 (called from 0x14017a4c1 with idx 7)
    // sets internal theme 4 = Cobalt = display index 1.
    // Settings vector order (registry_live_2026-12-03.json, Options j0-j10): GUI Theme, three
    // nameless wrappers (vtable 0x140443350, ctx/idx 100), a type-5 entry (vtable
    // 0x1404474f0), Middleclick friends, Temp Disable, Text GUI, Mode, Chroma Text GUI, a
    // type-5 entry. The wrappers and type-5 entries are drawn by renderOptionsPage and are not
    // modelled as settings.
    FeatureEntry* opt = add("Options", -4, 0);
    optTheme       = opt->enum_("GUI Theme",
                        { "Cherry", "Cobalt", "Mint", "Gold", "Fire", "Watermelon", "Amethyst" }, 1, 7);
    optTheme->serveOptions = false;
    optMiddleclick = opt->bool_("Middleclick friends", 0);
    optTempDisable = opt->bool_("Temp Disable", 1);
    optTextGui     = opt->bool_("Text GUI", 2);
    optMode        = opt->enum_("Mode", { "External", "Internal" }, 0, 5);
    optChroma      = opt->bool_("Chroma Text GUI", 6);
    optMode->parentSetting   = optTextGui;
    optChroma->parentSetting = optTextGui;
    // FUN_140170c10 at 0x14017ad15 / 0x14017ad29 / 0x14017ad3d (Options ctor FUN_14017a470,
    // feature +0x508 / +0x538 / +0x518): +0x221 on Text GUI, Mode, Chroma Text GUI.
    optTextGui->keepOnPrune = optMode->keepOnPrune = optChroma->keepOnPrune = true;
    add("Friends",     -1, 0);
    m_features.push_back(std::make_unique<MacrosEntry>());
    m_features.push_back(std::make_unique<SyncSettingsEntry>());
    m_features.push_back(std::make_unique<HideEntry>());
    FeatureEntry* hide = static_cast<FeatureEntry*>(m_features.back().get());
    hideEnabled = hide->bool_("Enable Hide", 0);
    hide->gate(hideEnabled);
    FeatureEntry* igg = add("In-Game GUI", -8, 0);
    igGuiEnabled = igg->bool_("Enable In-Game GUI", -1);
    igg->gate(igGuiEnabled);
    m_features.push_back(std::make_unique<SelfDestructEntry>());
    FeatureEntry* sd = static_cast<FeatureEntry*>(m_features.back().get());
    sdEnabled = sd->bool_("Self Destruct bind", 0);
    sd->gate(sdEnabled);
    add("Search Blocks", 9, -2);

    auto g = std::make_unique<FeatureEntry>("global", -10, 0);
    saveModuleStates = g->bool_("Save module states", 0);
    showTooltips     = g->bool_("Show tooltips", 1, true, "Shows these");
    m_global = std::move(g);
}

bool ModuleManager::syncBusy() {
    auto* e = dynamic_cast<SyncSettingsEntry*>(featureById(0));
    return e && e->busy();
}
int ModuleManager::syncSecs() {
    auto* e = dynamic_cast<SyncSettingsEntry*>(featureById(0));
    return e ? e->secs() : 0;
}

void ModuleManager::shutdown() {
    for (auto& m : m_modules)
        if (m->isEnabled()) m->setEnabled(false);
    m_modules.clear();
    m_features.clear();
    m_global.reset();
}

void ModuleManager::onUpdate() {
    for (auto& m : m_modules)
        if (m->isEnabled()) m->onUpdate();
}

void ModuleManager::onRender() {
    // vtable+0x10 for every registry entry in vector order (FUN_1401980f0, loop before
    // 0x140198161): the non-module entries first, then the modules (registry_live_2026-12-03.json).
    for (auto& f : m_features) f->processToggles();   // registry entries (Macros: FUN_1400afab0, see MacrosEntry)
    for (auto& m : m_modules) m->processToggles();   // FUN_1400b37e0 per module
    for (auto& m : m_modules)
        if (m->isEnabled()) m->onRender();
}

// FUN_1400aa0b0 / FUN_1400bb1e0 walk the whole registry vector (FUN_14000ac10 -> begin/end):
// modules AND the non-module entries (Self Destruct -9, In-Game GUI -8, Hide -2, ...), whose
// Options-page binds are their own +0x348 / +0x34c. The recon holds the two halves apart and
// walks the entries first, then the modules: the original vector has the non-module entries
// before the modules (dynamic: registry_live_2026-12-03.json).
void ModuleManager::onKeyboard(int vk, bool down) {
    for (auto* reg : { &m_features, &m_modules })
    for (auto& m : *reg) {
        if (down && m->waitingKey) {
            if (vk != VK_LSHIFT) {           // 0xa0 never becomes a bind
                m->setKey(vk);
                m->waitingKey = false;       // FUN_1400b3680 refreshes the label
            }
        } else if (!m->waitingKey && m->getKey() == vk) {
            if (down) m->onBindDown();
            else      m->onBindUp();
        }
    }
    if (down) Macros::get().onInput(vk);
}

void ModuleManager::onMouse(int code, bool down) {
    Macros::get().onInput(code);             // on press and on release
    if (code == -100) return;
    for (auto* reg : { &m_features, &m_modules })
    for (auto& m : *reg) {
        if (!down || !m->waitingKey) {
            if (m->getKey() == code) {
                if (down) m->onBindDown();
                else      m->onBindUp();
            }
        } else {
            m->setKey(code);
            m->waitingKey = false;
        }
    }
}

// FUN_1400ba0d0(manager, module), called at the end of FUN_1400b37e0 for every applied
// toggle. It first sets byte +0x32 of the main client object (FUN_14019b560 ->
// FUN_14019bc70). UNSURE: 0x14019bc70 -- no static reader of client+0x32 was found (readers
// sit in virtualized code), so its purpose is unknown and the recon has no field for it.
// Then on enable (+0x216 set) it appends the module to manager+0x30 (FUN_140032720, no
// duplicate check); on disable it removes every entry equal to the
// module (FUN_1400ba1f0 -> FUN_1400ba260, std::list::remove).
void ModuleManager::onToggleApplied(Module* m) {
    if (m->isEnabled()) {
        m_enabled.push_back(m);
    } else {
        // FUN_1400ba1f0 -> FUN_1400ba260 = std::list<Module*>::remove(m): walks the whole
        // list and removes EVERY entry equal to m (collected, then destroyed by FUN_1400ba7c0).
        m_enabled.remove(m);
    }
}

// FUN_1400b97f0: first registry entry whose name (+0x16) strcmp-equals `name`. The original
// walks one registry vector; the recon keeps modules and the non-module entries apart and
// walks both in the original's order, entries first (names are unique anyway).
Module* ModuleManager::registryByName(const std::string& name) {
    for (auto& f : m_features) if (f->getName() == name) return f.get();
    for (auto& m : m_modules)  if (m->getName() == name) return m.get();
    return nullptr;
}

// FUN_1400ba340 (see the header: not called). For every registry entry with id (+0x08) >= 1
// and category (+0x4a8) != -2: without +0x219 the entry is collected for removal; with it,
// every setting (+0x490) whose +0x221 flag is clear is erased. The collected entries are then
// erased from the registry (FUN_1400baa20).
void ModuleManager::pruneRegistry() {
    auto pass = [](std::vector<std::unique_ptr<Module>>& reg) {
        std::vector<Module*> drop;
        for (auto& e : reg) {
            if (e->getId() < 1 || e->binaryCategory() == -2) continue;
            if (!e->keepOnPrune) drop.push_back(e.get());
            else                 e->pruneSettings();
        }
        for (Module* d : drop)
            for (auto it = reg.begin(); it != reg.end(); ++it)
                if (it->get() == d) { reg.erase(it); break; }
    };
    pass(m_features);
    pass(m_modules);
}

Module* ModuleManager::getModuleByName(const std::string& name) {
    for (auto& m : m_modules)
        if (m->getName() == name) return m.get();
    return nullptr;
}
