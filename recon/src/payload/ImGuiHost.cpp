// See ImGuiHost.h. §35.
#include "ImGuiHost.h"
#include "Bridge.h"
#include "Helpers.h"
#include "Hooks.h"
#include "modules/InGameGuiWindow.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#ifdef VAPE_HAVE_IMGUI
#include <GL/gl.h>
#include <imgui.h>
#include <imgui_impl_opengl2.h>
#endif

namespace payload {

namespace {

// --- input handed from the game thread (FUN_18016dc50) to the render thread ---------------
std::mutex g_inMx;
bool g_keyDown[512] = {};                 // io.KeysDown, LWJGL-indexed
std::vector<unsigned short> g_chars;      // io.InputCharacters[16]
bool g_mouseDown[3] = {};                 // DAT_1802e8374
bool g_mouseLatch[3] = {};                // DAT_1802f6040: a press seen since the last frame

// Render-thread copies (KeysDownDuration semantics, ctx+0x480).
float g_keyDur[512];
float g_dt = 0.f;
bool  g_durInit = false;

std::atomic<bool> g_hookInstalled{false};   // DAT_1802d6fec
std::atomic<bool> g_shutdown{false};        // DAT_1802d6f97
std::atomic<bool> g_destroyed{false};       // DAT_1802d6f94
bool g_initDone = false;                    // DAT_1802d6f96
HWND g_hwnd = nullptr;                      // DAT_1802e1c38
JNIEnv* g_env = nullptr;                    // DAT_1802e1c40
void* g_swapTarget = nullptr;

using SwapFn = BOOL(WINAPI*)(HDC);
SwapFn g_origSwap = nullptr;                // DAT_1802e1c70

void updateKeyDurations(float dt) {
    if (!g_durInit) { for (float& d : g_keyDur) d = -1.f; g_durInit = true; }
    std::lock_guard<std::mutex> lk(g_inMx);
    for (int i = 0; i < 512; ++i)
        g_keyDur[i] = g_keyDown[i] ? (g_keyDur[i] < 0.f ? 0.f : g_keyDur[i] + dt) : -1.f;
    g_dt = dt;
}

#ifdef VAPE_HAVE_IMGUI

ImFont* g_fontMedium = nullptr;   // DAT_1802e1c88
ImFont* g_fontLarge = nullptr;    // DAT_1802e1c80
ImFont* g_fontSmall = nullptr;    // DAT_1802e1c78
std::map<int, ImFont*> g_fontCache;   // DAT_1802e81f8
bool g_fontsDirty = false;            // DAT_1802d6f57
LARGE_INTEGER g_freq{};               // DAT_1802f6030
double g_lastCounter = 0.0;           // DAT_1802f6038

// The original embeds Arial 6.90 (0xdfccc bytes at DAT_1801f0650) and adds it from memory
// (FontDataOwnedByAtlas, OversampleH 3, OversampleV 1). The recon loads the system copy.
ImFont* addArial(float size) {
    ImGuiIO& io = ImGui::GetIO();
    char path[MAX_PATH];
    const UINT n = GetWindowsDirectoryA(path, MAX_PATH);
    std::string p = std::string(path, n) + "\\Fonts\\arial.ttf";
    ImFontConfig cfg;
    cfg.OversampleH = 3; cfg.OversampleV = 1;
    if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES)
        return io.Fonts->AddFontFromFileTTF(p.c_str(), size, &cfg);
    cfg.SizePixels = size;
    return io.Fonts->AddFontDefault(&cfg);
}

// FUN_18016d9b0: the style. Colours by ImGui 1.6x index name.
void applyStyle() {
    ImGuiStyle& st = ImGui::GetStyle();
    struct C { int col; float r, g, b, a; };
    const C cols[] = {
        {ImGuiCol_Text,                 0.90f, 0.90f, 0.90f, 1.00f},
        {ImGuiCol_TextDisabled,         0.60f, 0.60f, 0.60f, 1.00f},
        {ImGuiCol_WindowBg,             0.12f, 0.15f, 0.19f, 1.00f},
        {ImGuiCol_ChildBg,              0.00f, 0.00f, 0.00f, 0.00f},
        {ImGuiCol_PopupBg,              0.10f, 0.12f, 0.16f, 1.00f},
        {ImGuiCol_Border,               0.10f, 0.12f, 0.16f, 1.00f},
        {ImGuiCol_BorderShadow,         0.00f, 0.00f, 0.00f, 0.00f},
        {ImGuiCol_FrameBg,              0.80f, 0.80f, 0.80f, 0.16f},
        {ImGuiCol_FrameBgHovered,       0.71f, 0.80f, 0.80f, 0.40f},
        {ImGuiCol_FrameBgActive,        0.63f, 0.65f, 0.65f, 0.45f},
        {ImGuiCol_TitleBg,              0.08f, 0.11f, 0.13f, 1.00f},
        {ImGuiCol_TitleBgActive,        0.08f, 0.11f, 0.13f, 1.00f},
        {ImGuiCol_TitleBgCollapsed,     0.04f, 0.04f, 0.04f, 1.00f},
        {ImGuiCol_MenuBarBg,            0.15f, 0.15f, 0.15f, 1.00f},
        {ImGuiCol_ScrollbarBg,          0.20f, 0.25f, 0.30f, 0.60f},
        {ImGuiCol_ScrollbarGrab,        0.00f, 0.30f, 0.86f, 0.90f},
        {ImGuiCol_ScrollbarGrabHovered, 0.00f, 0.24f, 0.69f, 0.90f},
        {ImGuiCol_ScrollbarGrabActive,  0.00f, 0.33f, 0.93f, 0.90f},
        {ImGuiCol_CheckMark,            0.00f, 0.30f, 0.83f, 0.90f},
        {ImGuiCol_SliderGrab,           0.00f, 0.40f, 0.84f, 1.00f},
        {ImGuiCol_SliderGrabActive,     0.00f, 0.24f, 0.69f, 0.90f},
        {ImGuiCol_Button,               0.00f, 0.40f, 0.84f, 1.00f},
        {ImGuiCol_ButtonHovered,        0.00f, 0.35f, 1.00f, 1.00f},
        {ImGuiCol_ButtonActive,         0.00f, 0.33f, 0.82f, 1.00f},
        {ImGuiCol_Header,               0.19f, 0.22f, 0.26f, 1.00f},
        {ImGuiCol_HeaderHovered,        0.19f, 0.22f, 0.26f, 1.00f},
        {ImGuiCol_HeaderActive,         0.13f, 0.13f, 0.13f, 1.00f},
        {ImGuiCol_Separator,            0.50f, 0.50f, 0.50f, 1.00f},
        {ImGuiCol_SeparatorHovered,     0.70f, 0.60f, 0.60f, 1.00f},
        {ImGuiCol_SeparatorActive,      0.90f, 0.70f, 0.70f, 1.00f},
        {ImGuiCol_ResizeGrip,           1.00f, 1.00f, 1.00f, 0.30f},
        {ImGuiCol_ResizeGripHovered,    1.00f, 1.00f, 1.00f, 0.60f},
        {ImGuiCol_ResizeGripActive,     1.00f, 1.00f, 1.00f, 0.90f},
        {ImGuiCol_PlotLines,            1.00f, 1.00f, 1.00f, 1.00f},
        {ImGuiCol_PlotLinesHovered,     0.90f, 0.70f, 0.00f, 1.00f},
        {ImGuiCol_PlotHistogram,        0.90f, 0.70f, 0.00f, 1.00f},
        {ImGuiCol_PlotHistogramHovered, 1.00f, 0.60f, 0.00f, 1.00f},
        {ImGuiCol_TextSelectedBg,       0.00f, 0.00f, 1.00f, 0.35f},
#if IMGUI_VERSION_NUM >= 16300
        {ImGuiCol_ModalWindowDimBg,     0.20f, 0.20f, 0.20f, 0.35f},   // 1.6x ModalWindowDarkening
#else
        {ImGuiCol_ModalWindowDarkening, 0.20f, 0.20f, 0.20f, 0.35f},
#endif
        {ImGuiCol_DragDropTarget,       1.00f, 1.00f, 0.00f, 0.90f},
#if IMGUI_VERSION_NUM >= 19104
        {ImGuiCol_NavCursor,            0.26f, 0.59f, 0.98f, 1.00f},   // 1.6x NavHighlight
#else
        {ImGuiCol_NavHighlight,         0.26f, 0.59f, 0.98f, 1.00f},
#endif
        {ImGuiCol_NavWindowingHighlight,1.00f, 1.00f, 1.00f, 0.70f},
    };
    for (const C& c : cols) st.Colors[c.col] = ImVec4(c.r, c.g, c.b, c.a);
    st.WindowRounding = 3.0f;                       // style +0x0c
    st.WindowTitleAlign = ImVec2(0.5f, 0.5f);       // +0x1c
    st.FrameRounding = 1.5f;                        // +0x3c
    st.ItemSpacing = ImVec2(4.0f, 4.0f);            // +0x44
    st.ScrollbarSize = 16.0f;                       // +0x64: the original's ImGuiStyle ctor default
                                                    // (FUN_180106f50 param_1[0x19] = 16.0); 1.93's is 14
    st.GrabMinSize = 5.0f;                          // +0x6c
    st.GrabRounding = 1.0f;                         // +0x70
}

// LWJGL 2 codes for the 21 KeyMap entries the init writes (ImGuiKey_Tab .. ImGuiKey_Z).
struct KeyPair { int lwjgl; ImGuiKey key; };
const KeyPair kKeys[] = {
    {0x0f, ImGuiKey_Tab}, {0xcb, ImGuiKey_LeftArrow}, {0xcd, ImGuiKey_RightArrow},
    {0xc8, ImGuiKey_UpArrow}, {0xd0, ImGuiKey_DownArrow}, {0xc9, ImGuiKey_PageUp},
    {0xd1, ImGuiKey_PageDown}, {0xc7, ImGuiKey_Home}, {0xcf, ImGuiKey_End},
    {0xd2, ImGuiKey_Insert}, {0xd3, ImGuiKey_Delete}, {0x0e, ImGuiKey_Backspace},
    {0x39, ImGuiKey_Space}, {0x1c, ImGuiKey_Enter}, {0x01, ImGuiKey_Escape},
    {0x1e, ImGuiKey_A}, {0x2e, ImGuiKey_C}, {0x2f, ImGuiKey_V}, {0x2d, ImGuiKey_X},
    {0x15, ImGuiKey_Y}, {0x2c, ImGuiKey_Z},
};

// FUN_18016e8a0.
void guiInit() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;                                   // io+0x18 = 0
    // 0x18016ea2d: BackendFlags and the KeyMap are written only when
    // QueryPerformanceFrequency succeeds (test eax, eax; je 0x18016eae5 skips them).
    if (QueryPerformanceFrequency(&g_freq)) {
        io.BackendFlags |= 6;   // HasMouseCursors | HasSetMousePos
#if IMGUI_VERSION_NUM < 18700
        for (const KeyPair& k : kKeys) io.KeyMap[k.key] = k.lwjgl;
#endif
    }
    g_fontMedium = addArial(16.0f);
    g_fontLarge = addArial(20.0f);
    g_fontSmall = addArial(12.0f);
    for (int s = 10; s < 0x24; ++s) guiFontForSize(float(s));
    applyStyle();
    ImGui_ImplOpenGL2_Init();   // recon: the stock backend; the original inlines its own
    if (g_outbound) {
        const std::string ini = guiInitialSync(*g_outbound);   // FUN_18016e640
        if (!ini.empty()) ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
    }
}

