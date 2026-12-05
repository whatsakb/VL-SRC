#pragma once
#include "Setting.h"
#include <string>
#include <vector>
#include <memory>
#include <windows.h>
#include <mutex>

enum class Category {
    Combat,
    Movement,
    Visual,
    Misc
};

class Module {
public:
    Module(const std::string& name, Category category, int defaultKey = 0);
    virtual ~Module() = default;

    virtual void onEnable() {}
    virtual void onDisable() {}
    virtual void onUpdate() {}
    virtual void onRender() {}

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }
    bool isToggled() const { return m_toggled; }
    void toggle();

    const std::string& getName() const { return m_name; }
    const std::string& getDisplayName() const { return m_displayName; }
    Category getCategory() const { return m_category; }
    // +0x4a8: the binary's category index -- tabs Combat=0, Render=1, Utility=2 (FUN_140174f00;
    // -1 = Favorites filter, -2 = hidden, skipped at 0x1400ba41c). Written by the registrar
    // 0x1400b9780 via setter 0x1400b3700 from virtualized code. VERIFIED for every module id
    // against the original exe's settings API (request 25; dumps/original_probe, 2026-12-02):
    // Visual -> 1, Movement/Misc -> 2. Registry entries that are not modules carry a raw value
    // (m_rawCategory): 0 for the pages/features, -2 for Search Blocks.
    int binaryCategory() const {
        if (m_rawCategory != kNoRawCategory) return m_rawCategory;
        switch (m_category) {
        case Category::Combat: return 0;
        case Category::Visual: return 1;
        default:               return 2;
        }
    }
    int  getKey()     const { return m_key; }
    int  getKeybind() const { return m_key; }
    void setKey(int key)     { m_key = key; }
    void setKeybind(int key) { m_key = key; }
    void setDisplayName(const std::string& name) { m_displayName = name; }

    // Module+0x14 (set only by the Refill FUN_14017ce50 and Throwpot FUN_14017f5c0 ctors --
    // FUN_14017ce50 was previously misattributed to AutoArmor, corrected 2026-12-02):
    // the module acts on its keybind instead of being toggled. The ClickGUI card then hides
    // the bind-type pill and parks the toggle knob half-way once a key is bound.
    bool isKeybindOnly() const { return m_keybindOnly; }

    const std::vector<std::unique_ptr<Setting>>& getSettings() const { return m_settings; }

    // Module+0x08: the id the in-game component addresses this module by (bridge requests,
    // toggle sync 101, the setting config keys "%s%i%i" name/id/idx). It is passed to the
    // base ctor by the module registration, which is virtualized; only ESP = 0xf is evidenced
    // (FUN_140027bf0). Ids <= 0 (and 9, Search Blocks) belong to registry entries that are not
    // modules -- see ModuleManager::getFeatures().
    // -1 = not recovered.
    int  getId() const { return m_id; }
    void setId(int id) { m_id = id; }
    // +0xc: ARGB written by the registrar FUN_1400b9780 (param 3). TTD 2026-12-03
    // (registration.json). Read by the Text GUI: External FUN_140152560 (text colour) and
    // Internal FUN_140152be0 (sent in message 1003). Base ctor value 0xffffffff.
    unsigned int regColor = 0xffffffff;

    // Module+0x234: the module key sprintf("%s%i", name, id), sent by settings-API request 3.
    // Ground truth: the original exe answers "AutoClicker1", "In-Game GUI-8", "Options-4"
    // (dumps/original_probe, 2026-12-02). It is not a description.
    std::string moduleKey() const { return m_name + std::to_string(m_id); }

    // vtable+0x38 (enabled, fromKey): queue an enable/disable request into the list at
    // module+0x478. FUN_1400b37e0 (processToggles) drains it: unless module+0x15 is set it
    // first pushes message 101 to the in-game side, then applies the state (+0x216),
    // calls onEnable/onDisable and updates the manager's enabled list (FUN_1400ba0d0).
    // Virtual as in the binary: Hide / In-Game GUI override it with FUN_1401740d0 and
    // Self Destruct with FUN_14017e0d0 (gate on the entry's "Enable ..." bool at queue time).
    virtual void queueToggle(bool enabled, bool fromKey);
    // vtable+0x10. Called for every registry entry, in vector order, by the page code
    // FUN_1401980f0 (loop before 0x140198161). Virtual as in the binary: Macros (vtable
    // 0x140443240) puts FUN_1400afab0 in this slot, which never drains +0x478 (see
    // ModuleManager.cpp MacrosEntry).
    virtual void processToggles();

    // +0x219 (set only by FUN_1400b8550, which has no static caller: virtualized code) and the
    // settings half of the prune FUN_1400ba340: drop every setting whose +0x221 flag is clear.
    bool keepOnPrune = false;
    void pruneSettings() {
        std::vector<std::unique_ptr<Setting>> kept;
        for (auto& s : m_settings) if (s->keepOnPrune) kept.push_back(std::move(s));
        m_settings.swap(kept);
    }

    // FUN_1400b7ee0 → +0x450 / +0x458: hint shown on a keybind-only card when it is clicked
    // in the GUI instead of being used in game. 1 = no key bound, 2 = "use in game".
    int   warnType = 0;
    DWORD warnTick = 0;

    bool  holdMode   = false;   // +0x21a: "Enables while held" instead of "Toggles on press"
    bool  waitingKey = false;   // +0x34c: bind pill clicked, the next key/button becomes the bind
    int*  keyPtr() { return &m_key; }   // +0x348 (the Options-page bind buttons edit it in place)
    // FUN_1400b80c0 / FUN_1400b8140: bind pressed / released.
    void onBindDown() {
        if (!holdMode) queueToggle(!m_enabled, true);
        else if (!m_enabled) queueToggle(true, true);
    }
    void onBindUp() { if (holdMode && m_enabled) queueToggle(false, true); }


    // -----------------------------------------------------------------------------------
    // SETTING INDICES ARE PER-TYPE, NOT PER-MODULE  (established 2026-12-02)
    //
    // The `idx` passed to each add* helper is unique only within that setting's TYPE, so a
    // module may legitimately hold a bool at idx 0 AND an int at idx 0. Velocity does
    // exactly this (Kite mode = bool 0, Horizontal = int 0), as does AimAssist (Click Aim
    // = bool 0, Horizontal Speed = int 0).
    //
    // This is not a quirk: the module keeps one list PER SETTING KIND, and each settings-API
    // opcode looks up only its own kind -- findIn<BoolSetting>(m, idx),
    // findIn<IntSetting, FloatSetting>(m, idx), and so on. The type is implied by the
    // OPCODE and is never sent on the wire, so an index need only be unique within a kind.
    // See core/SettingsApi.cpp (the findIn<> helper and its note at the top, which already
    // recorded this). Do not "fix" an apparent duplicate index.
    // -----------------------------------------------------------------------------------
