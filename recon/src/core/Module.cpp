#include "Bridge.h"
#include "Module.h"
#include "ModuleManager.h"
#include <cmath>

Module::Module(const std::string& name, Category category, int defaultKey)
    : m_name(name), m_displayName(name), m_category(category), m_key(defaultKey) {}

void Module::setEnabled(bool enabled) {
    if (m_enabled == enabled) return;
    m_enabled = enabled;
    if (m_enabled)
        onEnable();
    else
        onDisable();
}

void Module::toggle() {
    setEnabled(!m_enabled);
}

// FUN_1400b3b30 (vtable+0x38). UNSURE: its body is virtualized (FUN_140e1aeb6 ->
// FUN_1405ccc21). That it appends a heap {enabled, fromKey} pair to +0x478 is inferred from
// the drain FUN_1400b37e0, which reads byte 0 / byte 1 of each node and frees it with size 2
// (thunk_FUN_140287270(node, 2)). Any extra test inside the VM is not known.
// RECON: the lock (hook threads queue, the render thread drains; none is visible in the drain).
void Module::queueToggle(bool enabled, bool fromKey) {
    std::lock_guard<std::mutex> lk(m_toggleLock);
    m_pendingToggles.push_back({ enabled, fromKey });
}

// FUN_1400b37e0
void Module::processToggles() {
    std::vector<ToggleRequest> pending;
    {
        std::lock_guard<std::mutex> lk(m_toggleLock);
        pending.swap(m_pendingToggles);
    }
    for (const ToggleRequest& r : pending) {
        // (The "Enable ..." gate of Hide / In-Game GUI / Self Destruct is applied when the
        // request is queued -- FeatureEntry::queueToggle -- not here.)
        // A keybind-only module clicked in the GUI only shows its hint (FUN_1400b7ee0);
        // the binary reads the bind at +0x348 to pick it.
        if (m_keybindOnly && !r.fromKey) {
            warnType = m_key == 0 ? 1 : 2;
            warnTick = GetTickCount();
            break;
        }
        // module+0x15 (m_noSync) suppresses the message; see Module.h for where it is set.
        // In FUN_1400b37e0 the keybind-only `break` sits INSIDE the +0x15 == 0 branch, so an
        // entry with both +0x14 and +0x15 set (Hide FUN_140173f90, Self Destruct
        // FUN_14017dad0) does apply its key toggles locally.
        if (!m_noSync) {
            if (Connection* c = Bridge::main()) {   // RECON guard: no main connection yet
                c->sendInt(101);
                c->sendInt(m_id);
                c->sendLine(r.enabled ? "1" : "0");
                c->sendLine(r.fromKey ? "1" : "0");
                // A key-triggered request waits for the in-game side to accept it (non-zero).
                if (r.fromKey && c->recvInt() == 0 && !m_keybindOnly)
                    break;                   // FUN_1400b3680 only refreshes the bind label
            }
            if (m_keybindOnly) break;        // the action itself runs in game; never applied here
        }
        // FUN_1400b3680 (bind label refresh: the recon builds the label when drawing), then
        // +0x216 = state and vtable+0x18 (enable) / +0x20 (disable) -- unconditionally, even
        // when the state does not change -- then FUN_1400ba0d0 updates the manager's enabled
        // list (manager+0x30).
        m_enabled = r.enabled;
        if (m_enabled) onEnable();
        else           onDisable();
        ModuleManager::get().onToggleApplied(this);
    }
}

