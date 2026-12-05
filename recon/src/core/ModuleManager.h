#pragma once
#include "Module.h"
#include <vector>
#include <memory>
#include <unordered_map>
#include <list>
#include <atomic>

class ModuleManager {
public:
    static ModuleManager& get();

    void init();
    void shutdown();

    void onUpdate();
    void onRender();
    // FUN_1400aa0b0 (WH_KEYBOARD_LL; WM_KEYDOWN / WM_KEYUP only) and FUN_1400bb1e0 (called
    // by the WH_MOUSE_LL hook FUN_1400bb340 with M1 -100, M2 -99, M3 -98, X1 0x10000,
    // X2 0x20000).
    void onKeyboard(int vk, bool down);
    void onMouse(int code, bool down);

    template<typename T>
    T* getModule() {
        for (auto& m : m_modules) {
            if (auto* p = dynamic_cast<T*>(m.get()))
                return p;
        }
        return nullptr;
    }

    Module* getModuleByName(const std::string& name);
    const std::vector<std::unique_ptr<Module>>& getModules() const { return m_modules; }

    // The binary's module registry also holds entries that are not modules: the GUI pages and
    // client features. They answer the settings API by id like modules do but are not listed
    // as module cards. Measured on the original exe (requests 2/3/25, one clean run per id;
    // dumps/original_probe/module_ids_original.jsonl, 2026-12-02):
    //   -9 Self Destruct, -8 In-Game GUI, -7 Profiles, -6 Home, -4 Options, -3 Macros,
    //   -2 Hide, -1 Friends, 0 Sync settings  (category 0), 9 Search Blocks (category -2).
    //   -5 and every id below -9 or above 21 are unknown (the original drops the connection).
    const std::vector<std::unique_ptr<Module>>& getFeatures() const { return m_features; }
    Module* featureById(int id);
    // Sync settings (id 0): +0x4f8 busy, FUN_140181580 seconds since the last sync.
    bool syncBusy();
    int  syncSecs();
    void    initFeatures();

    // The original registry entries' own settings (bool/enum scan, same probe).
    BoolSetting* optMiddleclick = nullptr;   // -4 bool 0 "Middleclick friends"
    BoolSetting* optTempDisable = nullptr;   // -4 bool 1 "Temp Disable"
    BoolSetting* optTextGui     = nullptr;   // -4 bool 2 "Text GUI"
    EnumSetting* optMode        = nullptr;   // -4 enum 5 "Mode" {External, Internal}
    BoolSetting* optChroma      = nullptr;   // -4 bool 6 "Chroma Text GUI"
    EnumSetting* optTheme       = nullptr;   // -4 enum 7 "GUI Theme"
    BoolSetting* hideEnabled    = nullptr;   // -2 bool 0 "Enable Hide"
    BoolSetting* sdEnabled      = nullptr;   // -9 bool 0 "Self Destruct bind"
    BoolSetting* igGuiEnabled   = nullptr;   // -8 bool -1 "Enable In-Game GUI" (FUN_140174720);
                                             // in the push, not in the settings API's bool list

    // "global" (id -10): FUN_140032170, built by feature ctor FUN_14017a2f0 and kept at its
    // +0x540 -- not in the registry list, so the settings API cannot reach it (the original
    // drops the connection for -10), but the initial push sends it first. Bools: +0x4f8
    // "Save module states" (idx 0, FUN_14001c1c0, default 0) and +0x500 "Show tooltips" (idx 1,
    // "Shows these", default 1). These are the two bools GUI::renderSyncButton's notes say
    // gate the Sync button's enabled look and its tooltip.
    Module* global() const { return m_global.get(); }
    BoolSetting* saveModuleStates = nullptr;
    BoolSetting* showTooltips     = nullptr;

    // "global" +0x508 (std::list<Module*>) and +0x518: the module states loaded back by
    // FUN_140032530 from "enabled_states" (names resolved over the whole registry with
    // FUN_1400b97f0) and the flag it sets when the key is present. The Home page's "Enabled"
    // grid (FUN_140175b50) clears the flag unless the list is non-empty and nothing is enabled,
    // shows the list instead of the enabled modules while the flag is set, and the
    // "LOAD STATES" button (FUN_140175270) re-enables them.
    std::list<Module*> savedStates;
    bool               savedStatesLoaded = false;

    // manager+0x30 (std::list<Module*>): every entry whose toggle was applied, in enable
    // order. FUN_1400ba0d0 (end of FUN_1400b37e0) appends on enable -- without a duplicate
    // check -- and removes the first match on disable. Read by FUN_140032370 (enabled_states)
    // and FUN_140175b50 (Enabled grid).
    std::list<Module*>& enabledList() { return m_enabled; }
    void onToggleApplied(Module* m);                         // FUN_1400ba0d0

    // FUN_1400b97f0: strcmp of the name (+0x16) over the whole registry vector.
    Module* registryByName(const std::string& name);

    // FUN_1400ba340: registry prune. NOT CALLED in the recon -- its only caller FUN_14019bc20
    // sits under the loader relay (FUN_140154480, not rebuilt; PROTOCOL.md:139), and the
    // +0x219 "keep" flag it tests is only set by FUN_1400b8550, which has no static caller
    // (virtualized code). Calling it with no +0x219 flags would delete every module.
    void pruneRegistry();

    // DAT_1404fcdcf: exit flag set by FUN_1400ab550 (Self Destruct bind, in-GUI close); the
    // original's watcher FUN_1400aa490 ends the process, the recon's main loop leaves.
    std::atomic<bool> exitRequested{ false };

private:
    ModuleManager() = default;
    std::vector<std::unique_ptr<Module>> m_modules;
    std::vector<std::unique_ptr<Module>> m_features;
    std::unique_ptr<Module> m_global;
    std::list<Module*> m_enabled;
};
