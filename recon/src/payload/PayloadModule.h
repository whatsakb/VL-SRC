#pragma once
// Reconstruction of the payload-side module base class (LiteDLL.dll).
// Provenance: PAYLOAD_UNDERSTANDING.md sections 12, 15, 17.
//
// Object layout recovered from the base ctor FUN_1800277a0(obj, id):
//   +0x000  vtable
//   +0x008  enabled flag (byte)        <- dispatchers test this before calling any hook
//   +0x00a  name        char[0x100]    <- filled at runtime from settings-API opcode 2
//   +0x10a  description char[0x100]    <- opcode 3
//   +0x20c  module id (== the exe's `ctx`, the join key between the two halves)
//   +0x218..+0x270 zeroed
//
// Vtable slots are Forge event hooks; each handler iterates the module container and calls
// the slot ONLY on enabled modules. Base Module vtable is 26 slots; subclasses extend it.
// Slots 16/23/24/25 are base-class virtuals (not events), overridden by all 21 modules.
//
// Slots 26-32 are not one group but an inheritance CHAIN:
//   26-29  {AutoClicker, AimAssist, ESP, RightClicker}  (4) -- a shared base
//   30-31  {AutoClicker, AimAssist, RightClicker}       (3) -- ESP branches off
//   32     {AutoClicker, RightClicker}                  (2) -- the clicker pair at the leaf
//
// Slot 13 is a separate, ORTHOGONAL grouping, shared by
// {AutoClicker, AimAssist, Reach, Fullbright 0xd, RightClicker}; it adds Reach and Fullbright, so it cuts
// across the chain above. Dispatched by FUN_180029110. Slot 0 is overridden by AimAssist
// alone. Neither dispatcher has a direct caller: both are registered as handler pointers
// in the Forge event map (FUN_1801597b0), so their triggering events are unresolved.
//
// It is NOT a combat hook -- Fullbright overrides it. Likely a frequent/per-frame callback;
// its Forge event is unresolved.

#include "Jni.h"
#include <string>
#include <vector>

namespace payload {

class Setting;

class PayloadModule {
public:
    explicit PayloadModule(int id) : m_id(id) {}
    virtual ~PayloadModule() = default;                   // slot 25 (per-module)

    // --- lifecycle. The toggle handler (message 101, FUN_18015ce20) calls, on enable,
    //     slot 2 then slot 1(env); on disable, slot 4 then slot 3(env); then writes +0x008.
    //     Slots 2/4 take no JNIEnv (WTap: slot 2 FUN_1800ecd90 sets DAT_1802d6f07 = 1 and
    //     starts the worker thread; slot 4 FUN_1800ecdd0 is `DAT_1802d6f07 = 0; ret`).
    //     Slot 2/4 overriders: AutoClicker, Throwpot, Refill, WTap, RightClicker, Blink.
    //     Slot 1/3 overriders: not yet surveyed.
    virtual void onEnableJni(JNIEnv*) {}   // slot 1
    virtual void onEnable() {}             // slot 2
    virtual void onDisableJni(JNIEnv*) {}  // slot 3
    virtual void onDisable() {}            // slot 4