// FUN_180133a20(hwnd).
void platformNewFrame(HWND hwnd) {
    ImGuiIO& io = ImGui::GetIO();
#if IMGUI_VERSION_NUM < 18700
    io.ImeWindowHandle = hwnd;      // 0x180133a51: io+0xf0 = hwnd
#endif
    // g_fontsDirty is NOT consumed here: FUN_180133a20 never reads DAT_1802d6f57. Only the
    // Nametags overlay FUN_1800ce390 does (0x1800ce87b: atlas Build, glDeleteTextures, glFlush
    // before its own FUN_180133a20), and that body is unreachable (modules/Nametags.cpp), so
    // in the original the flag set by the init preload is never cleared.
    ImGui_ImplOpenGL2_NewFrame();   // font texture: Alpha8 -> 0xffffff|a<<24, GL_LINEAR
    RECT rc; GetClientRect(hwnd, &rc);
    const float w = float(rc.right - rc.left), h = float(rc.bottom - rc.top);
    io.DisplaySize = ImVec2(w, h);
    io.DisplayFramebufferScale = ImVec2(rc.right - rc.left > 0 ? rc.right / w : 0.f,
                                        rc.bottom - rc.top > 0 ? rc.bottom / h : 0.f);
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    const double d = double(now.QuadPart) - g_lastCounter;   // first frame: since boot
    g_lastCounter = double(now.QuadPart);
    io.DeltaTime = float(d) / float(g_freq.QuadPart);
    updateKeyDurations(io.DeltaTime);

    POINT pt;
    const bool havePos = GetCursorPos(&pt) && ScreenToClient(hwnd, &pt);
    bool mouse[3];
    std::vector<unsigned short> chars;
    bool keys[512];
    {
        std::lock_guard<std::mutex> lk(g_inMx);
        for (int i = 0; i < 3; ++i) { mouse[i] = g_mouseLatch[i] || g_mouseDown[i]; g_mouseLatch[i] = false; }
        chars.swap(g_chars);
        std::memcpy(keys, g_keyDown, sizeof keys);
    }
    const bool ctrl = keys[0x1d] || keys[0x9d], shift = keys[0x2a] || keys[0x36],
               alt = keys[0xb8] || keys[0x38];
#if IMGUI_VERSION_NUM >= 18700
    if (havePos) io.AddMousePosEvent(float(pt.x), float(pt.y));
    for (int i = 0; i < 3; ++i) io.AddMouseButtonEvent(i, mouse[i]);
    for (const KeyPair& k : kKeys) io.AddKeyEvent(k.key, keys[k.lwjgl]);
#if IMGUI_VERSION_NUM >= 18900
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl); io.AddKeyEvent(ImGuiMod_Shift, shift);
    io.AddKeyEvent(ImGuiMod_Alt, alt);
