#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>

struct ImFont;
struct ImGuiContext;
class Module;
struct Macro;
struct Profile;
struct Setting;
struct SearchBlock;
struct ItemWhitelistSetting;

// The binary has two separate render targets (verified):
//  * FUN_1401991f0 — the ClickGUI is an ordinary top-level window (Dear ImGui 1.77 WIP on
//    GLFW/OpenGL). It receives normal input.
//  * FUN_140027430 — the visuals overlay over the game is permanently click-through
//    (WS_EX_LAYERED|WS_EX_TRANSPARENT). Its only interactive element is the Text GUI,
//    dragged by polling the mouse (FUN_140152560).
// We reproduce both with Win32 + WGL + ImGui (one ImGui context per window).
class GUI {
public:
    static GUI& get();

    // FUN_1401991f0 (first half): creates the ClickGUI window with its own GL + ImGui
    // context, fonts and textures, then the size / chrome setup (0x14019a1dd-0x14019a235).
    // Called at startup: the same window shows the startup screens (FUN_1401945b0) until
    // the startup flag DAT_1404ce548 is cleared (LoadingScreen::active()).
    bool initWindow();
    // Creates the overlay ImGui context (on the overlay's current GL context).
    void init(HWND overlay, HWND game);
    void renderOverlay();   // call between Renderer::beginFrame/endFrame
    // FUN_140152560: the External Text GUI, drawn by its overlay feed (TextGuiFeed::draw).
    void renderHUD();
    void renderWindow();    // renders + presents the ClickGUI window
    void shutdown();

    bool isVisible() const;
    void setVisible(bool v);
    void toggle() { setVisible(!isVisible()); }

    HWND getWindow() const { return m_guiHwnd; }
    std::vector<Module*>& favorites() { return m_favorites; }   // manager list +0x18

    void onKey(int vkey);

    // The Options-page binds are the registry entries' own +0x348 (In-Game GUI -8, Hide -2,
    // Self Destruct -9); these forward to them (used by the config stand-in keys).
    int  getBindGuiKey()    const;
    int  getBindHideKey()   const;
    int  getBindCloseKey()  const;
    void setBindGuiKey(int v);
    void setBindHideKey(int v);
    void setBindCloseKey(int v);

    // GUI config settings (from FUN_14017a470)
    // Defaults: FUN_14017a470 passes 0 as the default byte (stored at +0x248) for every bool.
    bool  m_textGui        = false;   // "Text GUI" idx=2, default OFF
    bool  m_chromaTextGui  = false;   // "Chroma Text GUI" idx=6, default OFF, child of Text GUI
    // "Mode" enum {"External","Internal"} idx=5, child of Text GUI; 0=External (default), 1=Internal
    int   m_textGuiMode    = 0;
    // Text GUI position. The binary stores these as ints (obj+0x18/+0x1c) in game-window
    // client pixels; kept as float here only for the config parser.
    float m_textGuiX       = 2.0f;
    float m_textGuiY       = 0.5f;

    bool  m_middleclickFriends = false;  // "Middleclick friends" idx=0, default OFF
    bool  m_tempDisable        = false;  // "Temp Disable" idx=1, default OFF
    // "GUI Theme" idx=7, display order: Cherry, Cobalt, Mint, Gold, Fire, Watermelon, Amethyst.
    // FUN_1400333f0 defaults to internal index 4, which is Cobalt = display index 1.
    int   m_guiTheme       = 1;       // 1=Cobalt (blue) default

