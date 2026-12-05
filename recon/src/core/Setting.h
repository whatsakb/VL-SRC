#pragma once
#include <string>
#include <vector>
#include <functional>
#include <algorithm>

// Base class mirroring the binary's polymorphic setting objects
struct Setting {
    std::string name;
    std::string description;
    int index = 0;
    // vtable+0x38: child of a BoolSetting — hidden unless that parent is true
    Setting* parentSetting = nullptr;
    // FUN_140022c10(enum, child, option): hidden unless parentEnum's selected
    // option index equals parentEnumOption
    Setting* parentEnum       = nullptr;
    int      parentEnumOption = -1;
    // The ctx the setting's ctor received; it goes into the config key "%s%i%i" (name, ctx,
    // idx) that settings-API replies carry. -1 = the module id (every setting but one).
    // Tracers' "Invisibles" is built with ctx 0 (FUN_14017fd10 0x14017fd95 xor edx,edx); the
    // original exe answers its key as "Invisibles00" (settings-API probe, 2026-12-02).
    int      keyCtx = -1;
    // +0x221: zeroed by the base ctor FUN_140034470, set to 1 by FUN_140170c10 (called from
    // the AimAssist, AutoClicker, RightClicker, Nametags, Options, Reach, Scaffold and
    // Velocity ctors on specific settings). Readers: the registry prune FUN_1400ba340
    // (ModuleManager::pruneRegistry: on an entry whose +0x219 is set, settings with this flag
    // clear are removed; no caller in the recon) and the description tooltip FUN_140034570
    // (shown while client+0x31 is set only for flagged settings). The name undersells the
    // second use. No runtime effect in the recon: the prune is uncalled and client+0x31 is
    // treated as clear.
    bool     keepOnPrune = false;

    Setting(const std::string& n, const std::string& desc = "", int idx = 0)
        : name(n), description(desc), index(idx) {}
    virtual ~Setting() = default;
};

struct BoolSetting : Setting {
    bool value;
    BoolSetting(const std::string& n, bool def = false, const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), value(def) {}
};

// In the binary ints and floats are one class (FUN_140180ba0, vtable 0x1404474a8) with a
// float flag at +0x25a: floats are carried in hundredths over the bridge.
struct FloatSetting : Setting {
    float value, min, max, step;
    FloatSetting(const std::string& n, float def, float mn, float mx, float stp = 0.1f,
                 const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), value(def), min(mn), max(mx), step(stp) {}
};

struct IntSetting : Setting {
    int value, min, max, step;
    // +0x25a: shown as value/100 with two decimals. Set by FUN_140180ba0 (Hitboxes Expand,
    // Nametags Size via its wrapper); the value itself stays raw -- the original serves and
    // accepts Size 100 / Expand 35 unscaled with flag 1 (settings-API probe, 2026-12-02).
    bool floatFlag = false;
    // +0x24c: precision argument of FUN_140180ba0 (0x140180c77); the ctor also builds the
    // format "%.<precision>f" at +0x250 (sprintf "%%.%if", 0x140180c97). Read by the summary
    // FUN_1401812a0 (vtable+0x30) for hundredths settings. 1 for every int setting except
    // Hitboxes Expand (2). dynamic: dumps/original_probe/registry_live_2026-12-03.json (i24c).
    int  precision = 1;
    IntSetting(const std::string& n, int def, int mn, int mx, int stp = 1,
               const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), value(def), min(mn), max(mx), step(stp) {}
};

struct EnumSetting : Setting {
    std::vector<std::string> options;
    int value = 0;
    // false for "GUI Theme" (Options -4, idx 7). In the binary it is not an enum: its ctor
    // FUN_1400333f0 builds a COLOUR setting (base FUN_14001dad0, hue 0) of size 0x650 with the
    // theme index at +0x64c (default 4 = Cobalt in the internal order = display index 1) and
    // +0x648 = DAT_1404e8a50[index], the accent. Request 23 therefore reads colour-object fields
    // and the original answers selected 0, count 0 (dumps/original_probe, 2026-12-02); which
    // field it reads as "selected" is not identified, so the measured 0 is served.
    bool serveOptions = true;
    EnumSetting(const std::string& n, std::vector<std::string> opts, int def = 0,
                const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), options(std::move(opts)), value(def) {}
};

// Team Color — FUN_140022c60 (type 8, vtable 0x140442e98): an enum of the 16 Minecraft chat
// colours drawn as a swatch strip (FUN_140023810). Default = first option.
struct ChatColorSetting : EnumSetting {
    static const unsigned kColors[16];   // DAT_1404ce500 (ABGR)
    ChatColorSetting(const std::string& n, const std::string& desc = "", int idx = 0)
        : EnumSetting(n, { "Dark Red", "Red", "Gold", "Yellow", "Dark Green", "Green", "Aqua",
                           "Dark Aqua", "Dark Blue", "Blue", "Light Purple", "Dark Purple",
                           "White", "Gray", "Dark Gray", "Black" }, 0, desc, idx) {}
};