#else
    io.AddKeyEvent(ImGuiKey_ModCtrl, ctrl); io.AddKeyEvent(ImGuiKey_ModShift, shift);
    io.AddKeyEvent(ImGuiKey_ModAlt, alt);
#endif
#else
    if (havePos) io.MousePos = ImVec2(float(pt.x), float(pt.y));
    for (int i = 0; i < 3; ++i) io.MouseDown[i] = mouse[i];
    for (int i = 0; i < 512; ++i) io.KeysDown[i] = keys[i];
    io.KeyCtrl = ctrl; io.KeyShift = shift; io.KeyAlt = alt;
#endif
    for (unsigned short c : chars) io.AddInputCharacter(c);
    ImGui::NewFrame();   // FUN_18010c040
}

// FUN_180133500: the original's OpenGL2 RenderDrawData. Its GL state handling matches the
// stock imgui_impl_opengl2 (glPushAttrib 0x7000; cull/depth/stencil/lighting/colour-material
// off; scissor + texture 2D on; vertex/texcoord/colour arrays; polygon mode fill; smooth
// shading; GL_MODULATE; viewport + ortho; all restored), plus one addition the stock backend
// lacks: it saves GL_CURRENT_PROGRAM (glGetIntegerv 0x8b8d, 0x180133522) and calls
// glUseProgram(0) (DAT_1802d0c40 = wglGetProcAddress("glUseProgram"), FUN_180187c20)
// first, restoring the saved program last (0x1801339de). When the framebuffer width or
// height (DisplaySize * FramebufferScale, truncated) is 0 it returns right after
// glUseProgram(0) without restoring (0x180133556 / 0x180133579).
void renderDrawData(ImDrawData* dd) {
#ifndef GL_CURRENT_PROGRAM
    const GLenum GL_CURRENT_PROGRAM = 0x8b8d;
#endif
    using UseProgramFn = void(APIENTRY*)(GLuint);
    static UseProgramFn useProgram =
        reinterpret_cast<UseProgramFn>(wglGetProcAddress("glUseProgram"));
    GLint lastProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &lastProgram);
    if (useProgram) useProgram(0);
    const ImGuiIO& io = ImGui::GetIO();
    if (int(io.DisplaySize.x * io.DisplayFramebufferScale.x) == 0 ||
        int(io.DisplaySize.y * io.DisplayFramebufferScale.y) == 0)
        return;
    ImGui_ImplOpenGL2_RenderDrawData(dd);
    if (useProgram) useProgram(GLuint(lastProgram));
}