    // --- Forge event hooks, named from the dispatcher FUN_1801597b0 -------------------
    // slot 5  <- MouseEvent (legacy, < 0x1a) / InputEvent$ClickInputEvent (> 0x22)
    virtual void onMouseEvent(JNIEnv*) {}
    // slot 6  <- LivingEvent$LivingUpdateEvent, pre-filtered to the LOCAL player
    virtual void onLivingUpdate(JNIEnv*) {}
    // slot 7  <- container renderAll (FUN_180029090); GL colour reset to 1,1,1,1 after
    virtual void onRender3D(JNIEnv*, void* ctx) { (void)ctx; }
    // slot 0  <- the app's own tick thread (app vtable 0x1801dee28[0] FUN_180171d00 ->
    //            thread FUN_180171c30): every ~1 ms, on enabled modules, while the app's
    //            running flag (+0x31) is set. Only AimAssist overrides it.
    virtual void onSlot0(JNIEnv*) {}
    // slots 10/11 <- TickEvent$ClientTickEvent, phase START (10) / END (11)  [variant B,
    //                FUN_1801014c0 -> FUN_1801001e0 / FUN_180100230]
    virtual void onClientTick(JNIEnv*) {}
    virtual void onClientTick2(JNIEnv*) {}
    // slot 12 <- TickEvent$PlayerTickEvent, phase START, event.player == the local player
    //            (FUN_180101170 -> FUN_180100280). No module in the mapped set overrides it.
    virtual void onPlayerTick(JNIEnv*, jobject event) { (void)event; }
    // slot 13 <- TickEvent$RenderTickEvent phase START, only while a player exists
    //            (FUN_180101320 -> container vtable[2] FUN_180029110, variant B container
    //            vtable 0x1801da800). RESOLVED 2026-12-02.
    virtual void onRenderTickStart(JNIEnv*) {}
    // slot 14 <- TickEvent$RenderTickEvent phase END (FUN_1801002e0)
    virtual void onRenderTick(JNIEnv*) {}
    // slot 19 <- RenderLivingEvent$Specials$Pre (legacy) / RenderNameplateEvent (modern)
    //            (FUN_180101140 -> FUN_180100330). No module in the mapped set overrides it.
    virtual void onRenderLiving(JNIEnv*, jobject event) { (void)event; }
    // slot 16 <- the WSASend detour (Blink only overrides it; base FUN_180015cf0 returns 0):
    //            true = hold this outgoing packet.
    virtual bool holdOutgoing() const { return false; }
    // slot 18 <- vanilla mode's profiler instrumentation (FUN_180155f90, registered from
    //            FUN_1801566d0; VanillaEvents.cpp): the section name, for every
    //            startSection. On vanilla the profiler sections also drive slots 6/10/11/13/
    //            14/20 (see VanillaEvents.cpp); on Forge those come from Events.cpp.
    virtual void onProfilerSection(JNIEnv*, const char* section) { (void)section; }
    // slot 23 <- the WSARecv detour (Blink only): may block the receiving thread.
    virtual void onReceive() {}
    // slot 20 <- RenderGameOverlayEvent$Post, bracketed by glGetFloatv(GL_MODELVIEW_MATRIX)
    //            + glTranslated by FUN_180028e20
    virtual void onRenderOverlay2D(JNIEnv*) {}

    int  id() const { return m_id; }
    bool enabled() const { return m_enabled; }
    const std::string& name() const { return m_name; }
    void setEnabled(bool on) { m_enabled = on; }
    const std::string& description() const { return m_description; }
    // Filled by the in-game GUI's first-frame sync (FUN_180027850, settings-API 2 / 3 / 25).
    void setName(const std::string& n) { m_name = n; }
    void setDescription(const std::string& d) { m_description = d; }
    // +0x214: settings-API 25's reply. The GUI uses it as the category window index
    // (0 "Combat", 1 "Render", 2 "Utility", FUN_18016f100). Exe side: module +0x4a8, the same
    // category index its own GUI filters tabs by (0x140177fbc). Resolved 2026-12-02.
    int  category() const { return m_category; }
    void setCategory(int c) { m_category = c; }
    // +0x009: the GUI's "settings expanded" flag (toggled by the "+"/"-" button).
    bool expanded() const { return m_expanded; }
    void setExpanded(bool e) { m_expanded = e; }
    // +0x210: the module's colour in the text-GUI array list, written by message 1003; the
    // list (feature -4 slot 20, FUN_1800da950) skips modules whose value is 0.
    unsigned listColor() const { return m_listColor; }
    void setListColor(unsigned c) { m_listColor = c; }
    // The original keeps per-type lists (+0x218 ints, +0x230 bools, read by messages 102 /
    // 103); here one list, filtered by Setting::type.
    const std::vector<Setting*>& settings() const { return m_settings; }

protected:
    void addSetting(Setting* s) { m_settings.push_back(s); }  // FUN_180017590