    // Animator, literal translation of:
    //   FUN_140013880 ctor (this, from, to, double speed, startAtTo, linear):
    //     value(+0x10) = startAtTo ? to : from; target(+0x20) = prev(+0x21) = startAtTo;
    //     linear(+0x23); if linear: speed = (to - from) / speed.
    //   FUN_1400137e0 get(target): if prev != target { changed(+0x22) = 1; target = prev = target; }
    //     return (int)value.
    //   FUN_1400135b0 manager tick (called from FUN_14007ca80 with (int)io.Framerate each GUI
    //     frame): every >= 10 ms (FUN_140183530 / FUN_140183510) FUN_1400136a0 runs once per
    //     animator: only while changed: fps = min(fps, 100); d = (int)(100 / fps) * speed;
    //     target: if (v < to && v != to) v += d; if (v >= to) { v = to; changed = 0; }
    //     else  : if (from < v) v -= d;            if (v <= from) { v = from; changed = 0; }
    // The original keeps every animator in a global map (FUN_140013500) and steps them all in the
    // tick; here the ticks are counted globally (s_ticks = sum of (int)(100/fps)) and each
    // animator applies the ticks it has not seen yet when get() is called, BEFORE taking the new
    // target — the same order as tick-then-get in the original (motion is monotone and clamped,
    // so applying n ticks at once gives the same value).
    struct Anim {
        float  from = 0, to = 0;
        double speed = 8, v = 0;
        bool   init = false, startAtTo = false, linear = true;
        bool   target = false, changed = false;
        long long seen = 0;
        Anim() = default;
        Anim(float f, float t, double s, bool startTo, bool lin = true)
            : from(f), to(t), speed(lin ? (t - f) / s : s), v(startTo ? t : f), init(true),
              startAtTo(startTo), linear(lin), target(startTo), seen(s_ticks) {}
        float step(bool tgt);                       // FUN_1400137e0 (value as float)
        int   get(bool tgt) { return (int)step(tgt); }
        // FUN_140013830: (float)get(tgt) / (float)(int)to.
        float norm(bool tgt) { return (float)get(tgt) / (float)(int)to; }
        bool  done(bool tgt) const { return v == (tgt ? to : from); }
        // FUN_140174e70: v == (current target ? to : from) (target = +0x20).
        bool  finished() const { return v == (target ? (double)(int)to : (double)(int)from); }
        // +0x24: cleared by the ctor, set by the tick FUN_1400136a0 whenever it runs on an
        // animator whose +0x22 "changed" flag is set (i.e. once it has started moving).
        bool  moved = false;
        static void tickAll(int fps);              // FUN_1400135b0
        static long long s_ticks;
    };

private:
    GUI() = default;

    bool createGuiWindow();
    static LRESULT CALLBACK guiWndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK chromeWndProc(HWND, UINT, WPARAM, LPARAM);   // FUN_140198ed0
    void applyChrome();                                                  // FUN_140199050

    // ---- Startup screens (drawn in the ClickGUI window while LoadingScreen::active()) ----
    void renderStartup();        // FUN_1401945b0 logo, stage dots, issue texts, sub-screens
    void renderFindMc();         // FUN_140194190 "findmc" Minecraft picker
    bool mcButton(unsigned pid); // FUN_140193e60 one picker entry

    void applyTheme();

    // ---- ClickGUI (one function per original render routine) ----
    void renderFrame();          // FUN_1401983a0 background, header, header2
    void renderTabs();           // FUN_140196500 page tabs + "settings" bar
    void renderHomePage(bool inputs);  // FUN_140178bb0 → FUN_140177ba0
    void renderCategories(bool inputs);// FUN_140176ee0 (+ watermark)
    void renderEnabledGrid();    // FUN_140175b50
    void renderModules(bool inputs);   // FUN_140177ba0 "modules" window
    void renderFavoritesEdit(int x, int w); // FUN_1401776c0
    int  moduleCard(Module* m, bool editMode, bool dim, bool open); // FUN_14007fe20
    void renderSettingsPanel();  // FUN_140178390 + FUN_140197390
    void renderOptionsPage();    // FUN_1401957e0 (Settings icon → "Options")
    void openModule(Module* m);  // FUN_1401750a0
    void renderSyncButton();     // FUN_140181a20 (feature 0, vtable+0x68)
    bool bindFeature(const char* boolName, bool* enabled, int* key, bool* waiting, const char* id); // FUN_140174120 & co.
public:
    void pullOptionSettings();   // registry entry settings -> GUI fields
    void pushOptionSettings();   // GUI fields -> registry entry settings (after config load)
private:
    void renderFriendsPage(bool inputs);   // FUN_1400308d0
    void renderMacrosPage(bool inputs);    // FUN_1400ae8c0
    int  macroRow(Macro* m);               // FUN_1400ad100
    void renderProfilesPage(bool inputs);  // FUN_1401631d0
    int  profileTile(Profile* p, unsigned flags); // FUN_14015ff70
    bool renderSetting(Setting* s);   // vtable[0] of each setting type
    // Second slide-out panel (FUN_140178a50) showing a setting's page (vtable+8): colour
    // sliders (FUN_14001e850) or the Search Blocks editor (FUN_14016deb0).
    void openSubPanel(Setting* s);    // FUN_140178d10
    void renderSubPanel();            // FUN_140178a50
    bool renderBlocksPage();          // FUN_14016deb0
    bool renderWhitelistPage(ItemWhitelistSetting* w);   // FUN_140028900 (whitelist vtable [1])
    int  blockRow(SearchBlock* b);    // FUN_14016cfd0
    std::string moduleSummary(Module* m, int maxWidth); // FUN_1400b7ad0