#endif // VAPE_HAVE_IMGUI

// FUN_18016df30.
BOOL WINAPI hookedSwapBuffers(HDC dc) {
    if (g_vm) {
        JNIEnv* env = nullptr;
        if (g_vm->GetEnv(reinterpret_cast<void**>(&env), 0x10008) == JNI_EDETACHED)
            g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr);   // FUN_180136680
        g_env = env;
    }
    HWND hwnd = WindowFromDC(dc);
    if (!g_hwnd) g_hwnd = hwnd;
#ifdef VAPE_HAVE_IMGUI
    if (!g_initDone) {
        g_initDone = true;
        guiInit();
    } else if (!g_shutdown) {
        if (g_guiOpen) {
            platformNewFrame(hwnd);
            drawGuiWindows();                                   // FUN_18016eea0
            RECT rc; GetClientRect(hwnd, &rc);
            glViewport(0, 0, rc.right, rc.bottom);
            ImGui::Render();                                    // FUN_18010e070
            ImDrawData* dd = ImGui::GetDrawData();              // ctx+0x1b60 if Valid
            if (dd && dd->Valid) renderDrawData(dd);              // FUN_180133500
        }
    } else if (!g_destroyed) {
        ImGui_ImplOpenGL2_Shutdown();   // glDeleteTextures(DAT_1802f6044)
        glFlush();
        ImGui::DestroyContext();        // FUN_18010cf10 / FUN_180125290 / FUN_1801096f0
        g_destroyed = true;
    }
