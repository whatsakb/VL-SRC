#pragma once
// Feature -4: the GUI's own settings, payload half. Ctor FUN_180027ea0, vtable 0x1801da808
// (26 slots). Overrides: slot 20 onRenderOverlay2D = FUN_1800da950 (the INTERNAL Text GUI),
// slot 25 = scalar-deleting dtor FUN_1800284b0. vtmatrix2's "slot 39" for -4 is an artefact:
// the -4 vtable ends at slot 25 (ASCII follows) and 0x1801da808 + 39*8 is Nametags' slot 1.
#include "../PayloadModule.h"
#include <map>
#include <string>

namespace payload {

class Connection;

class GuiSettings : public PayloadModule {
public:
    GuiSettings();
    void onRenderOverlay2D(JNIEnv* env) override;   // slot 20, FUN_1800da950

    static GuiSettings* instance() { return s_instance; }   // DAT_1802e1c30 + 0x28

private:
    // Settings, per-type idx as built by FUN_180027ea0. Exe names from FUN_14017a470.
    Setting m_middleclick;   // bool 0  "Middleclick friends"
    Setting m_tempDisable;   // bool 1  "Temp Disable"
    Setting m_textGui;       // bool 2  "Text GUI"            (+0x278 = param_1[0x4f])
    Setting m_bool3;         // bool 3  NO exe counterpart in FUN_14017a470 (never synced)
    Setting m_bool4;         // bool 4  NO exe counterpart in FUN_14017a470 (never synced)
    Setting m_mode;          // enum 5  "Mode" {External=0, Internal=1}, child of Text GUI
    Setting m_chroma;        // bool 6  "Chroma Text GUI", child of Text GUI (+0x298)
    static constexpr int kOptExternal = 0;   // *(int*)param_1[0x50]
    static constexpr int kOptInternal = 1;   // *(int*)param_1[0x51]

    // +0x2a0 x, +0x2a4 y, +0x2a8 received, +0x2b8 names: g_textGui (Bridge.h), fed by 1003.
    float m_hue = 0.f;               // +0x2ac (not written by the ctor)
    long long m_lastHueMs = 0;       // +0x2b0, ctor: _Xtime_get_ticks()/10000

    static GuiSettings* s_instance;
};

} // namespace payload