    HWND  m_overlay   = nullptr;
    HWND  m_game      = nullptr;

    // ClickGUI window (FUN_1401991f0)
    HWND  m_guiHwnd   = nullptr;
    HDC   m_guiDC     = nullptr;
    HGLRC m_guiRC     = nullptr;
    ImGuiContext* m_guiCtx     = nullptr;
    ImGuiContext* m_overlayCtx = nullptr;

    // "Enable In-Game GUI" bind (config key "bindgui"): toggles registry entry -8 "In-Game
    // GUI" (id VERIFIED by the original exe's settings API, 2026-12-02).
    // Payload side (2026-12-02, likely but not id-proven): feature id -8 in LiteDLL.dll is the
    // in-game GUI. Its client-tick hook FUN_180022f70 (variant B, versions < 0x1a only) calls
    // Minecraft.setIngameNotInFocus when no screen is open, otherwise saves and clears
    // GuiScreen.allowUserInput, and once installs a SwapBuffers detour (FUN_18016df30) that
    // draws the GUI with GL each frame. So the exe-side action is most likely just toggling
    // feature -8 (message 101), with the GUI drawn in-game, not a local window. The exe
    // ctor FUN_140174720 (bool idx -1, feature+0x11 = 1) cannot confirm the id: it is passed
    // in by the virtualized registration.
    // The bind keys/wait flags themselves live on the registry entries (+0x348 / +0x34c);
    // the base ctor FUN_1400b1ee0 zeroes +0x348 and FUN_140174720 sets no key, so In-Game GUI
    // starts unbound (the recon's former VK_RSHIFT default had no evidence).
    bool m_bindHideEnabled = false; // "Enable Hide" bool (FUN_140173f90), default OFF
    bool m_bindGuiEnabled   = false; // "Enable In-Game GUI" bool (FUN_140174720), default OFF
    bool m_bindCloseEnabled = false; // "Self Destruct bind" bool (FUN_14017dad0), default OFF
    float m_syncAngle = 0.0f;        // DAT_1404fe28c
    DWORD m_lastSync  = 0;           // Sync feature +0x500 (ctor: now - 60000)
    bool  m_syncInit  = false;
    DWORD m_syncTimer = 0;                // Sync feature +0x508: 25-ms spin timer

    int  m_prevTheme        = -1;  // tracks last applied theme to detect changes