#else
    if (g_shutdown) g_destroyed = true;
#endif
    return g_origSwap(dc);
}

} // namespace

bool installGuiHook() {
#ifdef VAPE_HAVE_IMGUI
    if (g_hookInstalled) return true;
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    void* target = gdi ? reinterpret_cast<void*>(GetProcAddress(gdi, "SwapBuffers")) : nullptr;
    if (!target) return false;
    if (!installHook(target, reinterpret_cast<void*>(&hookedSwapBuffers),
                     reinterpret_cast<void**>(&g_origSwap)))
        return false;
    g_swapTarget = target;
    g_hookInstalled = true;
    return true;
#else
    return false;
#endif
}

bool guiHookInstalled() { return g_hookInstalled; }

void guiShutdownAndWait() {
    if (!g_hookInstalled) return;
    g_shutdown = true;
    while (!g_destroyed) Sleep(1);
    removeHook(g_swapTarget);           // FUN_1801037f0(DAT_1802e1c68)
    g_hookInstalled = false;   // RECON: the original never clears it; reset for a clean re-injection
}

std::string guiSaveIni() {
#ifdef VAPE_HAVE_IMGUI
    // FUN_18015b280 tests DAT_1802d6fec only. RECON guard: GetCurrentContext -- between the
    // hook install and the first frame (or after the context is destroyed) FUN_18010d800
    // would read a null context.
    if (!g_hookInstalled || !ImGui::GetCurrentContext()) return {};
    size_t n = 0;
    const char* p = ImGui::SaveIniSettingsToMemory(&n);
    return p ? std::string(p, n) : std::string();
#else
    return {};
#endif
}