BoolSetting* Module::addBool(const std::string& n, bool def,
                              const std::string& desc, int idx) {
    auto s = std::make_unique<BoolSetting>(n, def, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

FloatSetting* Module::addFloat(const std::string& n, float def, float mn, float mx,
                                float step, const std::string& desc, int idx) {
    auto s = std::make_unique<FloatSetting>(n, def, mn, mx, step, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

IntSetting* Module::addInt(const std::string& n, int def, int mn, int mx,
                            int step, const std::string& desc, int idx) {
    auto s = std::make_unique<IntSetting>(n, def, mn, mx, step, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

EnumSetting* Module::addEnum(const std::string& n, std::vector<std::string> opts,
                              int def, const std::string& desc, int idx) {
    auto s = std::make_unique<EnumSetting>(n, std::move(opts), def, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

ColorSetting* Module::addColor(const std::string& n, int idx, float hue, float opacity,
                               float sat, float vib) {
    auto s = std::make_unique<ColorSetting>(n, hue, opacity, sat, vib, "", idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

ChatColorSetting* Module::addChatColor(const std::string& n, const std::string& desc, int idx) {
    auto s = std::make_unique<ChatColorSetting>(n, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

BlockListSetting* Module::addBlockList(const std::string& n, int idx) {
    auto s = std::make_unique<BlockListSetting>(n, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

// FUN_140025dc0: base ctor FUN_140034470(obj, name, ctx, idx); for each list entry, entry+0x228
// = group and push into the +0x630 vector (FUN_14001cbb0). The "Configure%s%i" id (+0x230) is
// built where it is used (GUI renderSetting). Registration (FUN_1400b7f20) is the caller's
// order: this appends like every other add*.
GroupSetting* Module::addGroup(const std::string& n, int ctx, int idx, std::vector<Setting*> children) {
    auto s = std::make_unique<GroupSetting>(n, idx);
    auto* p = s.get();
    p->keyCtx = ctx;
    for (Setting* c : children) {
        c->parentSetting = p;          // child+0x228 = group
        p->children.push_back(c);      // +0x630
    }
    m_settings.push_back(std::move(s));
    return p;
}

const unsigned ChatColorSetting::kColors[16] = {
    0xff0001bd, 0xff3f3ffd, 0xff32a2d7, 0xff3efefe, 0xff04bf00, 0xff3efd40, 0xfffeff3e, 0xffbdbe00,
    0xffbb0101, 0xffff403d, 0xffff3ffe, 0xffbe00be, 0xffffffff, 0xffaaaaaa, 0xff555555, 0xff000000,
};

void ColorSetting::rgb(float& r, float& g, float& b) const {
    float c = vib * sat;
    float hp = (float)fmod((double)hue / 60.0, 6.0);
    float x = (float)((double)c * (1.0 - fabs(fmod(hp, 2.0) - 1.0)));
    float m = vib - c;
    if      (hp >= 0.f && hp < 1.f) { r = c; g = x; b = 0; }
    else if (hp >= 1.f && hp < 2.f) { r = x; g = c; b = 0; }
    else if (hp >= 2.f && hp < 3.f) { r = 0; g = c; b = x; }
    else if (hp >= 3.f && hp < 4.f) { r = 0; g = x; b = c; }
    else if (hp >= 4.f && hp < 5.f) { r = x; g = 0; b = c; }
    else if (hp >= 5.f && hp < 6.f) { r = c; g = 0; b = x; }
    else                            { r = 0; g = 0; b = 0; }
    r += m; g += m; b += m;
}

void ColorSetting::rainbowTick() {
    if (!rainbow) return;
    float* v = rainbowMode == 0 ? &hue : rainbowMode == 1 ? &sat : &vib;
    *v += rainbowMode == 0 ? 0.5f : 0.01f;
    if ((float)(rainbowMode == 0 ? 0x168 : 1) <= *v) *v = 0.0f;
}

RangeSetting* Module::addRange(const std::string& n, float defLo, float defHi,
                               float mn, float mx,
                               const std::string& desc, int idx) {
    auto s = std::make_unique<RangeSetting>(n, defLo, defHi, mn, mx, desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}

ItemWhitelistSetting* Module::addWhitelist(const std::string& n,
                                            std::vector<std::string> defaults,
                                            const std::string& desc, int idx) {
    auto s = std::make_unique<ItemWhitelistSetting>(n, std::move(defaults), desc, idx);
    auto* p = s.get();
    m_settings.push_back(std::move(s));
    return p;
}