// Colour — FUN_14001dad0(obj, ctx, idx, hue, name, opacity, saturation, vibrance), type 7,
// vtable 0x140442e40 {render FUN_14001dca0, sub-page FUN_14001e850, save FUN_14001ed90,
// load FUN_14001f030, sync FUN_14001ec70, rainbow tick FUN_14001e710}.
struct ColorSetting : Setting {
    float hue  = 0.f;     // +0x230 degrees 0..360
    float sat  = 1.f;     // +0x234
    float vib  = 1.f;     // +0x238 (HSV value)
    float alpha= 1.f;     // +0x23c "Opacity"
    int   rainbowMode = 0;// +0x240: channel the rainbow tick advances (0 hue, 1 sat, else vib); writer not recovered
    bool  rainbow = false;// +0x644
    ColorSetting(const std::string& n, float h, float o, float s, float v,
                 const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), hue(h), sat(s), vib(v), alpha(o) {}
    void rgb(float& r, float& g, float& b) const;   // FUN_140021cb0
    // FUN_14001e710: while rainbow is on, hue += 0.5 (wraps at 360) or sat/vib += 0.01
    // (wrap at 1); `sync` pushes message 114.
    void rainbowTick();
};

// The 4th Search entry: FUN_1400bb150, a nameless wrapper setting (ctx/idx 100, vtable
// 0x140443350, base save = null, so never written to "components") around the "Search
// Blocks" feature (FUN_14016c8c0, id 9; the block list is SearchBlocks). It renders the
// feature's "Edit Blocks" button (vtable+0x68, FUN_14016cb40); the page is FUN_14016deb0.
struct BlockListSetting : Setting {
    BlockListSetting(const std::string& n, int idx) : Setting(n, "", idx) {}
};

// Group container -- ctor FUN_140025dc0(obj, name, ctx, idx, list), object size 0x638, vtable
// 0x140442f18 {[0] draw FUN_140025f80, [1] sub-page FUN_1400264a0, [2] save = base
// FUN_140034690 (null JSON), [3] load = base FUN_1400346d0, [4] sync FUN_140002930 (no-op),
// [6] +0x30 summary FUN_140004060 (no-op)}. The base ctor FUN_140034470 leaves the type (+8)
// at 0, so FUN_1400b7f20 puts it only in the all-settings list +0x490 (not the bool/int/
// whitelist lists): never pushed, saved, or found by the settings API.
// FUN_140025dc0: +0x630 = new vector of the list's settings, and each child's +0x228 (the
// recon's parentSetting, the same field setChild FUN_14001c090 writes) = the group;
// +0x230 = sprintf("Configure%s%i", name, idx) -- the button's ImGui id.
struct GroupSetting : Setting {
    std::vector<Setting*> children;   // +0x630
    GroupSetting(const std::string& n, int idx) : Setting(n, "", idx) {}
};

// Dual-handle range slider (min value .. max value within [lo, hi])
// Mirrors FUN_140164850 "range" setting type used for CPS, Distance, etc.
struct RangeSetting : Setting {
    float lo, hi;       // current [low, high] values
    float absMin, absMax; // global bounds
    // FUN_140164850 param 10 -> +0x238: display flag ("%.2f" and /100 in the row FUN_140164c50).
    // Set for AimAssist Distance and Reach. The inner halves ("<name>" idx, "<name>max" idx+500,
    // vtable 0x140446910) save (int)(v*1000) (FUN_140165470) and load v/1000 (FUN_140165490)
    // regardless of this flag.
    bool  hundredths = false;
    // FUN_140164850 param 11: decimal count, itoa'd into +0x339 and passed to both inner
    // settings (+0x24c). Used only by the summary FUN_140165150. 2 for every caller except
    // AimAssist Distance and WTap Active distance (1).
    int   precision = 2;
    // +0x230 (ctor FUN_140164850 zeroes it; setter FUN_14017c9e0, only caller the Reach ctor
    // FUN_14017ca00 with "Misplace"): while this bool is on, the draw FUN_140164c50 draws only
    // the inner low setting (+0x340, named "%s" = the range name) via its vtable[0] =
    // FUN_140180fc0 (the int-setting row) and returns (0x140164c76..0x140164cbe).
    Setting* singleGate = nullptr;
    RangeSetting(const std::string& n, float defLo, float defHi,
                 float mn, float mx,
                 const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), lo(defLo), hi(defHi), absMin(mn), absMax(mx) {}
};

struct ItemWhitelistSetting : Setting {
    std::vector<std::string> items;   // +0x4b8
    bool enabled = false;             // +0x4d0 (FUN_140029c20); sent by messages 111 / 22
    std::string text;                 // +0x350; request 21 answers the setting NAME (probe 2026-12-02)
    // +0x3b4: the editor's "Add Item" input buffer, 0x20 bytes, zeroed by the ctor FUN_1400280c0.
    char input[0x20] = {};
    ItemWhitelistSetting(const std::string& n, std::vector<std::string> defaults = {},
                         const std::string& desc = "", int idx = 0)
        : Setting(n, desc, idx), items(std::move(defaults)) {}
};