    // ---- ClickGUI state (globals in the binary) ----
    bool    m_sidebar      = true;     // DAT_1404ce54a: categories shown / settings panel hidden
    int     m_category     = -1;       // DAT_1404d8e38: -1 Favorites, 0 Combat, 1 Render, 2 Utility
    int     m_hoverCategory= -2;       // DAT_1404e8fe8
    Module* m_openModule   = nullptr;  // DAT_1404fd4b0: module whose settings panel is open
    Setting* m_subPanel    = nullptr;  // DAT_1404fd4b8: setting whose page is in the sub-panel
    bool    m_subClosed    = true;     // DAT_1404ce54b
    bool    m_focusSettings= false;    // DAT_1404fcff9: focus the settings panel next frame
    char    m_blockInput[32] = {};     // DAT_1404fe250
    bool    m_blocksDirty  = false;    // DAT_1404fe248
    bool    m_optionsOpen  = false;    // DAT_1404fcfff: "Options" page (Settings icon)
    bool    m_favEdit      = false;    // DAT_1404fcff8: favorites edit (reorder/delete) mode
    bool    m_favHovered   = false;    // DAT_1404fe278
    int     m_page         = 0;        // selected tab (feature +0x10)
    int     m_hoverPage    = -1;       // DAT_1404fe298
    int     m_panelExtra   = 0;        // module+0x460: settings panel grows up to 120 px
    Module* m_gridHover    = nullptr;
    bool    m_profPublicView   = false; // DAT_1404fdc7e: scrolled into the public section
    bool    m_profScrollTop    = false; // DAT_1404fdc7c
    bool    m_profScrollPublic = false; // DAT_1404fdc7d
    bool    m_profSearchActive = false; // DAT_1404fdc7b  // DAT_1404fe280
    std::vector<Module*> m_favorites;  // feature list +0x18; owner = Home page (ctor FUN_140174fd0 sets DAT_1404fd4a0)
    // FUN_140175b50 / FUN_140175270 statics.
    bool    m_gridExpanded  = false;   // DAT_1404fe279 ("expand_" / "Contract")
    bool    m_gridNoReload  = false;   // DAT_1404fe27a: read only, no static writer (UNSURE: 0x140176e52)
    bool    m_reloadAnim    = false;   // DAT_1404fe28a: LOAD STATES accepted, grid fade-out runs
    bool    m_reloadClicked = false;   // DAT_1404fe28b: LOAD STATES clicked (never cleared)
    bool    m_gridFadeIn    = false;   // DAT_1404fe288: fade-in after re-enabling
    bool    m_reloadHover   = false;   // DAT_1404fe289: LOAD STATES hovered last frame
    bool    renderLoadStates();        // FUN_140175270

    struct ModState {
        // module+0x228, built in the base ctor's VM part: FUN_140013880(0, 100, 7.0, 0, 1).
        // TTD (goal2 enable_anim_module_0x228): +4 from 0, +8 to 100, +0x10 value 0, +0x18 =
        // 14.2857 = (100 - 0) / 7.0 -- the ctor rewrites +0x18 that way only when a6 (+0x23)
        // is set, so d = 7.0, a6 = 1; value 0 means a5 = 0. (The same TTD read +0x20 = 1, which
        // a5 = 0 does not give at ctor time; +0x20 is the target the card's get() updates, so
        // that read was taken later.) Same arguments as the BoolSetting animator.
        Anim enable{ 0, 100, 7, false };
        // module+0x220 -> struct built by FUN_1400b1d00: {bool hovered +0; Anim* +8 =
        // FUN_140013880(0, 16, 8.0, 0, 1); Anim* +0x10 = (0, 100, 10.0, 0, 1)}. The card
        // (FUN_14007fe20 @0x140080d1c) uses width = (+8)->get(hovered) + 18.
        Anim bindHover{ 0, 16, 8, false };
        // module+0x220 -> +0x10 = FUN_140013880(0, 100, 10.0, 0, 1) (FUN_1400b1d00). Only the
        // Enabled grid reads it: FUN_140013830(+0x10, hovered) at FUN_140175b50 local_4e8.
        // (Was an invented (0, 1, 8).)
        Anim gridHover{ 0, 100, 10, false };
        bool bindHovered = false;          // module+0x220 byte
        bool editing     = false;          // module+0x21b
        int  warnType    = 0;              // module+0x450
        DWORD warnTick   = 0;              // module+0x458
    };
    std::unordered_map<Module*, ModState> m_mod;
    std::unordered_map<Setting*, Anim>    m_settingAnim;   // bool setting +0x250



    // Text GUI state (statics in FUN_140152560)
    float m_hudHue     = 0.f;   // obj+0x20, advances 1 deg/frame
    int   m_hudBottom  = -1;    // DAT_1404fe408
    int   m_hudWidth   = 0;     // DAT_1404fe214 (max line width seen)
    bool  m_hudGrabbed = false; // DAT_1404fe40c
    bool  m_hudHeld    = false; // DAT_1404fe40d
    int   m_hudGrabDX  = 0;     // DAT_1404fe210
    int   m_hudGrabDY  = 0;     // DAT_1404fe20c
};