void guiKeyEvent(int key, bool down) {
    if (key < 0 || key >= 512) return;
    std::lock_guard<std::mutex> lk(g_inMx);
    g_keyDown[key] = down;
}

void guiCharEvent(unsigned short ch) {
    std::lock_guard<std::mutex> lk(g_inMx);
    if (g_chars.size() < 16) g_chars.push_back(ch);   // InputCharacters[16 + 1]
}

void guiMouseButton(int b, bool down) {
    if (b < 0 || b >= 3) return;
    std::lock_guard<std::mutex> lk(g_inMx);
    g_mouseDown[b] = down;
    if (down) g_mouseLatch[b] = true;
}

bool guiKeyPressedNow(int key) {
    return key >= 0 && key < 512 && g_durInit && g_keyDur[key] == 0.f;
}

// IsKeyPressed(key, repeat) as ImGui 1.6x computes it, with KeyRepeatDelay 0.25 and
// KeyRepeatRate 0.05 (the io defaults; the original reads io+0x88 / io+0x8c).
int guiFirstKeyPressed() {
    if (!g_durInit) return 0;
    const float delay = 0.25f, rate = 0.05f;
    for (int i = 0; i < 512; ++i) {
        const float t = g_keyDur[i];
        if (t == 0.f) return i;
        if (t > delay && rate > 0.f) {
            const int amount = int((t - delay) / rate) - int((t - g_dt - delay) / rate);
            if (amount > 0) return i;
        }
    }
    return 0;
}

JNIEnv* guiEnv() { return g_env; }

#ifdef VAPE_HAVE_IMGUI
ImFont* guiFontMedium() { return g_fontMedium; }
ImFont* guiFontLarge() { return g_fontLarge; }
ImFont* guiFontSmall() { return g_fontSmall; }

ImFont* guiFontForSize(float size) {
    const int key = int(ceilf(size));
    auto it = g_fontCache.find(key);
    if (it != g_fontCache.end()) return it->second;
    // FUN_18012fcc0(atlas, -, size) on a miss = an inlined ImFontAtlas::AddFontFromFileTTF(
    // "C:\Windows\Fonts\calibri.ttf", size) with a default ImFontConfig (1.6x defaults:
    // FontDataOwnedByAtlas, OversampleH 3, OversampleV 1, RasterizerMultiply 1, name
    // "calibri.ttf, <size>px"). A missing / unreadable file yields 0, which is cached. Note:
    // Calibri, not the embedded Arial. The miss path returns 0 for this call.
    ImFont* f = nullptr;
    const char* kPath = "C:\\Windows\\Fonts\\calibri.ttf";
    if (GetFileAttributesA(kPath) != INVALID_FILE_ATTRIBUTES) {
        ImFontConfig cfg;
        cfg.OversampleH = 3; cfg.OversampleV = 1;
        std::snprintf(cfg.Name, sizeof cfg.Name, "%s, %.0fpx", "calibri.ttf", double(key));
        f = ImGui::GetIO().Fonts->AddFontFromFileTTF(kPath, float(key), &cfg);
    }
    g_fontCache[key] = f;
    g_fontsDirty = true;
    return nullptr;
}
#endif

} // namespace payload