    int                   m_id;                  // +0x20c
    unsigned              m_listColor = 0;       // +0x210
    bool                  m_enabled = false;     // +0x008
    bool                  m_expanded = false;    // +0x009 (GUI only)
    int                   m_category = 0;        // +0x214 (GUI only)
    std::string           m_name;                // +0x00a, fetched from the exe
    std::string           m_description;         // +0x10a, fetched from the exe
    std::vector<Setting*> m_settings;
};

// Payload-side setting. Mirrors the exe's system but with its own type tags (1-4 only; it
// does NOT reuse the exe's Color=7/enum=8 numbering).
//   +0x008 type tag   +0x00c name[0x100]   +0x10c key[0x100]
//   +0x20c idx        +0x218 parent (child link)
//   +0x23c int value  +0x240 bool value
class Setting {
public:
    enum Type { Int = 1, Bool = 2, Range = 3, Type4 = 4,
                // Recon-only tags. The original keeps these in separate per-module lists
                // instead of tagging them: +0x248 whitelists, +0x260 enums AND colours.
                Enum = 100, Color = 101, Whitelist = 102 };

    int   idx    = 0;       // +0x20c

    // --- in-game GUI state (FUN_18016eea0 & co). Filled by the settings-API sync requests
    //     the GUI sends on its first frame (4 bool, 5 int, 21 whitelist, 23 enum, 26 colour).
    std::string name;       // +0x00c  label / format source
    std::string key;        // +0x10c  ImGui ID; "-" when the exe has no such setting
    int   minV = 0, maxV = 0;   // Int: +0x228 / +0x22c (x100 when floatFlag)
    bool  floatFlag = false;    // Int: +0x230; Range: +0x228 (the ctor's flag)
    float fDisp = 0.f;          // Int: +0x234 slider value (float mode / range inner)
    int   iDisp = 0;            // Int: +0x238 slider value (int mode)
    bool  rangeInner = false;   // vtable 0x1801de968 (range halves) instead of 0x1801d9b80
    int   colorMode = 0;        // Colour: +0x228, which of h/s/v the slider edits (0/1/2)
    bool  wlPopupOpen = false;  // Whitelist: +0x220, this is the open "Side" editor
    bool  wlRefocus = false;    // Whitelist: +0x229, refocus the input next frame
    char  wlInput[0x20] = {};   // Whitelist: +0x248 (InputText capacity 0x14)
    char  wlFilter[0x100] = {}; // Whitelist: ImGuiTextFilter +0x268
    // Enum children: the required option per child (+0x240 map). Nothing in the recon sets it.
    int   parentOption = -1;

    // vtable slot 5. Int (FUN_1801638d0): +0x23c = v; float mode -> +0x234 = v / 100, else
    // +0x238 = v. Range half (FUN_180164960): +0x23c = v; +0x234 = v / 1000.
    void setIntValue(int v) {
        iValue = v;
        if (rangeInner) fDisp = static_cast<float>(v / 1000.0);
        else if (floatFlag) fDisp = static_cast<float>(v / 100.0);
        else iDisp = v;
    }
    Type  type   = Int;     // +0x008
    int   iValue = 0;       // +0x23c
    bool  bValue = false;   // +0x240
    Setting* parent = nullptr;  // +0x218 -- hidden unless parent is on

    // Colour only: HSVA floats at +0x22c hue, +0x230 sat, +0x234 value, +0x238 alpha.
    float h = 0, s = 0, v = 0, a = 0;

    // Colour only: +0x23c rainbow (shares the int-value slot). Written by message 114.
    bool rainbow = false;

    // Enum only: +0x264 selected index, +0x258 option strings, +0x250 = options[selected].
    // Written by message 112.
    int selected = 0;
    std::vector<std::string> options;

    // Item whitelist only: +0x228 enabled, +0x230 lower-cased items. Written by message 111.
    bool wlEnabled = false;
    std::vector<std::string> items;

    // Range only: the two inner Int settings (+0x230 lo, +0x238 hi). Hooks read them as
    // *(int*)(*(range+0x230) + 0x23c) -- e.g. WTap's Active distance, AimAssist's Distance.
    Setting* rangeLo = nullptr;
    Setting* rangeHi = nullptr;
    int loValue() const { return rangeLo ? rangeLo->iValue : 0; }
    int hiValue() const { return rangeHi ? rangeHi->iValue : 0; }
};

// FUN_1801645e0: a Range allocates two inner Int settings at idx and idx+500, matching the
// exe's "<name>" / "<name>max" convention. With floatFlag==0 the bounds are stored x1000.
void makeRange(Setting* s, int idx, int lo, int hi, bool floatFlag);

} // namespace payload