protected:
    // Settings registration helpers matching the binary's factory pattern
    BoolSetting*          addBool(const std::string& n, bool def=false,
                                  const std::string& desc="", int idx=0);
    FloatSetting*         addFloat(const std::string& n, float def, float mn, float mx,
                                   float step=0.1f, const std::string& desc="", int idx=0);
    IntSetting*           addInt(const std::string& n, int def, int mn, int mx,
                                 int step=1, const std::string& desc="", int idx=0);
    EnumSetting*          addEnum(const std::string& n, std::vector<std::string> opts,
                                  int def=0, const std::string& desc="", int idx=0);
    ChatColorSetting*     addChatColor(const std::string& n, const std::string& desc, int idx);
    BlockListSetting*     addBlockList(const std::string& n, int idx);
    // FUN_140025dc0(obj, name, ctx, idx, list): group container over `children`.
    GroupSetting*         addGroup(const std::string& n, int ctx, int idx,
                                   std::vector<Setting*> children);
    // FUN_14001dad0 argument order: hue, opacity, saturation, vibrance
    ColorSetting*         addColor(const std::string& n, int idx, float hue, float opacity,
                                   float sat, float vib);
    RangeSetting*         addRange(const std::string& n, float defLo, float defHi,
                                  float mn, float mx,
                                  const std::string& desc="", int idx=0);
    ItemWhitelistSetting* addWhitelist(const std::string& n,
                                       std::vector<std::string> defaults={},
                                       const std::string& desc="", int idx=0);
    // FUN_140170c10: setting+0x221 = 1 (see Setting::keepOnPrune).
    static void keep(Setting* s) { if (s) s->keepOnPrune = true; }
    // vtable+0x38: hide child unless parent (a BoolSetting) is enabled
    static void setChild(Setting* child, Setting* parent) {
        if (child) child->parentSetting = parent;
    }
    // FUN_140022c10: hide child unless parent enum has `option` selected
    static void setEnumChild(Setting* child, EnumSetting* parent, int option) {
        if (child) { child->parentEnum = parent; child->parentEnumOption = option; }
    }

    std::string  m_name;
    std::string  m_displayName;
    Category     m_category;
    int          m_key;
    bool         m_enabled = false;
    bool         m_toggled = false;
    bool         m_keybindOnly = false;
    int          m_id = -1;
    static constexpr int kNoRawCategory = -0x7fffffff;
    // +0x15: no message 101 for this entry's toggles (tested in FUN_1400b37e0 at 0x1400b38eb).
    // dynamic: dumps/original_probe/registry_live_2026-12-03.json -- +0x15 is 1 only on -2
    // Hide and -9 Self Destruct (ctors FUN_140173f90 / FUN_14017dad0); 0 on every module and
    // on -6, -7, -4, -1, -3 Macros, 0 Sync settings, -8, 9. The earlier measurement (toggle
    // requests over the settings API, 2026-12-02) also saw no 101 for -3 Macros and 0 Sync
    // settings, but not because of +0x15: Macros' vtable+0x10 is FUN_1400afab0, which never
    // drains the toggle queue, and Sync settings' vtable+0x38 is FUN_140181970, which never
    // calls the base queue FUN_1400b3b30 (ModuleManager.cpp MacrosEntry / SyncSettingsEntry).
    // Related registry flags (same probe): +0x13 = sidebar page (Home, Profiles, Friends,
    // Macros; see GUI.cpp kPages), +0x12 = 1 on the five GUI pages incl. Options, +0x14 =
    // keybind-only (Throwpot, Refill, Hide, Self Destruct), +0x11 = 1 on Sync settings, Hide,
    // In-Game GUI, Self Destruct (meaning not identified; not modelled).
    bool         m_noSync = false;
    // A toggle is ignored while this bool is off: In-Game GUI (-8) sends 101 only once its
    // "Enable In-Game GUI" bool is on (same measurement). The check is made when the request
    // is queued (FUN_1401740d0 / FUN_14017e0d0: vtable+0x38 overrides that test the entry's
    // bool at +0x4f8 before calling the base FUN_1400b3b30); see FeatureEntry::queueToggle.
    BoolSetting* m_enableGate = nullptr;
    int          m_rawCategory = kNoRawCategory;
    struct ToggleRequest { bool enabled; bool fromKey; };
    std::vector<ToggleRequest> m_pendingToggles;   // +0x478
    std::mutex m_toggleLock;    // the hook threads queue while the render thread drains

    std::vector<std::unique_ptr<Setting>> m_settings;
};
