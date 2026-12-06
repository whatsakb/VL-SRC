#define IMGUI_DEFINE_MATH_OPERATORS
#include "GUI.h"
#include "Textures.h"
#include "../core/ModuleManager.h"
#include "../core/Module.h"
#include "../core/Setting.h"
#include "../core/Friends.h"
#include "../core/Profiles.h"
#include "../modules/misc/Macros.h"
#include "../render/OverlayFeeds.h"
#include "../render/OverlayFont.h"
#include "../render/Renderer.h"
#include "../core/Sync.h"
#include "../core/SearchBlocks.h"

// Dear ImGui (the binary embeds 1.77 WIP; we build against 1.93). Every numeric style-var,
// window-flag and corner-flag value read out of the binary is 1.77's and is translated by
// name below — 1.93 renumbered several of them.
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui/imgui_impl_opengl2.h"
#include "imgui/imgui_impl_win32.h"

#include <GL/gl.h>
#include <dwmapi.h>
#undef small   // rpcndr.h (via dwmapi.h) defines small as char
#include "../render/LoadingScreen.h"
#include "../core/GameFinder.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <vector>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandlerEx(HWND, UINT, WPARAM, LPARAM, ImGuiIO&);

static const wchar_t* GUI_CLASS = L"VapeLiteGui";

// DAT_1404e84cc: vertical offset added to every ClickGUI window (.data 28).
// DAT_1404d8e3c: top of the "Options" page (.data 36).
// FUN_140199050 sets both to 0 when the GL vendor is Intel (DAT_1404fd414), so they are
// variables, not constants.
static float kY = 28.0f;
static float kOptY = 36.0f;
// DAT_1404fd414: set by FUN_1401991b0 when glGetString(GL_VENDOR) contains "Intel".
static bool g_intel = false;
// DAT_1404fd4f8: the window procedure replaced by the subclass (FUN_140199050).
static WNDPROC g_prevWndProc = nullptr;
// DAT_1404fcffa: set by FUN_140198ed0 on WM_NCCALCSIZE with wParam 1 (no reader found).
static bool g_ncCalcSize = false;

GUI& GUI::get() {
    static GUI instance;
    return instance;
}

void keyNameMacro(int key, char* out);   // FUN_1400ac8c0 / FUN_1400b24a0 (below)

// ---------------------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------------------
namespace {

ImFont* g_regular = nullptr;   // Proxima Nova Regular (VA 0x1404ce550, 0xa8e8 bytes)
ImFont* g_bold    = nullptr;   // Proxima Nova Bold    (VA 0x1404d8e40, 0xf68c bytes)

// FUN_14019a450(size, bold) / FUN_1400559c0. The binary keeps a size→ImFont cache built in
// FUN_140198dd0; ImGui 1.93 renders any size from one ImFont, so a push is enough.
void pushFont(float size, bool bold = false) { ImGui::PushFont(bold ? g_bold : g_regular, size); }
void popFont() { ImGui::PopFont(); }

ImU32  C(float r, float g, float b, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a)); }
ImU32  C(const ImVec4& v, float a) { return ImGui::ColorConvertFloat4ToU32(ImVec4(v.x, v.y, v.z, a)); }
ImVec4 V(float r, float g, float b, float a = 1.0f) { return ImVec4(r, g, b, a); }

ImTextureRef tex(const std::string& n) { return ImTextureRef((ImTextureID)Textures::get().find(n).id); }
ImVec2 texSize(const std::string& n) {
    const auto& t = Textures::get().find(n);
    return ImVec2((float)t.w, (float)t.h);
}

// 1.77 ImGuiWindowFlags → 1.93. Bits 0-15 are unchanged; 1.77 had AlwaysUseWindowPadding at
// bit 16 and NoNavInputs/NoNavFocus at bits 18/19 (the recurring 0xc0000).
ImGuiWindowFlags wf(unsigned f) {
    ImGuiWindowFlags r = (ImGuiWindowFlags)(f & 0xFFFF);
    if (f & (1u << 18)) r |= ImGuiWindowFlags_NoNavInputs;
    if (f & (1u << 19)) r |= ImGuiWindowFlags_NoNavFocus;
    return r;
}

// 1.77 ImDrawCornerFlags (TL=1 TR=2 BL=4 BR=8) → 1.93 ImDrawFlags. 0 must map to "none":
// in 1.93 a zero flag means all corners.
ImDrawFlags corners(int f) {
    ImDrawFlags r = 0;
    if (f & 1) r |= ImDrawFlags_RoundCornersTopLeft;
    if (f & 2) r |= ImDrawFlags_RoundCornersTopRight;
    if (f & 4) r |= ImDrawFlags_RoundCornersBottomLeft;
    if (f & 8) r |= ImDrawFlags_RoundCornersBottomRight;
    return r ? r : ImDrawFlags_RoundCornersNone;
}

// FUN_140072710 / FUN_140072470: filled / outlined pill (fully rounded rect).
void pillFilled(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c) {
    dl->AddRectFilled(a, b, c, (b.y - a.y) * 0.5f);
}
void pillOutline(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 c, float thickness) {
    dl->AddRect(a, b, c, (b.y - a.y) * 0.5f, 0, thickness);
}

// FUN_1400865b0 / FUN_140086e70: image button (tex, id, size, uv0, uv1, framePad, bgRect, tint,
// tintHover, hoverCircle, normalCircle). Frame padding < 0 → style FramePadding. It renders the
// frame in the Button colors (rounding clamp(min(pad), 0, FrameRounding)); then, when hovered and
// hoverCircle has alpha, a filled circle of radius width/2 (30 segments), otherwise the
// normalCircle if it has alpha; then the bgRect; then the image (tintHover while hovered).
bool texButton(const char* id, const std::string& texName, ImVec2 size, ImU32 tint, ImU32 tintHover,
               ImU32 hoverCircle = 0, ImU32 normalCircle = 0, ImU32 bgRect = 0) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGuiID gid = w->GetID(id);
    const ImVec2 pad = st.FramePadding;
    ImRect bb(w->DC.CursorPos, w->DC.CursorPos + size + pad * 2.0f);
    ImGui::ItemSize(bb);
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hov = false, held = false;
    bool pressed = ImGui::ButtonBehavior(bb, gid, &hov, &held);
    ImU32 frame = ImGui::GetColorU32((held && hov) ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    ImGui::RenderNavCursor(bb, gid);
    ImGui::RenderFrame(bb.Min, bb.Max, frame, true, ImClamp(ImMin(pad.x, pad.y), 0.0f, st.FrameRounding));
    const float r = bb.GetWidth() * 0.5f;
    if (hov && (hoverCircle >> IM_COL32_A_SHIFT))
        w->DrawList->AddCircleFilled(bb.GetCenter(), r, hoverCircle, 30);
    else if (normalCircle >> IM_COL32_A_SHIFT)
        w->DrawList->AddCircleFilled(bb.GetCenter(), r, normalCircle, 30);
    if (bgRect >> IM_COL32_A_SHIFT)
        w->DrawList->AddRectFilled(bb.Min + pad, bb.Max - pad, bgRect);
    w->DrawList->AddImage(tex(texName), bb.Min + pad, bb.Max - pad,
                          ImVec2(0, 0), ImVec2(1, 1), hov ? tintHover : tint);
    return pressed;
}

// FUN_14007f4c0: image button with an optional text label to its right (ItemInnerSpacing.x
// apart), a minimum size, frame padding, background and tint.
bool labeledImageButton(const char* id, const std::string& texName, const char* label, ImVec2 img,
                        ImVec2 minSize, float padding, ImU32 bg, ImU32 tint, ImVec2* outPos = nullptr) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImVec2 pad = padding < 0 ? st.FramePadding : ImVec2(padding, padding);
    ImGuiID gid = w->GetID(id);
    ImVec2 lsz = ImGui::CalcTextSize(label, nullptr, true);
    float spacing = lsz.x > 0 ? (padding < 0 ? st.ItemInnerSpacing.x : padding) : 0.0f;
    ImVec2 content(img.x + spacing + lsz.x, ImMax(img.y, lsz.y));
    ImRect bb(w->DC.CursorPos, w->DC.CursorPos + content + pad * 2.0f);
    if (minSize.x > 0 && minSize.y > 0) bb.Max = w->DC.CursorPos + minSize;
    if (outPos) *outPos = bb.Min;
    float bh = bb.GetHeight();
    ImVec2 imgMin(bb.Min.x + pad.x, bb.Min.y + pad.y);
    if (lsz.y > img.y) imgMin.y += (lsz.y - img.y) * 0.5f;
    if (minSize.x > 0 && minSize.y > 0) {
        imgMin = ImVec2(IM_ROUND(bb.Min.x + bb.GetWidth() * 0.5f - img.x * 0.5f),
                        IM_ROUND(bb.Min.y + bh * 0.5f - img.y * 0.5f));
        if (lsz.x > 0) imgMin.x = IM_ROUND(bb.Min.x + pad.x);
    }
    ImVec2 textPos(imgMin.x + img.x + spacing, bb.Min.y + (bh - lsz.y) * 0.5f);
    ImGui::ItemSize(bb, pad.y);
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hov = false, held = false;
    bool pressed = ImGui::ButtonBehavior(bb, gid, &hov, &held);
    ImU32 frame = ImGui::GetColorU32((held && hov) ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    ImGui::RenderFrame(bb.Min, bb.Max, frame, true, st.FrameRounding);
    if (bg >> IM_COL32_A_SHIFT) w->DrawList->AddRectFilled(bb.Min, bb.Max, bg, st.FrameRounding);
    if (img.x > 0 && img.y > 0)
        w->DrawList->AddImage(tex(texName), imgMin, imgMin + img, ImVec2(0, 0), ImVec2(1, 1), tint);
    if (lsz.x > 0) ImGui::RenderText(textPos, label);
    return pressed;
}

// 1.77-style Selectable/Button used for the category list (FUN_1400837f0): frame in the
// button colors, text aligned with ButtonTextAlign, accent underline when selected.
bool categoryButton(const char* label, ImVec2 size, bool selected, ImU32 accent) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (w->SkipItems) return false;
    const ImGuiStyle& st = ImGui::GetStyle();
    ImGuiID id = w->GetID(label);
    ImVec2 lsz = ImGui::CalcTextSize(label, nullptr, true);
    ImVec2 sz = ImGui::CalcItemSize(size, lsz.x + st.FramePadding.x * 2, lsz.y + st.FramePadding.y * 2);
    ImRect bb(w->DC.CursorPos, w->DC.CursorPos + sz);
    ImGui::ItemSize(sz, st.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id)) return false;
    bool hov = false, held = false;
    bool pressed = ImGui::ButtonBehavior(bb, id, &hov, &held);
    ImU32 col = ImGui::GetColorU32((held && hov) ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    ImGui::RenderFrame(bb.Min, bb.Max, col, true, st.FrameRounding);
    ImGui::RenderTextClipped(bb.Min + st.FramePadding, bb.Max - st.FramePadding, label, nullptr, &lsz,
                             st.ButtonTextAlign, &bb);
    if (selected) {
        ImVec2 a = bb.Min + st.FramePadding + ImVec2(0, lsz.y) + ImVec2(0, 10);
        pillFilled(w->DrawList, a, a + ImVec2(12, 3), accent);
    }
    return pressed;
}

int binCategory(Category c) {
    // The binary's tabs are Combat=0, Render=1, Utility=2 (FUN_140174f00, plus Favorites=-1).
    // See Module::binaryCategory (+0x4a8).
    switch (c) {
    case Category::Combat: return 0;
    case Category::Visual: return 1;
    default:               return 2;
    }
}

// Module +0x34d: the bind's key name, rebuilt by FUN_1400b3680 (byte 0 cleared, then
// FUN_1400b24a0(+0x348, +0x34d) only when a key is bound). FUN_1400b24a0 is the same
// formatter as the macro one (M1..M5 for the mouse codes, GetKeyNameTextA otherwise, "error"
// on failure; the text is not uppercased). Read by the module card FUN_14007fe20 ("%s | REBIND"
// at 0x14008030d) and the Options binds FUN_140174120 / FUN_140174800 / FUN_14017dbc0.
// (The former recon version uppercased the name and invented MOUSE1..5 / "K%02X".)
std::string keyName(int vk) {
    if (!vk) return "";
    char buf[0x100] = {};
    keyNameMacro(vk, buf);
    return buf;
}

// FUN_140164580: a setting name with spaces is abbreviated to its initials.
std::string abbreviate(const std::string& name) {
    if (name.find(' ') == std::string::npos) return name;
    std::string out;
    bool start = true;
    for (char c : name) {
        if (start && c != ' ') { out.push_back(c); start = false; }
        if (c == ' ') start = true;
    }
    return out;
}

// Settings that hang off `parent` (bool child link / enum-option link), in registration order.
std::vector<Setting*> childrenOf(const std::vector<std::unique_ptr<Setting>>& all, const Setting* parent) {
    std::vector<Setting*> out;
    for (auto& s : all)
        if (s->parentSetting == parent || s->parentEnum == parent) out.push_back(s.get());
    return out;
}

// The GUI's own settings (feature at index -4, FUN_14017a470), shown on the Options page.
// The Options page's settings are owned by the "Options" registry entry (-4; ModuleManager),
// which is how the settings API reaches them.
struct GuiSettings {
    const std::vector<std::unique_ptr<Setting>>* list = nullptr;
    BoolSetting* middleclick = nullptr;
    BoolSetting* tempDisable = nullptr;
    BoolSetting* textGui     = nullptr;
    EnumSetting* mode        = nullptr;
    BoolSetting* chroma      = nullptr;
    EnumSetting* theme       = nullptr;
};
GuiSettings& guiSettings() {
    static GuiSettings gs;
    if (!gs.list) {
        ModuleManager& mm = ModuleManager::get();
        if (Module* opt = mm.featureById(-4)) gs.list = &opt->getSettings();
        gs.middleclick = mm.optMiddleclick;
        gs.tempDisable = mm.optTempDisable;
        gs.textGui     = mm.optTextGui;
        gs.mode        = mm.optMode;
        gs.chroma      = mm.optChroma;
        gs.theme       = mm.optTheme;
    }
    return gs;
}

const std::vector<std::unique_ptr<Setting>>* g_curSettings = nullptr;

} // namespace

// ---------------------------------------------------------------------------------------
// Animation (FUN_140013880 / FUN_1400137e0)
// ---------------------------------------------------------------------------------------
long long GUI::Anim::s_ticks = 0;

// FUN_1400137e0 + lazily applied FUN_1400136a0 ticks (see GUI.h).
float GUI::Anim::step(bool tgt) {
    if (changed && seen != s_ticks) {
        moved = true;                               // +0x24 (FUN_1400136a0)
        const double d = (double)(s_ticks - seen) * speed;
        if (target) {
            if (v < to && v != to) v += d;
            if (v >= to) { v = to; changed = false; }
        } else {
            if (from < v) v -= d;
            if (v <= from) { v = from; changed = false; }
        }
    }
    seen = s_ticks;
    if (target != tgt) { changed = true; target = tgt; }
    return (float)v;
}

// FUN_1400135b0(mgr, (int)io.Framerate): one tick per >= 10 ms. Each tick contributes
// (int)(100 / min(fps, 100)) speed units. Recon guard: fps <= 0 (first frames) does nothing.
void GUI::Anim::tickAll(int fps) {
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last).count() < 10) return;
    last = now;
    if (fps <= 0) return;
    if (fps > 100) fps = 100;
    s_ticks += (int)(100 / fps);
}

// Accent colors from DAT_1404e8a50 (IM_COL32 RGBA). That table is indexed by the
// binary's INTERNAL theme order, which differs from the dropdown's display order:
//   internal: Cherry, Fire, Gold, Mint, Cobalt, Amethyst, Watermelon
//   display : Cherry, Cobalt, Mint, Gold, Fire, Watermelon, Amethyst
// m_guiTheme is a display index, so the table below is re-ordered to match it.
static const ImU32 kThemeColors[7] = {
    IM_COL32(0x99, 0x0F, 0x02, 0xFF),  // 0 Cherry      (internal 0) dark red
    IM_COL32(0x2F, 0x7A, 0xE5, 0xFF),  // 1 Cobalt      (internal 4) blue
    IM_COL32(0x06, 0xA1, 0x7E, 0xFF),  // 2 Mint        (internal 3) teal
    IM_COL32(0xE0, 0x95, 0x00, 0xFF),  // 3 Gold        (internal 2) amber
    IM_COL32(0xEE, 0x4B, 0x00, 0xFF),  // 4 Fire        (internal 1) orange
    IM_COL32(0xE8, 0x60, 0x98, 0xFF),  // 5 Watermelon  (internal 6) pink
    IM_COL32(0x7E, 0x54, 0xD9, 0xFF),  // 6 Amethyst    (internal 5) purple
};

// FUN_14017ad60: current theme accent.
static ImVec4 accent() {
    int t = GUI::get().m_guiTheme;
    if (t < 0 || t >= 7) t = 1;
    return ImGui::ColorConvertU32ToFloat4(kThemeColors[t]);
}

// FUN_140196500 rewrites these style colors from the accent every frame.
void GUI::applyTheme() {
    ImVec4 a = accent();
    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_CheckMark]        = a;
    style.Colors[ImGuiCol_SliderGrab]       = a;
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(a.x, a.y, a.z, 0.9f);
    style.Colors[ImGuiCol_Button]           = a;
    style.Colors[ImGuiCol_ButtonHovered]    = ImVec4(a.x + 0.1f, a.y + 0.1f, a.z + 0.1f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive]     = ImVec4(a.x - 0.1f, a.y - 0.1f, a.z - 0.1f, 1.0f);
}

// FUN_140170b30: random string drawn from this exact 54-char alphabet (two spaces).
static std::wstring randomTitle(int len) {
    static const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz ";
    const size_t n = sizeof(kAlphabet) - 1;
    std::wstring s;
    for (int i = 0; i < len; ++i) s.push_back((wchar_t)kAlphabet[rand() % n]);
    return s;
}

// FUN_1401991f0: the ClickGUI is a GLFW 3.3 window (glfwCreateWindow FUN_14019c0b0 ->
// FUN_14019e4c0) with a random title (length rand()%15+3, RNG seeded with time(0)) and a
// random client size ((rand()%70)*10+700) x ((rand()%50)*10+500). No glfwWindowHint call
// exists in the readable code, so the GLFW defaults apply (decorated, resizable, visible):
// FUN_14019e4c0 then uses style 0x06cf0000 (WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_CAPTION |
// WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME), ex-style 0x40000
// (WS_EX_APPWINDOW), AdjustWindowRectEx on the client size, position CW_USEDEFAULT.
// Everything from glfwInit (FUN_14019ceb0, which resets the hints) to glfwCreateWindow is
// readable and sets no hint, so this window gets the GLFW defaults (opaque framebuffer).
// UNSURE: 0x1401995a5 -- calls after creation (up to 0x14019a1dd) are virtualized.
// The window is resized to 807 x (kY + 0x1fb) and made borderless in initWindow.
bool GUI::createGuiWindow() {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;   // GLFW 3.3 window class
    wc.lpfnWndProc   = guiWndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    wc.lpszClassName = GUI_CLASS;
    RegisterClassExW(&wc);

    srand((unsigned)time(nullptr));
    std::wstring title = randomTitle(rand() % 15 + 3);
    const int w = (rand() % 70) * 10 + 700;
    const int h = (rand() % 50) * 10 + 500;

    const DWORD style   = 0x06cf0000;
    const DWORD exStyle = WS_EX_APPWINDOW;
    RECT rc = { 0, 0, w, h };
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
    m_guiHwnd = CreateWindowExW(exStyle, GUI_CLASS, title.c_str(), style,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                rc.right - rc.left, rc.bottom - rc.top,
                                nullptr, nullptr, hInst, nullptr);
    if (!m_guiHwnd) return false;
    ShowWindow(m_guiHwnd, SW_SHOW);   // GLFW_VISIBLE default: shown by glfwCreateWindow

    m_guiDC = GetDC(m_guiHwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int fmt = ChoosePixelFormat(m_guiDC, &pfd);
    if (!fmt || !SetPixelFormat(m_guiDC, fmt, &pfd)) return false;
    m_guiRC = wglCreateContext(m_guiDC);
    return m_guiRC != nullptr;
}

// FUN_140198ed0: the subclass installed by FUN_140199050.
//   WM_NCCALCSIZE (0x83) with wParam 1: DAT_1404fcffa = 1, return 0 (the client area covers
//     the whole window, so no caption / frame is drawn).
//   WM_NCHITTEST (0x84), and WM_NCCALCSIZE with wParam != 1 (the jz at 0x140198f25 falls into
//     the same block): SetWindowLongW(gui, 0, 2); r = DefWindowProcW(...); pt = (short)LOWORD
//     / (short)HIWORD(lParam); a RECT is built in the VM stub 0x140198fa7-0x140198fd8 and
//     PtInRect(&rect, pt) (call at 0x140198fe4) -> HTCAPTION (2, 0x140198fee), else r
//     (0x140198ff5).
//   anything else: CallWindowProcW(DAT_1404fd4f8, ...).
// The drag rect: recovered dynamically (2026-12-03, 3 window positions, 100% DPI; PtInRect
// hooked at return address base+0x198fea): screen coordinates, left/top = window rect
// left/top, right = window right - 56, bottom = window top + 36 (807x535 window -> 751x36).
// Written as GetWindowRect + adjust; how the stub computes it is not observable.
LRESULT CALLBACK GUI::chromeWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp == 1) {
            g_ncCalcSize = true;
            return 0;
        }
        // fall through (0x140198f25 -> 0x140198f35)
    case WM_NCHITTEST: {
        SetWindowLongW(GUI::get().m_guiHwnd, 0, 2);   // 0x140198f44 (index 0, as in the binary)
        const LRESULT r = DefWindowProcW(hwnd, msg, wp, lp);
        POINT pt = { (LONG)(short)(lp & 0xffff), (LONG)(short)((lp >> 16) & 0xffff) };
        RECT rect = {};
        GetWindowRect(hwnd, &rect);
        rect.right -= 56;
        rect.bottom = rect.top + 36;
        if (PtInRect(&rect, pt)) return HTCAPTION;
        return r;
    }
    }
    return CallWindowProcW(g_prevWndProc, hwnd, msg, wp, lp);
}

// FUN_140199050 (called at 0x14019a230). Not on Intel (DAT_1404fd414 clear): style bit 16
// (WS_MAXIMIZEBOX) cleared, ex-style &= 0xfffdfdfe (WS_EX_STATICEDGE | WS_EX_CLIENTEDGE |
// WS_EX_DLGMODALFRAME), DwmExtendFrameIntoClientArea margins {0, 0, 1, 0}, subclass
// FUN_140198ed0 (old proc -> DAT_1404fd4f8), SetWindowPos(0, 0, 0, 0, 0, 0x227).
// On Intel: DAT_1404e84cc = DAT_1404d8e3c = 0 and the native frame stays.
// Both paths: Sleep(100), UpdateWindow.
void GUI::applyChrome() {
    if (g_intel) {
        kY = 0.0f;
        kOptY = 0.0f;
    } else {
        LONG st = GetWindowLongW(m_guiHwnd, GWL_STYLE);
        st &= ~0x10000L;
        SetWindowLongW(m_guiHwnd, GWL_STYLE, st);
        LONG ex = GetWindowLongW(m_guiHwnd, GWL_EXSTYLE);
        ex &= (LONG)0xfffdfdfe;
        SetWindowLongW(m_guiHwnd, GWL_EXSTYLE, ex);
        MARGINS m = { 0, 0, 1, 0 };
        DwmExtendFrameIntoClientArea(m_guiHwnd, &m);
        g_prevWndProc = (WNDPROC)SetWindowLongPtrW(m_guiHwnd, GWLP_WNDPROC, (LONG_PTR)chromeWndProc);
        SetWindowPos(m_guiHwnd, nullptr, 0, 0, 0, 0, 0x227);
    }
    Sleep(100);
    UpdateWindow(m_guiHwnd);
}

LRESULT CALLBACK GUI::guiWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    GUI& g = GUI::get();
    // Feed the GUI window's own ImGui context, whatever context is current.
    if (g.m_guiCtx) {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(g.m_guiCtx);
        LRESULT handled = ImGui_ImplWin32_WndProcHandlerEx(hwnd, msg, wp, lp, ImGui::GetIO());
        ImGui::SetCurrentContext(prev);
        if (handled) return 1;
    }
    switch (msg) {
    case WM_CLOSE:
        // The binary's GUI is a GLFW main window, whose close request ends the app's main
        // loop (the in-GUI "close" button calls the same exit path, FUN_1400ab550).
        // 0x14019a337: when the window loop of FUN_1401991f0 ends, FUN_1400ab550 sets the exit
        // flag DAT_1404fcdcf; the main loop exits on it.
        ModuleManager::get().exitRequested = true;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// FUN_1401991f0 up to the window loop (0x14019a249).
bool GUI::initWindow() {
    IMGUI_CHECKVERSION();
    if (!createGuiWindow()) return false;
    wglMakeCurrent(m_guiDC, m_guiRC);        // FUN_1401a0620 glfwMakeContextCurrent
    m_guiCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(m_guiCtx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    // Fonts (FUN_1401991f0): Proxima Nova Regular at 18 px is added first and so becomes
    // the default font; then 12 px (DAT_1404fd900, also Fonts[1]); every other size/weight
    // comes from the FUN_140198dd0 cache.
    const void* data = nullptr; unsigned long size = 0;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;   // resource memory, not heap
    if (loadRcData("FONT_REGULAR", &data, &size))
        g_regular = io.Fonts->AddFontFromMemoryTTF((void*)data, (int)size, 18.0f, &cfg);
    if (loadRcData("FONT_BOLD", &data, &size))
        g_bold = io.Fonts->AddFontFromMemoryTTF((void*)data, (int)size, 18.0f, &cfg);
    if (!g_regular) g_regular = io.Fonts->AddFontDefault();
    if (!g_bold) g_bold = g_regular;
    io.FontDefault = g_regular;

    // Style. The binary's style setup is virtualized (no store to GImGui+0x1568+x in .text).
    // Every value below is the ORIGINAL's live base style (GImGui+0x1568, 1.77 layout,
    // colours at style+0xb8), read at runtime:
    // dynamic: dumps/original_probe/imgui_style_decoded_2026-12-03.json (decode of
    // imgui_style_original.json style_hex_0x3c0). ScrollbarSize/ScrollbarRounding/GrabMinSize
    // and Colors[14..17] were re-read before and after a 162-frame push trace and nothing
    // pushes them (dynamic: dumps/original_probe/style_push_trace_2026-12-03.json
    // styleAtAttach/styleAtEnd); the rest is a single snapshot that is consistent with base
    // style at every Home-page push point. Float literals are the shortest strings that
    // round-trip to the dumped float32 bits.
    // StyleColorsDark() first: the dumped Tab/Plot/Nav colours are 1.77 StyleColorsDark
    // values (e.g. Tab = ImLerp(Header, TitleBgActive, 0.8)), and colours that exist only in
    // 1.93 (CheckboxSelectedBg, InputTextCursor, TabSelectedOverline, TabDimmedSelectedOverline,
    // Table*, TextLink, TreeLines, DragDropTargetBg, UnsavedMarker) keep their dark defaults.
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.Alpha                    = 1.0f;                     // +0x00
    style.WindowPadding            = ImVec2(8.0f, 8.0f);       // +0x04
    style.WindowRounding           = 0.0f;                     // +0x0c
    // Base border sizes: TTD trace 2026-12-03 (dumps/ttd/analysis/TTD_ANALYSIS.md goal 2): the
    // VM part of FUN_1401991f0 writes WindowBorderSize / ChildBorderSize / FrameBorderSize = 1
    // before the first frame (matches the snapshot +0x10 / +0x2c / +0x44); the Profiles tiles
    // do not push ChildBorderSize, so the base 1 applies there too.
    style.WindowBorderSize         = 1.0f;                     // +0x10
    style.WindowMinSize            = ImVec2(1.0f, 1.0f);       // +0x14
    style.WindowTitleAlign         = ImVec2(0.0f, 0.5f);       // +0x1c
    style.WindowMenuButtonPosition = ImGuiDir_Left;            // +0x24 = 0
    style.ChildRounding            = 0.0f;                     // +0x28
    style.ChildBorderSize          = 1.0f;                     // +0x2c (TTD, see above)
    style.PopupRounding            = 0.0f;                     // +0x30
    style.PopupBorderSize          = 1.0f;                     // +0x34
    style.FramePadding             = ImVec2(4.0f, 3.0f);       // +0x38
    style.FrameRounding            = 0.0f;                     // +0x40
    style.FrameBorderSize          = 1.0f;                     // +0x44 (TTD, see above)
    style.ItemSpacing              = ImVec2(4.0f, 6.0f);       // +0x48
    style.ItemInnerSpacing         = ImVec2(4.0f, 4.0f);       // +0x50
    style.TouchExtraPadding        = ImVec2(0.0f, 0.0f);       // +0x58
    style.IndentSpacing            = 21.0f;                    // +0x60
    style.ColumnsMinSpacing        = 6.0f;                     // +0x64
    // Scrollbar: base style, never pushed (proven live). With 8 px the 520-px cards still
    // fit the 530-px "modules" window (530 - 8 = 522).
    style.ScrollbarSize            = 8.0f;                     // +0x68
    style.ScrollbarRounding        = 9.0f;                     // +0x6c
    style.GrabMinSize              = 5.0f;                     // +0x70 (proven live)
    style.GrabRounding             = 1.0f;                     // +0x74
    style.TabRounding              = 4.0f;                     // +0x78
    style.TabBorderSize            = 0.0f;                     // +0x7c
    style.TabCloseButtonMinWidthUnselected = 0.0f;             // +0x80 (1.77 TabMinWidthForUnselectedCloseButton)
    style.ColorButtonPosition      = ImGuiDir_Right;           // +0x84 = 1
    style.ButtonTextAlign          = ImVec2(0.5f, 0.5f);       // +0x88
    style.SelectableTextAlign      = ImVec2(0.0f, 0.0f);       // +0x90
    style.DisplayWindowPadding     = ImVec2(19.0f, 19.0f);     // +0x98
    style.DisplaySafeAreaPadding   = ImVec2(3.0f, 3.0f);       // +0xa0
    style.MouseCursorScale         = 1.0f;                     // +0xa8
    style.AntiAliasedLines         = true;                     // +0xac
    style.AntiAliasedFill          = true;                     // +0xad
    style.CurveTessellationTol     = 1.25f;                    // +0xb0
    // +0xb4 CircleSegmentMaxError = 1.6 (the 1.77 default). 1.82 renamed it to
    // CircleTessellationMaxError and changed its meaning (default 0.30); the 1.93 default is
    // kept as the equivalent of the 1.77 default.
    // Colours (style+0xb8, 16 bytes each), by name; 1.77 -> 1.93 renames: TabActive ->
    // TabSelected, TabUnfocused -> TabDimmed, TabUnfocusedActive -> TabDimmedSelected,
    // NavHighlight -> NavCursor.
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                  = V(0.9f, 0.9f, 0.9f, 1.0f);
    c[ImGuiCol_TextDisabled]          = V(0.6f, 0.6f, 0.6f, 1.0f);
    c[ImGuiCol_WindowBg]              = V(0.12f, 0.15f, 0.19f, 1.0f);
    c[ImGuiCol_ChildBg]               = V(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_PopupBg]               = V(0.1f, 0.12f, 0.16f, 1.0f);
    c[ImGuiCol_Border]                = V(0.1f, 0.12f, 0.16f, 0.0f);
    c[ImGuiCol_BorderShadow]          = V(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_FrameBg]               = V(0.8f, 0.8f, 0.8f, 0.16f);
    c[ImGuiCol_FrameBgHovered]        = V(0.71f, 0.8f, 0.8f, 0.4f);
    c[ImGuiCol_FrameBgActive]         = V(0.63f, 0.65f, 0.65f, 0.45f);
    c[ImGuiCol_TitleBg]               = V(0.04f, 0.04f, 0.04f, 1.0f);
    c[ImGuiCol_TitleBgActive]         = V(0.02f, 0.02f, 0.04f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]      = V(0.04f, 0.04f, 0.04f, 1.0f);
    c[ImGuiCol_MenuBarBg]             = V(0.15f, 0.15f, 0.15f, 1.0f);
    c[ImGuiCol_ScrollbarBg]           = V(0.2f, 0.25f, 0.3f, 0.0f);     // proven live
    c[ImGuiCol_ScrollbarGrab]         = V(0.18f, 0.18f, 0.2f, 1.0f);    // proven live
    c[ImGuiCol_ScrollbarGrabHovered]  = V(0.22f, 0.22f, 0.24f, 1.0f);   // proven live
    c[ImGuiCol_ScrollbarGrabActive]   = V(0.15f, 0.15f, 0.16f, 1.0f);   // proven live
    // Colours 18-23 (CheckMark, SliderGrab, SliderGrabActive, Button, ButtonHovered,
    // ButtonActive) are rewritten every frame from the theme accent by FUN_140196500
    // (0x140196567..0x140196767) -- applyTheme() below. The dump holds the live Cherry accent
    // (0xff020f99), so they are not hardcoded here.
    c[ImGuiCol_Header]                = V(0.19f, 0.22f, 0.26f, 1.0f);
    c[ImGuiCol_HeaderHovered]         = V(0.19f, 0.22f, 0.26f, 1.0f);
    c[ImGuiCol_HeaderActive]          = V(0.13f, 0.13f, 0.13f, 1.0f);
    c[ImGuiCol_Separator]             = V(0.18f, 0.18f, 0.2f, 1.0f);
    c[ImGuiCol_SeparatorHovered]      = V(0.1f, 0.4f, 0.75f, 0.78f);
    c[ImGuiCol_SeparatorActive]       = V(0.1f, 0.4f, 0.75f, 1.0f);
    c[ImGuiCol_ResizeGrip]            = V(1.0f, 1.0f, 1.0f, 0.3f);
    c[ImGuiCol_ResizeGripHovered]     = V(1.0f, 1.0f, 1.0f, 0.6f);
    c[ImGuiCol_ResizeGripActive]      = V(1.0f, 1.0f, 1.0f, 0.9f);
    c[ImGuiCol_Tab]                   = V(0.17999999f, 0.34999996f, 0.58000004f, 0.862f);
    c[ImGuiCol_TabHovered]            = V(0.26f, 0.59f, 0.98f, 0.8f);
    c[ImGuiCol_TabSelected]           = V(0.19999999f, 0.40999997f, 0.68f, 1.0f);
    c[ImGuiCol_TabDimmed]             = V(0.068f, 0.10199998f, 0.14800003f, 0.9724f);
    c[ImGuiCol_TabDimmedSelected]     = V(0.13599998f, 0.26199996f, 0.424f, 1.0f);
    c[ImGuiCol_PlotLines]             = V(1.0f, 1.0f, 1.0f, 1.0f);
    c[ImGuiCol_PlotLinesHovered]      = V(0.9f, 0.7f, 0.0f, 1.0f);
    c[ImGuiCol_PlotHistogram]         = V(0.9f, 0.7f, 0.0f, 1.0f);
    c[ImGuiCol_PlotHistogramHovered]  = V(1.0f, 0.6f, 0.0f, 1.0f);
    c[ImGuiCol_TextSelectedBg]        = V(0.0f, 0.0f, 1.0f, 0.35f);
    c[ImGuiCol_DragDropTarget]        = V(1.0f, 1.0f, 0.0f, 0.9f);
    c[ImGuiCol_NavCursor]             = V(0.26f, 0.59f, 0.98f, 1.0f);
    c[ImGuiCol_NavWindowingHighlight] = V(1.0f, 1.0f, 1.0f, 0.7f);
    c[ImGuiCol_NavWindowingDimBg]     = V(0.8f, 0.8f, 0.8f, 0.2f);
    c[ImGuiCol_ModalWindowDimBg]      = V(0.2f, 0.2f, 0.2f, 0.35f);
    applyTheme();
    m_prevTheme = m_guiTheme;

    ImGui_ImplWin32_Init(m_guiHwnd);
    ImGui_ImplOpenGL2_Init();

    // Textures (FUN_14003e5e0) -- need this window's GL context.
    Textures::get().loadAll();

    // 0x14019a1dd: FUN_1401991b0 -- glGetString(GL_VENDOR) contains "Intel" -> DAT_1404fd414.
    const char* vendor = (const char*)glGetString(GL_VENDOR);
    if (vendor && strstr(vendor, "Intel")) g_intel = true;
    // 0x14019a210: SetWindowPos(gui, 0, 0, 0, 0x327, DAT_1404e84cc + 0x1fb, SWP_NOMOVE);
    // kY is still 28 here (FUN_140199050 zeroes it on Intel only afterwards).
    SetWindowPos(m_guiHwnd, nullptr, 0, 0, 0x327, (int)kY + 0x1fb, SWP_NOMOVE);
    UpdateWindow(m_guiHwnd);           // 0x14019a21d
    SetForegroundWindow(m_guiHwnd);    // 0x14019a22a
    applyChrome();                     // 0x14019a230 FUN_140199050
    // 0x14019a235: DAT_1404fd415 = 1 (no static reader; not modelled).

    wglMakeCurrent(nullptr, nullptr);
    ImGui::SetCurrentContext(nullptr);
    return true;
}

void GUI::init(HWND overlay, HWND game) {
    m_overlay = overlay;
    m_game    = game;
    IMGUI_CHECKVERSION();

    // ---- Overlay context: Text GUI only. Created while the overlay's GL context is
    //      current (Renderer::init leaves it current), so its font texture lives there.
    //      The ClickGUI window and its context already exist (initWindow, at startup).
    m_overlayCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(m_overlayCtx);
    {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        // The overlay is click-through; the HUD drag polls the mouse itself.
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;
        ImGui_ImplWin32_Init(overlay);
        ImGui_ImplOpenGL2_Init();
    }
}

bool GUI::isVisible() const {
    return m_guiHwnd && IsWindowVisible(m_guiHwnd);
}

void GUI::setVisible(bool v) {
    if (!m_guiHwnd) return;
    if (v) {
        ShowWindow(m_guiHwnd, SW_SHOW);
        SetForegroundWindow(m_guiHwnd);
    } else {
        ShowWindow(m_guiHwnd, SW_HIDE);
    }
}

// Overlay pass: the overlay's GL context must be current (Renderer::beginFrame).
void GUI::renderOverlay() {
    pullOptionSettings();   // the settings API may have changed them
    if (!m_overlayCtx) return;
    ImGui::SetCurrentContext(m_overlayCtx);
    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // Overlay-mode feeds (FUN_140027430): only once the overlay connection exists.
    // FUN_140027430: feeds (and the External Text GUI, itself a feed) only while the last
    // FUN_140027120 result is set; feed heights are written there (Renderer::updateGeometry).
    // The External Text GUI is drawn by its feed (TextGuiFeed::draw -> renderHUD), in feed
    // order: Search, Nametags, Text GUI, ESP.
    if (Renderer::get().feedsOn())
        OverlayFeeds::frame((int)ImGui::GetIO().DisplaySize.x, (int)ImGui::GetIO().DisplaySize.y);

    ImGui::Render();
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
}

// ClickGUI pass: switches to the GUI window's GL + ImGui context and presents it.
void GUI::renderWindow() {
    if (!m_guiCtx || !isVisible() || IsIconic(m_guiHwnd)) return;

    HDC   prevDC = wglGetCurrentDC();
    HGLRC prevRC = wglGetCurrentContext();
    ImGuiContext* prevCtx = ImGui::GetCurrentContext();

    wglMakeCurrent(m_guiDC, m_guiRC);
    ImGui::SetCurrentContext(m_guiCtx);

    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplWin32_NewFrame();
    // FUN_14007ca80: FUN_1400135b0(animator manager, (int)io.Framerate) before ImGui::NewFrame.
    Anim::tickAll((int)ImGui::GetIO().Framerate);
    ImGui::NewFrame();

    // 0x14019a2a8: FUN_1401983a0 (header), then 0x14019a2ad: FUN_1400ab520() (startup flag
    // DAT_1404ce548) ? FUN_1401945b0 (startup screens) : FUN_140198090 (the pages; its body
    // is virtualized -- the recon calls renderTabs = FUN_140196500 as before).
    // (The "Enabled" grid reads the manager's enabled list, manager+0x30, directly; see
    // renderEnabledGrid.)
    renderFrame();
    if (LoadingScreen::get().active()) {
        renderStartup();
    } else {
        // FUN_140198090 -> FUN_1401980f0 (virtualized): the page background window "bk",
        // then End (0x14019837e, FUN_1400551c0), PopStyleColor(1) (0x140198388) and
        // FUN_140196500 (0x14019838d). dynamic: dumps/original_probe/style_push_trace_2026-12-03.json
        // (vm callers 0x140ed9c22 / 0x140ec9679 / 0x140ed43f0 / 0x140ee0aec, .text anchor
        // 0x14019a2c5; pop ret 0x14019838d): pos (0,28), size (807,507), WindowBg
        // (0.082,0.086,0.094,1), flags 0xc0243, no style-var push. It is the same ImGui window
        // as renderStartup's "bk" (created there first with 0x2000, so it stays at the back).
        // UNSURE: y = kY -- only the non-Intel value 28 was observed.
        ImGui::SetNextWindowPos(ImVec2(0, kY), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(807, 507), ImGuiCond_Always);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, V(0.082f, 0.086f, 0.094f, 1.0f));
        ImGui::Begin("bk", nullptr, wf(0xc0243));
        ImGui::End();
        ImGui::PopStyleColor(1);
        renderTabs();
    }

    ImGui::Render();

    RECT rc = {};
    GetClientRect(m_guiHwnd, &rc);
    glViewport(0, 0, rc.right - rc.left, rc.bottom - rc.top);
    // KNOWN DEVIATION: 0x14019a2f9 -- the original clears with (0, 0, 0, 0) on an opaque
    // framebuffer (GLFW default hints). bk0's own fill has alpha 0, but the opaque "bk"
    // window (0,28)-(807,535) and "header" (1,1)-(806,37) now cover the client area on both
    // the startup and the page path (dynamic: style_push_trace_2026-12-03.json), so the
    // clear colour is all but hidden. Kept at the recon's colour until a screenshot settles it.
    glClearColor(0.082f, 0.086f, 0.094f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    SwapBuffers(m_guiDC);

    wglMakeCurrent(prevDC, prevRC);
    ImGui::SetCurrentContext(prevCtx);
}

// ---------------------------------------------------------------------------------------
// FUN_1401983a0 — background, header bar, header separator
// ---------------------------------------------------------------------------------------
void GUI::renderFrame() {
    using namespace ImGui;
    // dynamic: dumps/original_probe/style_push_trace_2026-12-03.json -- every call below was
    // observed once per frame with these exact arguments: bk0 (SNWP ret 0x14019841f, SNWS
    // 0x140198450, PSC 0x14019848b / 0x1401984cb, PSV 0x1401984dd, Begin 0x1401984f0 flags
    // 0xc0203, pops 0x1401984ff / 0x140198509); Button colours 0x140198574/5a0/5cc; header
    // (0x140198613 / 0x14019863a / PSC 0x14019867a / Begin 0x14019868d flags 0x4f / PSV
    // FramePadding 0x1401986bd / pops 0x140198cde, 0x140198ced); header2 (0x140198d35 /
    // 0x140198d5c / PSC 0x140198d9c / Begin 0x140198daf / pops 0x140198dbe, 0x140198dc8).
    if (g_intel) return;   // 0x1401983a7: nothing is drawn when DAT_1404fd414 is set
    SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(807, kY + 507), ImGuiCond_Always);
    PushStyleColor(ImGuiCol_WindowBg, V(0.082f, 0.086f, 0.094f, 0.0f));
    PushStyleColor(ImGuiCol_Border, V(0.12f, 0.12f, 0.12f, 1.0f));
    PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    Begin("bk0", nullptr, wf(0xc0203));
    End();
    PopStyleVar(1);
    PopStyleColor(2);

    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));

    SetNextWindowPos(ImVec2(1, 1), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(805, 36), ImGuiCond_Always);
    PushStyleColor(ImGuiCol_WindowBg, V(0.098f, 0.098f, 0.105f, 1.0f));
    Begin("header", nullptr, wf(0x4f));
    SameLine(0, -1);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    Image(tex("Logo_Small"), ImVec2(45.75f, 21.0f));
    SameLine(0, -1);
    Indent(741.0f);
    if (texButton("minimize", "Minimize", ImVec2(18, 18), C(0.35f, 0.36f, 0.38f), C(1, 1, 1),
                  C(1, 1, 1, 0.1f)))
        ShowWindow(m_guiHwnd, SW_MINIMIZE);
    SameLine(0, -1);
    Indent(24.0f);
    if (texButton("close", "Delete", ImVec2(18, 18), C(0.35f, 0.36f, 0.38f), C(1, 1, 1),
                  C(1, 1, 1, 0.1f)))
        ModuleManager::get().exitRequested = true;   // FUN_1400ab550 at 0x140198ccf
    PopStyleVar(1);
    End();
    PopStyleColor(1);

    SetNextWindowPos(ImVec2(0, 36), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(807, 1), ImGuiCond_Always);
    PushStyleColor(ImGuiCol_WindowBg, V(0.15f, 0.15f, 0.15f, 1.0f));
    Begin("header2", nullptr, wf(0x4f));
    End();
    PopStyleColor(1);
    PopStyleColor(3);
}

// ---------------------------------------------------------------------------------------
// Startup screens: FUN_1401945b0 / FUN_140194190 / FUN_140193e60
// ---------------------------------------------------------------------------------------
namespace {
// FUN_1401834e0 / FUN_140183510 / FUN_140183530: a millisecond timestamp; elapsed(ms) is
// (now - start) >= ms. Static ones are started by static initializers (process start).
struct MsTimer {
    std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
    void reset() { t = std::chrono::steady_clock::now(); }
    bool elapsed(long long ms) const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t).count() >= ms;
    }
};
MsTimer g_stageTimer;    // DAT_1404fdf00 (static init 0x140002164)
MsTimer g_findMcTimer;   // DAT_1404fdf10 (static init 0x1400021d4)

// DAT_1404fdf08 (static init 0x1400021bc): (0.18, 0.46, 0.87, 1) through FUN_1400463f0. That
// call runs before any ImGui context exists, so FUN_1400463f0 is taken as
// ColorConvertFloat4ToU32: FUN_1400463f0 packs saturate(c)*255+0.5 per channel (R | G<<8 |
// B<<16 | A<<24) without the style alpha -- verified.
ImU32 accentU32() { return ImGui::ColorConvertFloat4ToU32(ImVec4(0.18f, 0.46f, 0.87f, 1.0f)); }

// AddImage with the texture's own pixel size (FUN_14003ec90 + FUN_14003ed00 + FUN_140072fd0).
void startupImage(ImDrawList* dl, const char* name, ImVec2 pos, ImVec2 size, ImU32 tint) {
    dl->AddImage(tex(name), pos, pos + size, ImVec2(0, 0), ImVec2(1, 1), tint);
}
} // namespace

static bool twoLineButton(const char* title, const char* subtitle, const char* idStr, float subSize,
                          ImVec4 subCol, ImVec2 size);   // FUN_1400832d0 (defined below)

// FUN_1401945b0. Drawn in the ClickGUI window after the header while the startup flag
// DAT_1404ce548 is set.
void GUI::renderStartup() {
    using namespace ImGui;
    LoadingScreen& ls = LoadingScreen::get();
    const int stage = ls.stage();                       // FUN_1400ab530

    static int lastStage = 0;                           // DAT_1404fe2a8
    if (lastStage != stage) g_stageTimer.reset();
    lastStage = stage;

    static MsTimer settleTimer;                         // DAT_1404fe718 (function static)
    // FUN_140013880(this, from, to, speed, startAtTo, linear): all four are non-linear
    // (linear byte 0), so speed is the raw per-tick step.
    static Anim logoX(317, 377, 3.0, true, false);      // DAT_1404fe728
    static Anim dotsY(450, 480, 3.0, true, false);      // DAT_1404fe738
    static Anim scale(0, 110, 4.0, false, false);       // DAT_1404fe748
    static Anim featherX(381, 441, 3.0, false, false);  // DAT_1404fe758
    static bool bounced = false;                        // DAT_1404fe2a5
    static bool settled = false;                        // DAT_1404fe2a4
    static float dots[LoadingScreen::kStages] = {};     // DAT_1404fe760

    // Feather scale: grows to 110, then `from` (+4) is set to 100 and it falls back to 100.
    const float scaleF = (float)((double)scale.get(!bounced) / 100.0);
    bool hide = scaleF < 1.0f;
    if (scale.v == 110.0 && !bounced) {
        hide = true;
        bounced = true;
        scale.from = 100;
    }
    if (bounced && scale.v == 100.0 && !settled) {
        settled = true;
        settleTimer.reset();
    }
    if (!settled) hide = true;
    if (!hide && !settleTimer.elapsed(300)) hide = true;
    const int fx = featherX.get(!hide);

    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    SetNextWindowPos(ImVec2(0, kY), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(807.0f, 507.0f), ImGuiCond_Always);
    // (0x140194b4a builds (0.1, 0.12, 0.16, 0) and never uses it.)
    PushStyleColor(ImGuiCol_WindowBg, V(0.082f, 0.086f, 0.094f, 1.0f));
    PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    // DAT_1404fd908 = 0x43 (FUN_1401991f0: |= 0x43) | 0x2000 (1.77 NoBringToFrontOnFocus).
    Begin("bk", nullptr, wf(0x43 | 0x2000));
    PopStyleVar(1);
    PopStyleColor(1);

    const bool small = stage == LoadingScreen::kLogin || stage == LoadingScreen::kPicker
                    || stage == LoadingScreen::kPicker2;
    const int baseY = small ? 0x72 : 0xd5;
    ImDrawList* dl = GetWindowDrawList();
    const ImU32 logoTint = ColorConvertFloat4ToU32(V(0.176f, 0.18f, 0.188f, 1.0f));

    if (!hide) {
        const ImVec2 pos((float)logoX.get(false), (float)baseY);
        startupImage(dl, "Logo", pos, texSize("Logo"), logoTint);
    }
    const ImVec2 fsz = texSize("LogoFeather");
    const int fw = (int)fsz.x, fh = (int)fsz.y;
    ImVec2 fpos((float)fx, (float)(baseY - 0xc));
    fpos.x = (fpos.x + (float)(fw / 2)) - (float)(fw / 2) * scaleF;
    fpos.y = (fpos.y + (float)(fh / 2)) - (float)(fh / 2) * scaleF;
    if (!hide) {
        const ImVec2 cpos((float)fx, (float)(baseY - 0xc));
        startupImage(dl, "Cover", cpos, texSize("Cover"),
                     ColorConvertFloat4ToU32(V(0.082f, 0.086f, 0.094f, 1.0f)));
    }
    startupImage(dl, "LogoFeather", fpos, ImVec2((float)fw * scaleF, (float)fh * scaleF), logoTint);

    if (!ls.hasError()) {                               // FUN_1400ab570
        if (stage == LoadingScreen::kLogin) {
            // NOT RECONSTRUCTED (out of scope: login / network auth): 0x140195229 --
            // DAT_1404fcffc ? FUN_140191e00() : child "login" at (257, 210) size (300, 0) with
            // the credential form FUN_140192d30. The recon never sets stage -98 (its auth
            // stand-in passes straight on).
        } else if (stage == LoadingScreen::kPicker || stage == LoadingScreen::kPicker2) {
            renderFindMc();
        } else if (stage == LoadingScreen::kUpdate) {
            SetCursorPosX(330.0f);
            SetCursorPosY(285.0f);
            BeginChild("update", ImVec2(300, 0), ImGuiChildFlags_None, 0);
            PushStyleColor(ImGuiCol_Button, accentU32());
            PushStyleColor(ImGuiCol_ButtonHovered, V(0.3f, 0.58f, 1.0f, 1.0f));
            PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
            // NOT RECONSTRUCTED (out of scope: update checker): FUN_140193cc0 body ("Update is
            // available" + "Update" / "Skip" buttons, download progress, "Download complete",
            // "Error verifying updated file").
            PopStyleVar(1);
            PopStyleColor(2);
            EndChild();
        } else {
            for (int i = 0; i < LoadingScreen::kStages; ++i) {
                float v = dots[i];
                if ((float)stage > v && v < 1.0f) v = (float)((double)v + 0.01);
                if (stage <= i) v = 0.1f;
                dots[i] = v;
            }
            PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
            const int spacing = 0x10;
            if (logoX.finished() && !hide) {               // FUN_140174e70(DAT_1404fe728)
                for (int i = 0; i < LoadingScreen::kStages; ++i) {
                    const ImVec2 c((float)(i * spacing + 0x142), (float)(dotsY.get(false) + 4));
                    if (i < ls.stage()) {
                        const float r = dots[i] * 1.0f + 3.0f;
                        GetWindowDrawList()->AddCircleFilled(c, r, accentU32(), 12);
                    } else {
                        const ImU32 grey = ColorConvertFloat4ToU32(V(0.35f, 0.36f, 0.38f, 1.0f));
                        GetWindowDrawList()->AddCircleFilled(c, 3.0f, grey, 12);
                    }
                }
            }
            PopStyleVar(2);
            NewLine();                                     // FUN_140088310
            SetCursorPosX(315.0f);
            SetCursorPosY(kY + 300.0f);
            BeginChild("issue", ImVec2(0, 0), ImGuiChildFlags_None, 0);
            pushFont(12.0f);                               // DAT_1404fd900 (12 px regular)
            if (g_stageTimer.elapsed(5000))
                Text("Stage %i/%i", stage, LoadingScreen::kStages);
            if (g_stageTimer.elapsed(10000))
                Text("It is taking abnormally long to load this stage\nContact support for assistance");
            popFont();
            if (ls.nonForge()) {                           // FUN_1400ab6d0
                pushFont(12.0f);
                Text("You may be using a non-forge client\nVape Lite will attempt to work but it is not guaranteed");
                popFont();
            }
            EndChild();
        }
    } else {
        SetCursorPosX(315.0f);
        SetCursorPosY(kY + 300.0f);
        BeginChild("issue", ImVec2(0, 0), ImGuiChildFlags_None, 0);
        Text("Error while loading");
        pushFont(12.0f);                                   // io.Fonts->Fonts[1] = the 12 px font
        // FUN_14007dba0(FUN_1400ab5e0()): the message is passed as the format string; "%s"
        // here prints the same text for messages without '%'.
        const std::string err = ls.error();
        Text("%s", err.c_str());
        Text("If you can not resolve this issue please contact support.");
        popFont();
        EndChild();
    }
    End();
    PopStyleVar(1);
}

// FUN_140194190: the "findmc" picker. Rescans every 2000 ms into a static vector
// (DAT_1404fe6f8); a click on an entry stores its PID (FUN_1400ab7e0 -> DAT_1404fd404).
// There is no auto-select here: with one candidate the entry must still be clicked
// (the readers of DAT_1404fd404 only wait for it to become non-zero, 0x1400aa55a).
void GUI::renderFindMc() {
    using namespace ImGui;
    static std::vector<DWORD> list;                     // DAT_1404fe6f8
    if (g_findMcTimer.elapsed(2000)) {
        g_findMcTimer.reset();
        list.clear();                                   // FUN_140029cc0
        GameFinder::scan(list);                         // FUN_140031660
    }
    BeginChild("findmc", ImVec2(0, 0), ImGuiChildFlags_None, 0);
    const ImVec4 grey = V(0.49f, 0.49f, 0.49f, 1.0f);
    if (!list.empty()) {                                // FUN_1400318e0 (empty)
        SetCursorPosX(290.0f);
        SetCursorPosY(240.0f);
        pushFont(15.0f);
        PushStyleColor(ImGuiCol_Text, grey);
        Text("Select a Minecraft to use\nMake sure game is fully loaded first");
        PopStyleColor(1);
        popFont();
        for (DWORD pid : list) {
            SetCursorPosX(290.0f);
            if (mcButton(pid)) LoadingScreen::get().selectPid(pid);
        }
    } else {
        pushFont(15.0f);
        PushStyleColor(ImGuiCol_Text, grey);
        const ImVec2 p1(245.0f, kY + 240.0f);
        RenderTextClipped(p1, p1 + ImVec2(300, 32), "No Minecraft found", nullptr, nullptr,
                          ImVec2(0.5f, 0.0f), nullptr);
        const ImVec2 p2(245.0f, kY + 255.0f);
        RenderTextClipped(p2, p2 + ImVec2(300, 32), "Open Minecraft to continue", nullptr, nullptr,
                          ImVec2(0.5f, 0.0f), nullptr);
        PopStyleColor(1);
        popFont();
    }
    EndChild();
}

// FUN_140193e60: one picker entry -- the game window's title over "PID %i" (font 14, grey),
// width = the previous item's width (FUN_14004e280 = 1.77 GetItemRectSize: window+0x11c is
// DC.LastItemRect, then ImRect::GetSize).
bool GUI::mcButton(unsigned pid) {
    using namespace ImGui;
    PushStyleColor(ImGuiCol_Button, V(0.15f, 0.15f, 0.16f, 1.0f));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_ButtonActive, V(0.71f, 0.8f, 0.8f, 0.08f));
    PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f, 1.0f));
    PushStyleColor(ImGuiCol_Text, V(1, 1, 1, 1));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 6));
    PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    char id[0x100] = {};
    snprintf(id, sizeof(id), "b%i", (int)pid);
    char sub[0x100] = {};
    snprintf(sub, sizeof(sub), "PID %i", (int)pid);
    HWND hwnd = GameFinder::mainWindowOfPid(pid);
    char title[0x100] = {};
    GetWindowTextA(hwnd, title, 0x100);
    pushFont(16.0f);
    const ImVec4 subCol = V(0.49f, 0.49f, 0.49f, 1.0f);
    const ImVec2 size(GetItemRectSize().x, 0);
    const bool pressed = twoLineButton(title, sub, id, 14.0f, subCol, size);
    popFont();
    PopStyleVar(3);
    PopStyleColor(5);
    return pressed;
}

// ---------------------------------------------------------------------------------------
// FUN_140196500 — page tabs, the selected page, the "settings" bar, the Options page
// ---------------------------------------------------------------------------------------
// Pages are the registry entries with flag +0x13; each tab shows the texture named after the
// page. FUN_140196500 walks the registry vector ([FUN_14019b560()+0x10], FUN_14000ac10) in
// order; the loop at 0x140196a32 skips entries whose +0x13 is 0, draws the name at +0x16,
// and a click sets +0x10 (selected) and clears it on the others.
// dynamic: dumps/original_probe/runtime_probes_2026-12-03.md (Probe 2) and
// registry_live_2026-12-03.json: the +0x13 entries in vector order are Home (-6, vtable
// 0x140446e08), Profiles (-7, 0x140446868), Friends (-1, 0x140442ff8), Macros (-3,
// 0x140443240). Options (-4) has +0x12 = 1 but +0x13 = 0: it is not a tab; it opens from the
// "settings" window below (Begin ret 0x140196fc5). The page ctors are referenced only from
// .boot VM data, so this order is known from the runtime read only.
// The Home page (vtable 0x140446e08) is the module list and is selected at start-up.
static const char* kPages[] = { "Home", "Profiles", "Friends", "Macros" };

void GUI::renderTabs() {
    using namespace ImGui;
    if (m_prevTheme != m_guiTheme) m_prevTheme = m_guiTheme;
    applyTheme();

    const unsigned flags = m_optionsOpen ? 0xc027f : 0x7f;
    // dynamic: style_push_trace_2026-12-03.json -- "tabs": SNWP 0x1401967f5 (0,28), SNWS
    // 0x14019681c (670,72), PSV 0x140196846, PSC 0x140196872 / 0x140196884, Begin 0x140196897
    // flags 0x7f, pops 0x1401968a1 / 0x1401968ab; tab-button pushes 0x1401968e1 / 0x140196901 /
    // 0x140196926 / 0x140196952..0x1401969d6, pops 0x140196d5d / 0x140196d67. Matches.
    SetNextWindowPos(ImVec2(0, kY), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(670, 72), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30, 32));
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.0f));
    Begin("tabs", nullptr, wf(flags));
    PopStyleColor(2);
    PopStyleVar(1);

    int clicked = -1;
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(46, 2));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(12, 0));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Border, V(0, 0, 0, 0));
    pushFont(20.0f);
    int hovered = -1;
    for (int i = 0; i < (int)IM_ARRAYSIZE(kPages); ++i) {
        ImVec2 ts = texSize(kPages[i]);
        bool sel = (m_page == i);
        ImU32 tint = (m_hoverPage == i || sel) ? C(1, 1, 1) : C(0.34f, 0.36f, 0.38f);
        if (labeledImageButton(kPages[i], kPages[i], sel ? kPages[i] : "",
                               ImVec2((float)((int)ts.x / 2), (float)((int)ts.y / 2)),
                               ImVec2(0, 0), -1.0f, 0, tint))
            clicked = i;
        if (IsItemHovered()) hovered = i;
        SameLine(0);
    }
    m_hoverPage = hovered;
    popFont();
    PopStyleColor(4);
    PopStyleVar(3);
    if (clicked >= 0) m_page = clicked;

    // Selected page (vtable+0x60).
    switch (m_page) {
    case 0: renderHomePage(!m_optionsOpen); break;
    case 1: renderProfilesPage(!m_optionsOpen); break;
    case 2: renderFriendsPage(!m_optionsOpen); break;
    case 3: renderMacrosPage(!m_optionsOpen); break;
    }
    End();

    // "settings" bar: (search slot from feature[0] vtable+0x68 — not recovered) + Settings icon
    // dynamic: style_push_trace_2026-12-03.json -- SNWP 0x140196f14 (695,28), SNWS 0x140196f3b
    // (130,72), PSV 0x140196f65 (2,32), PSC 0x140196fa0 / 0x140196fb2, Begin 0x140196fc5 flags
    // 0x7f, pops 0x140196fcf / 0x140196fd9; inner pushes 0x140196ffe..0x1401970ee, pops
    // 0x140197353 / 0x14019735d. Matches.
    SetNextWindowPos(ImVec2(695, kY), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(130, 72), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2, 32));
    PushStyleColor(ImGuiCol_WindowBg, V(0.12f, 0.15f, 0.19f, 0.0f));
    PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.0f));
    Begin("settings", nullptr, wf(flags));
    PopStyleColor(2);
    PopStyleVar(1);
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Border, V(0, 0, 0, 0));
    renderSyncButton();
    SameLine(0, -1);
    Dummy(ImVec2(35, 7));
    SameLine(0, -1);
    if (texButton("Settings", "Settings", texSize("Settings"), C(0.35f, 0.36f, 0.38f), C(1, 1, 1)))
        m_optionsOpen = true;
    PopStyleColor(4);
    PopStyleVar(3);
    End();

    renderOptionsPage();
}

// FUN_140178bb0 — Home page: module list, then the module settings panel.
void GUI::renderHomePage(bool inputs) {
    // Every setting's vtable+0x28 each frame: colours advance their rainbow (FUN_14001e710)
    // and push message 114 while the owning module is enabled.
    for (auto& mod : ModuleManager::get().getModules())
        for (auto& sp : mod->getSettings())
            if (auto* c = dynamic_cast<ColorSetting*>(sp.get()); c && c->rainbow) {
                c->rainbowTick();
                if (mod->isEnabled()) Sync::color(mod.get(), c);
            }
    renderModules(inputs);
    if (m_openModule) {
        if (m_focusSettings) { ImGui::SetNextWindowFocus(); m_focusSettings = false; }  // DAT_1404fcff9
        renderSettingsPanel();
        renderSubPanel();
    }
}

// ---------------------------------------------------------------------------------------
// FUN_140176ee0 — category list (+ "Enabled" grid and watermark while fully shown)
// ---------------------------------------------------------------------------------------
void GUI::renderCategories(bool inputs) {
    using namespace ImGui;
    static Anim slide(-160, 0, 8, true);   // DAT_1404fe458: FUN_140013880(-160, 0, 8.0, 1, 1)
    int x = slide.get(m_sidebar);

    SetNextWindowPos(ImVec2((float)x, kY + 94), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(160, 200), ImGuiCond_Always);
    const unsigned flags = inputs ? 7 : 0xc0207;
    // dynamic: style_push_trace_2026-12-03.json -- "Categories": SNWP 0x140177005 (0,122),
    // SNWS 0x14017702c (160,200), PSV 0x140177072 / 0x140177094 / 0x1401770b9, PSC
    // 0x1401770e5..0x140177169, Begin 0x14017717c flags 0x7; per category Text 0x1401751e2
    // (1,1,1,1) x1 / (0.5,0.5,0.5,1) x3 per frame, pop 0x14017525a; pops 0x140177268 /
    // 0x140177272. "watermark": SNWP 0x140177325 (28,478), SNWS 0x140177334 (110,40), PSV
    // 0x14017735e / 0x140177388 / 0x14017739a, PSC 0x1401773c6, Begin 0x1401773d9 flags 0x7,
    // Text 0x14017741b (0.34,0.36,0.38,1). Matches.
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(30, 0));
    PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0, 0.5f));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 20));
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    Begin("Categories", nullptr, wf(flags));

    // FUN_140174f00 fills a std::map<int, const char*>, iterated in key order.
    static const std::pair<int, const char*> kCats[] = {
        { -1, "Favorites" }, { 0, "Combat" }, { 1, "Render" }, { 2, "Utility" } };
    int hovered = -2;
    ImU32 acc = C(accent(), 1.0f);
    for (auto& c : kCats) {
        // FUN_140175110
        bool lit = (m_hoverCategory == c.first) || (m_category == c.first);
        PushStyleColor(ImGuiCol_Text, lit ? V(1, 1, 1) : V(0.5f, 0.5f, 0.5f));
        if (categoryButton(c.second, ImVec2(83, 35), m_category == c.first, acc)) {
            m_category = c.first;
            if (m_favEdit) m_favEdit = false;
        }
        PopStyleColor(1);
        if (IsItemHovered()) hovered = c.first;
    }
    m_hoverCategory = hovered;
    End();
    PopStyleVar(3);
    PopStyleColor(4);

    if (x == 0) {
        renderEnabledGrid();

        SetNextWindowPos(ImVec2(28, kY + 450), ImGuiCond_Always);
        SetNextWindowSize(ImVec2(110, 40), ImGuiCond_Always);
        PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1, 1));
        PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));
        PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
        Begin("watermark", nullptr, wf(flags));
        PushStyleColor(ImGuiCol_Text, V(0.34f, 0.36f, 0.38f));
        pushFont(12.0f, true);
        Text("VAPE LITE");
        popFont();
        PopStyleColor(1);
        End();
        PopStyleVar(3);
        PopStyleColor(1);
    }
}

// ---------------------------------------------------------------------------------------
// FUN_140175b50 - "Enabled" grid: one small icon per entry of the manager's enabled list
// (manager+0x30), 4 per row. While the global entry's +0x518 flag is set (saved states loaded
// by FUN_140032530 and nothing enabled yet) it shows the saved list (+0x508) instead, an
// overflow "+N" / "expand_" button after 3 icons, and the LOAD STATES button (FUN_140175270).
// ---------------------------------------------------------------------------------------
void GUI::renderEnabledGrid() {
    using namespace ImGui;
    ModuleManager& mm = ModuleManager::get();
    const int base = 6;                                          // local_508
    // dynamic: style_push_trace_2026-12-03.json -- "Enabled": SNWP 0x140175bd4 (22,362), SNWS
    // 0x140175bfb (120,340), PSV 0x140175c30 / 0x140175c50 / 0x140175c62 (FrameRounding 2),
    // PSC 0x140175c8e, Button colours 0x14017613a/178/1b6 (0.12,0.12,0.133,1), Begin
    // 0x1401761cc flags 0x7, pops 0x140176e9c / 0x140176ea6. Matches.
    SetNextWindowPos(ImVec2((float)(28 - base), kY + 340 - base), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(120, 340), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(1, 1));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));

    int y = base + 1, x = base + 1, count = 0;                   // local_50c / local_504 / local_510
    Module* hovered = nullptr;                                   // local_478
    bool badgeSet = false;                                       // local_517
    ImVec2 badge;                                                // local_1a8
    float badgeA = 0;                                            // local_4fc
    bool overflowRow = false;                                    // local_515
    float alpha = 1.0f;                                          // local_514

    // global+0x518 is cleared unless the saved list is non-empty and nothing is enabled.
    if (mm.savedStates.empty() || !mm.enabledList().empty())
        mm.savedStatesLoaded = false;
    const bool flag = mm.savedStatesLoaded;                      // local_518
    std::list<Module*> list = mm.enabledList();                  // local_168 (copy)
    if (flag) list = mm.savedStates;

    if (flag && m_reloadAnim) {
        static Anim fadeOut(0, 100, 10.0, false, true);         // DAT_1404fe438
        alpha = 1.0f - fadeOut.norm(true);
        if (fadeOut.finished() && fadeOut.moved) {
            // vtable+0x38(m, 1, 0) then vtable+0x10 (FUN_1400b37e0) for every saved entry.
            for (Module* m : mm.savedStates) {
                m->queueToggle(true, false);
                m->processToggles();
            }
            mm.savedStates.clear();                              // FUN_140178e10
            m_gridFadeIn = true;
        }
    }
    if (m_gridFadeIn) {
        static Anim fadeIn(0, 100, 10.0, false, true);          // DAT_1404fe448
        alpha = fadeIn.norm(true);
        if (fadeIn.finished() && fadeIn.moved) m_gridFadeIn = false;
    }
    PushStyleColor(ImGuiCol_Button,        V(0.12f, 0.12f, 0.133f, alpha));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0.12f, 0.12f, 0.133f, alpha));
    PushStyleColor(ImGuiCol_ButtonActive,  V(0.12f, 0.12f, 0.133f, alpha));
    Begin("Enabled", nullptr, wf(7));

    std::list<Module*> removeSaved;                              // local_158
    for (Module* m : list) {
        if (!m->isEnabled() && !flag) {
            // counted, not drawn
        } else {
            const std::string small = m->getName() + "_Small";   // module+0x470 texture
            if (!Textures::get().find(small).id) continue;       // +0x470 == 0: not counted
            ModState& st = m_mod[m];
            float h = st.gridHover.norm(m_gridHover == m);       // local_4e8 = FUN_140013830(+0x220->+0x10, hovered)
            float a = h * 3.0f;                                  // local_500
            float sz = a + 22.0f;                                // local_4ec
            const ImVec4 bg(0.12f, 0.12f, 0.133f, alpha);        // local_148
            const ImVec4 tint(1, 1, 1, alpha);                   // local_130
            if (flag && !overflowRow && count > 2) {
                char buf[256] = {};
                snprintf(buf, sizeof(buf), "+%i", (int)list.size() - 3);   // DAT_14043d598
                SetCursorPos(ImVec2((float)x, (float)y));
                ImVec2 textPos = GetCurrentWindow()->DC.CursorPos; // local_188
                ImVec2 cimg(0, 0);
                if (m_gridExpanded) cimg = ImVec2(14, 14);
                if (labeledImageButton("expand_", m_gridExpanded ? "Contract" : "", "", cimg,
                                       ImVec2(22, 22), 2.0f, C(bg, bg.w), C(1, 1, 1, 0.5f)))
                    m_gridExpanded = !m_gridExpanded;
                if (!m_gridExpanded) {
                    textPos = textPos + ImVec2(4, 4);
                    pushFont(13.0f, true);
                    GetWindowDrawList()->AddText(textPos,
                        GetColorU32(ImVec4(bg.x + 0.2f, bg.y + 0.2f, bg.z + 0.2f, bg.w)), buf);
                    popFont();
                    continue;                                    // not counted
                }
                y += 26;
                x = base + 1;
                overflowRow = true;
                --count;
            }
            SetCursorPos(ImVec2(x - a / 2.0f, y - a / 2.0f));
            ImVec2 itemPos = GetCurrentWindow()->DC.CursorPos;   // local_138
            if (labeledImageButton(m->getName().c_str(), small, "", texSize(small), ImVec2(sz, sz),
                                   2.0f, C(bg, bg.w), C(tint, tint.w))) {
                if (!flag) m->queueToggle(false, false);         // vtable+0x38(module, 0, 0)
                else       removeSaved.push_back(m);
            }
            if (IsItemHovered()) hovered = m;
            if (m_gridHover == m && !badgeSet) {
                badgeSet = true;
                badge = itemPos + ImVec2(16, -4);
                badgeA = h;
            }
            x += 26;
        }
        if (++count % 4 == 0) { y += 26; x = base + 1; }
    }
    for (Module* m : removeSaved) {                              // FUN_1400ba1f0 per entry
        // FUN_1400ba260 = std::list::remove(m): every equal entry is removed, not just the first.
        mm.savedStates.remove(m);
    }
    // Hover badge (red cross on a dark disc) at the hovered icon's top-right corner.
    if (badgeSet) {
        ImDrawList* dl = GetWindowDrawList();
        dl->AddCircleFilled(badge + ImVec2(6, 6), 6.0f, GetColorU32(V(0.082f, 0.086f, 0.094f, badgeA)), 12);
        dl->AddCircleFilled(badge + ImVec2(6, 6), 5.0f,
                            GetColorU32(V(0.12f + 0.1f, 0.12f + 0.1f, 0.133f + 0.1f, badgeA)), 12);
        dl->AddImage(tex("Delete"), badge + ImVec2(0.5f, 0.5f), badge + ImVec2(12, 12) - ImVec2(0.5f, 0.5f),
                     ImVec2(0, 0), ImVec2(1, 1), GetColorU32(V(0.8f, 0, 0, badgeA)));
    }
    m_gridHover = hovered;                                       // DAT_1404fe280
    if (!m_gridNoReload && flag && renderLoadStates() && flag && !m_reloadAnim)
        m_reloadAnim = true;
    End();
    PopStyleVar(3);
    PopStyleColor(4);
}

// FUN_140175270 - "LOAD STATES" toggle-style button under the grid. Returns DAT_1404fe28b
// (clicked; never cleared, so it works once per session). Once clicked the switch slides on
// (DAT_1404fe418) and then the whole row drops 20 px and fades out (DAT_1404fe428), after
// which it is no longer drawn.
bool GUI::renderLoadStates() {
    using namespace ImGui;
    static Anim slide(0, 100, 15.0, false, true);               // DAT_1404fe418
    static Anim drop(0, 20, 25.0, false, true);                 // DAT_1404fe428
    if (m_reloadClicked && drop.finished() && drop.moved) return false;
    PushStyleColor(ImGuiCol_Button,        V(1.0f,  0.12f, 0.133f, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0.12f, 0.12f, 0.133f, 0));
    PushStyleColor(ImGuiCol_ButtonActive,  V(0.12f, 0.12f, 0.133f, 0));
    NewLine();                                                   // FUN_140088310
    pushFont(12.0f);
    ImVec2& cur = GetCurrentWindow()->DC.CursorPos;              // local_218
    const float s = slide.norm(m_reloadClicked);                // local_224
    const float fade = 1.0f - s;                                 // local_204
    float a = 1.0f;                                              // local_228
    if (m_reloadClicked && slide.finished()) {
        cur.y = (float)((double)cur.y + (double)drop.get(true));
        a = 1.0f - drop.norm(true);
    }
    const ImVec4 text = m_reloadHover ? V(1, 1, 1, a) : V(0.35f, 0.36f, 0.38f, a);   // local_30
    PushStyleColor(ImGuiCol_Text, text);
    ImDrawList* dl = GetWindowDrawList();
    if (m_reloadClicked) {
        const ImVec4 acc = accent();                             // FUN_14017ad60
        const float pa = slide.finished() ? a : s;               // local_220
        const ImVec2 p0 = cur + ImVec2(6, 0);
        pillFilled(dl, p0, p0 + ImVec2(17, 10), ColorConvertFloat4ToU32(V(acc.x, acc.y, acc.z, pa)));
    }
    const float cx = s * 7.0f + 11.0f;                           // local_21c
    dl->AddCircleFilled(cur + ImVec2(cx, 5), 3.0f, GetColorU32(text), 12);
    if (m_reloadClicked)
        dl->AddCircleFilled(cur + ImVec2(cx, 5), 3.0f, GetColorU32(V(1, 1, 1, a)), 12);
    // FUN_14007f4c0(tex, "LOAD STATES", "re-enable", img (19,13), size (110,13), ..., pad -1,
    // bg (0,0,0,0), tint (1,1,1,1-slide)).
    if (labeledImageButton("re-enable", m_reloadHover ? "ReEnable_Hover" : "ReEnable_Def", "LOAD STATES",
                           ImVec2(19, 13), ImVec2(110, 13), -1.0f, 0, C(1, 1, 1, fade)))
        m_reloadClicked = true;
    m_reloadHover = IsItemHovered();                             // DAT_1404fe289
    popFont();
    PopStyleColor(4);
    return m_reloadClicked;
}

// ---------------------------------------------------------------------------------------
// FUN_140177ba0 — module list
// ---------------------------------------------------------------------------------------
void GUI::renderModules(bool inputs) {
    using namespace ImGui;
    const bool hidden = !m_sidebar;
    renderCategories(inputs);

    static Anim slide(20, 160, 8, true);   // DAT_1404fe468: FUN_140013880(20, 160, 8.0, 1, 1)
    int x = slide.get(!hidden);
    const int w = 530;
    SetNextWindowPos(ImVec2((float)x, kY + 92), ImGuiCond_Always);
    SetNextWindowSize(ImVec2((float)w, 384), ImGuiCond_Always);
    unsigned flags = hidden ? 0x1f : 7;
    if (!inputs) flags |= 0xc0200;
    // dynamic: style_push_trace_2026-12-03.json -- "modules": SNWP 0x140177d3e (160,120), SNWS
    // 0x140177d66 (530,384), PSC 0x140177dc7, PSV 0x140177dec (0,2), Begin 0x140177dff flags
    // 0x7; card Text pushes 0x140081f88 (0xff807f7f) / 0x140082b94 and 0x140082cc1
    // (0x80807f7f); pops 0x140178162 / 0x14017816c. Matches.
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 2));
    Begin("modules", nullptr, wf(flags));

    std::vector<Module*> list;
    if (m_category == -1) list = m_favorites;
    else for (auto& up : ModuleManager::get().getModules()) list.push_back(up.get());

    // Favourites drag-to-reorder state (FUN_140177ba0 / FUN_1401774f0 globals):
    // DAT_1404fd488 dragged module, DAT_1404fd490 (int) floating card Y from the last frame,
    // DAT_1404fd480 insert index, DAT_1404fd484 (int) card X.
    static Module* s_dragMod = nullptr;
    static int s_dragY = 0;
    static int s_dragIdx = 0;
    static int s_dragX = 0;

    // Edge scroll while dragging (before the card loop). FUN_140055c30 = GetWindowPos (window
    // +0x10), FUN_140055c00 = GetWindowHeight (+0x1c), FUN_140058100 = GetScrollY (+0x58),
    // FUN_140058160 = SetScrollY (ScrollTarget.y +0x68, CenterRatio.y +0x70 = 0).
    if (s_dragMod) {
        bool down = false, up = false;
        const float dragY = (float)s_dragY;
        if ((double)GetWindowHeight() * 0.9 < (double)(dragY - GetWindowPos().y)) down = true;
        if ((float)(s_dragY - 0x22) < GetWindowPos().y) up = true;
        if (down) SetScrollY(GetScrollY() + 3.0f);
        if (up)   SetScrollY(GetScrollY() - 3.0f);
    }

    Module* removeFav = nullptr;
    // FUN_1401774f0 -- per-card dispatch (also used for the floating "hover" card below).
    auto cardDispatch = [&](Module* m) {
        bool open = !m_sidebar && m_openModule == m;
        bool dim  = !m_sidebar && m_openModule != m;
        ModState& st = m_mod[m];
        int r = moduleCard(m, m_favEdit, dim, open);
        switch (r) {
        case 1:
            if (m->isKeybindOnly()) {
                // FUN_1400b37e0: a GUI (not key) toggle of a keybind-only module only sets the
                // hint at +0x450 via FUN_1400b7ee0: 1 = no key bound, 2 = use it in game.
                st.warnType = m->getKey() == 0 ? 1 : 2;
                st.warnTick = GetTickCount();
            } else {
                m->queueToggle(!m->isEnabled(), false);   // vtable+0x38(v, 0) → message 101
            }
            break;
        case 2: openModule(m); break;
        case 3: st.editing = true; break;
        case 6: st.editing = false; m->waitingKey = false; break;
        case 7:
            st.editing = true;
            if (!m->waitingKey) m->waitingKey = true;
            else { m->setKey(0); m->waitingKey = false; }
            break;
        case 8: m->holdMode = !m->holdMode; break;
        case 4:
            // Drag handle: the module becomes the dragged one and is removed from the
            // favourites at once (FUN_1400b9940; the original iterates a copy of the list).
            s_dragMod = m;
            if (m) m_favorites.erase(std::remove(m_favorites.begin(), m_favorites.end(), m), m_favorites.end());
            break;
        case 5: removeFav = m; break;
        default: break;
        }
    };

    int idx = 0;                                                  // local_16ac
    for (Module* m : list) {
        if (m_category != -1 && binCategory(m->getCategory()) != m_category) continue;
        // window->DC.CursorPos.y (FUN_1400237d0()+0xd4) and GetCursorScreenPos().x (FUN_140056d60).
        const float cy = GetCurrentWindow()->DC.CursorPos.y;      // local_16a8
        s_dragX = (int)GetCursorScreenPos().x;
        if (s_dragMod) {
            const bool inside = s_dragY != 0 && cy < (float)s_dragY && (float)s_dragY < cy + 64.0f;
            if (inside) s_dragIdx = idx;
            if (cy + 64.0f < (float)s_dragY) s_dragIdx = idx + 1;
            if (inside || (s_dragIdx == 0 && idx == 0))
                Dummy(ImVec2(0, 68));                             // FUN_140088270: gap where it lands
        }
        cardDispatch(m);
        ++idx;
    }
    if (s_dragMod) Dummy(ImVec2(0, 68));
    End();
    PopStyleVar(1);
    PopStyleColor(1);
    if (removeFav) m_favorites.erase(std::remove(m_favorites.begin(), m_favorites.end(), removeFav), m_favorites.end());

    if (m_category == -1) renderFavoritesEdit(x, w);

    // Drop / floating card. The original copies ImGuiIO (FUN_14001df10) and reads
    // MouseDown[0] (+0x130) and MousePos.y (+0x12c); the recon reads it by reference.
    const ImGuiIO& io = GetIO();
    const bool wasDragging = s_dragMod != nullptr;                // local_16b3
    if (!io.MouseDown[0]) {
        if (wasDragging) {
            // FUN_1400b9b20: favourites.insert(begin() + idx, m). RECON: the index is clamped
            // to the list size (the original does not check it).
            size_t at = (size_t)(s_dragIdx < 0 ? 0 : s_dragIdx);
            if (at > m_favorites.size()) at = m_favorites.size();
            m_favorites.insert(m_favorites.begin() + at, s_dragMod);
        }
        s_dragMod = nullptr;
        s_dragY = 0;
    } else if (wasDragging) {
        SetNextWindowPos(ImVec2((float)s_dragX, io.MousePos.y - 32.0f), ImGuiCond_Always, ImVec2(0, 0));
        SetNextWindowSize(ImVec2(0, 64), ImGuiCond_Always);
        PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
        PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 0));        // 1.77 var 0xd
        PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));      // 1.77 var 1
        Begin("hover", nullptr, wf(0x45));
        cardDispatch(s_dragMod);
        s_dragY = (int)io.MousePos.y;
        End();
        PopStyleVar(1);
        PopStyleVar(1);
        PopStyleColor(1);
    }
}

// FUN_1401776c0 — "Edit"/"DONE" toggle for the favorites list.
void GUI::renderFavoritesEdit(int x, int w) {
    using namespace ImGui;
    ImVec2 ts = texSize("Edit");
    // dynamic: style_push_trace_2026-12-03.json -- "fav" (drawn only on the Favorites tab: the
    // call at 0x14017817d is gated on DAT_1404d8e38 == -1): SNWS 0x14017776c (0,20), SNWP
    // 0x1401777d3 (650,102), PSC 0x1401777ff..0x140177883, PSV 0x1401778a3, Begin 0x1401778b7
    // flags 0x2b, pops 0x140177b72 / 0x140177b7c. Matches.
    SetNextWindowSize(ImVec2(0, 20), ImGuiCond_Always);
    SetNextWindowPos(ImVec2((float)(x + w - (int)ts.x - 6), kY + 74), ImGuiCond_Always);
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    Begin("fav", nullptr, wf(0x2b));
    ImVec4 col = m_favHovered ? V(1, 1, 1) : V(0.34f, 0.36f, 0.38f);
    if (!m_favEdit) {
        if (texButton("Edit", "Edit", ts, C(col, 1.0f), C(col, 1.0f))) {
            m_favEdit = !m_favEdit;
            openModule(nullptr);
        }
    } else {
        pushFont(12.0f);
        PushStyleColor(ImGuiCol_Text, col);
        PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
        if (Button("DONE", ts)) {
            m_favEdit = !m_favEdit;
            openModule(nullptr);
        }
        PopStyleVar(1);
        PopStyleColor(1);
        popFont();
    }
    m_favHovered = IsItemHovered();
    End();
    PopStyleColor(4);
    PopStyleVar(1);
}

// FUN_1401750a0 — open a module's settings panel (null / same module closes it).
void GUI::openModule(Module* m) {
    if (!m_sidebar && (m == m_openModule || !m)) m_sidebar = true;
    else if (m) {
        m_openModule = m;
        m_sidebar = false;
        m_panelExtra = 0;
        m_focusSettings = true;
    }
    openSubPanel(nullptr);   // FUN_140178d10(.., 0)
}

// FUN_140178d10: the previous page keeps drawing while the panel slides out.
void GUI::openSubPanel(Setting* s) {
    if (s) m_subPanel = s;
    m_subClosed = s == nullptr;
}

// Setting vtable+0x30 (short text, written into a zeroed buffer) for the kinds the group
// widget FUN_140025f80 lists. `all` = the owning module's settings (the bool's +0x230 child
// list is the settings whose +0x228 is that bool).
static std::string settingSummaryText(const std::vector<std::unique_ptr<Setting>>* all, Setting* s) {
    if (auto* b = dynamic_cast<BoolSetting*>(s)) {
        // FUN_14001c740 (bool vtable 0x140442d10 +0x30). Children via FUN_14001c0d0 (+0x230).
        std::vector<Setting*> kids;
        if (all)
            for (auto& k : *all) if (k->parentSetting == b) kids.push_back(k.get());
        if (kids.size() == 1) {
            // child type 7 (colour) or 2 (bool) -> name if on; any other type -> nothing
            if (!dynamic_cast<ColorSetting*>(kids[0]) && !dynamic_cast<BoolSetting*>(kids[0])) return "";
        } else if (kids.size() > 1) {
            // name only when some child is type 8 (ChatColor, vtable 0x140442e98) and the bool
            // is on (FUN_14001c410); otherwise nothing
            for (Setting* k : kids)
                if (dynamic_cast<ChatColorSetting*>(k) && b->value) return b->name + ", ";
            return "";
        }
        return b->value ? b->name + ", " : "";       // LAB_14001ca66
    }
    if (dynamic_cast<ChatColorSetting*>(s)) return "";   // vtable 0x140442e98 +0x30 = 0x140004060 (no-op)
    if (auto* e = dynamic_cast<EnumSetting*>(s)) {
        // FUN_140022ad0 (enum vtable 0x140442ed8 +0x30): selected text (+0x258), then " " +
        // the +0x228 parent's name when that parent's type is 2 (bool), then ", ".
        std::string t;
        if (e->value >= 0 && e->value < (int)e->options.size()) t = e->options[e->value];
        Setting* par = e->parentSetting ? e->parentSetting : e->parentEnum;
        if (auto* pb = dynamic_cast<BoolSetting*>(par)) t += " " + pb->name;
        return t + ", ";
    }
    // UNSURE: the +0x30 slots of the other kinds are not translated here; no group lists them.
    return "";
}

// ---------------------------------------------------------------------------------------
// FUN_1400b7ad0 — the grey summary line on each card: every visible setting's short text
// (vtable+0x30) joined with ", ", cut off with " +N more" when it would overflow.
// ---------------------------------------------------------------------------------------
std::string GUI::moduleSummary(Module* m, int maxWidth) {
    const auto& all = m->getSettings();
    if (all.empty()) return "";
    using ImGui::CalcTextSize;
    std::string out;
    int extraW = (int)(CalcTextSize(" +00 more").x + 2.0f);
    bool overflow = false;
    int more = 0;
    for (auto& up : all) {
        Setting* s = up.get();
        // Hidden by an off bool parent (directly or through an enum parent) → skipped.
        Setting* p = s->parentSetting ? s->parentSetting : s->parentEnum;
        if (p) {
            if (auto* pb = dynamic_cast<BoolSetting*>(p)) { if (!pb->value) continue; }
            else {
                Setting* gp = p->parentSetting;
                if (auto* gb = dynamic_cast<BoolSetting*>(gp)) { if (!gb->value) continue; }
            }
        }
        std::string item;
        char buf[64];
        if (auto* b = dynamic_cast<BoolSetting*>(s)) {
            // FUN_14001c740: name when on — unless it owns non-bool/non-color children.
            auto kids = childrenOf(all, b);
            bool ok = kids.empty() ||
                      (kids.size() == 1 && (dynamic_cast<BoolSetting*>(kids[0]) || dynamic_cast<ColorSetting*>(kids[0])));
            // FUN_14001c740 0x14001ca54 loop: child type 8 = ChatColor (vtable 0x140442e98;
            // live registry: Team Color type 8, Item whitelist type 4).
            if (!ok && kids.size() > 1)
                for (Setting* k : kids) if (dynamic_cast<ChatColorSetting*>(k)) ok = true;
            if (ok && b->value) item = b->name + ", ";
        } else if (auto* i = dynamic_cast<IntSetting*>(s)) {
            // FUN_1401812a0 (int vtable 0x1404474a8 +0x30): hundredths (+0x25a) ->
            // sprintf(+0x250 "%.<precision>f", +0x260 = value/100); otherwise "%i" of +0x264.
            if (i->floatFlag) {
                char fmt[16];
                snprintf(fmt, sizeof(fmt), "%%.%if", i->precision);
                snprintf(buf, sizeof(buf), fmt, (double)((float)((double)i->value / 100.0)));
            } else {
                snprintf(buf, sizeof(buf), "%i", i->value);
            }
            item = std::string(buf) + " " + abbreviate(i->name) + ", ";
        } else if (auto* f = dynamic_cast<FloatSetting*>(s)) {
            snprintf(buf, sizeof(buf), "%.2f", f->value);
            item = std::string(buf) + " " + abbreviate(f->name) + ", ";
        } else if (auto* r = dynamic_cast<RangeSetting*>(s)) {
            // FUN_140165150: hundredths (+0x238) off -> "%.0f-%.0f". On -> each end gets
            // "%.0f" when FUN_140165040(v, precision) holds (v printed with `precision`
            // decimals and strtod'd back equals floorf(v), FUN_1400aa090), else
            // "%.<precision>f" (+0x339). Then " " + FUN_140164580(name) + ", ".
            char t[32];
            if (!r->hundredths) {
                snprintf(t, sizeof(t), "%.0f-%.0f", (double)r->lo, (double)r->hi);
            } else {
                auto whole = [&](float v) {   // FUN_140165040
                    char f[16], b[32];
                    snprintf(f, sizeof(f), "%%.%if", r->precision);
                    snprintf(b, sizeof(b), f, (double)v);
                    return (float)strtod(b, nullptr) == floorf(v);
                };
                char f[32];
                const std::string p = std::to_string(r->precision);
                snprintf(f, sizeof(f), "%%.%sf-%%.%sf", whole(r->lo) ? "0" : p.c_str(),
                         whole(r->hi) ? "0" : p.c_str());
                snprintf(t, sizeof(t), f, (double)r->lo, (double)r->hi);
            }
            item = std::string(t) + " " + abbreviate(r->name) + ", ";
        } else if (dynamic_cast<ChatColorSetting*>(s)) {
            // ChatColor vtable 0x140442e98 +0x30 = 0x140004060 (no-op): no text.
        } else if (auto* e = dynamic_cast<EnumSetting*>(s)) {
            // FUN_140022ad0: selected option (+ " <bool parent name>")
            if (e->value >= 0 && e->value < (int)e->options.size()) item = e->options[e->value];
            if (auto* pb = dynamic_cast<BoolSetting*>(e->parentSetting)) item += " " + pb->name;
            item += ", ";
        }
        if (item.empty()) continue;
        if (!overflow) {
            int need = (int)(CalcTextSize(out.c_str()).x + CalcTextSize(item.c_str()).x + (float)extraW * 0.75f);
            if (maxWidth < need) { overflow = true; ++more; }
            else out += item;
        } else {
            ++more;
        }
    }
    if (out.size() >= 2) out.resize(out.size() - 2);
    if (overflow && more > 0) {
        char t[32];
        snprintf(t, sizeof(t), " +%i more", more);
        out += t;
    }
    return out;
}

// ---------------------------------------------------------------------------------------
// FUN_14007fe20 — module card (520 x 58). Return codes: 1 toggle, 2 open settings,
// 3 edit bind, 4 drag (favorites), 5 remove favorite, 6 bind done, 7 (re)bind, 8 bind type.
// ---------------------------------------------------------------------------------------
int GUI::moduleCard(Module* m, bool editMode, bool dim, bool open) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return 0;
    const ImGuiStyle& style = GetStyle();
    ModState& st = m_mod[m];
    const bool en = m->isEnabled();
    const int key = m->getKey();

    const DWORD now = GetTickCount();
    const bool warnBound = st.warnType == 1 && now - st.warnTick < 3000;
    const bool warnGame  = st.warnType == 2 && now - st.warnTick < 3000;
    // module+0x228 (see ModState::enable): starts at 0 with target 0, like the original's
    // animator from registration; get(+0x216) at the card draw moves it.
    const float anim = st.enable.step(en) / 100.0f;

    const ImVec4 acc = accent();
    const ImU32 cAccent   = C(acc, 1.0f);
    const ImU32 cAccentA  = C(acc, anim);
    const ImU32 cOn       = C(0.15f, 0.15f, 0.16f);
    const ImU32 cOff      = C(0.121f, 0.121f, 0.133f);
    const ImU32 cIconBox  = C(0.18f, 0.18f, 0.2f, 0.3f);
    const ImU32 cStripOn  = C(0.18f, 0.18f, 0.2f);
    const ImU32 cStripOff = C(0.15f, 0.15f, 0.16f);
    const ImU32 cKnobOff  = C(0.35f, 0.36f, 0.38f, 0.7f);
    const ImU32 cToggleOff= C(0.23f, 0.23f, 0.25f, 0.7f);
    const ImU32 cGrey     = C(0.35f, 0.36f, 0.38f);
    const ImU32 cGreyHalf = C(0.35f, 0.36f, 0.38f, 0.5f);
    const ImU32 cLineHalf = C(0.23f, 0.23f, 0.25f, 0.5f);
    const ImU32 cLine     = C(0.23f, 0.23f, 0.25f);
    const ImU32 cText     = C(0.498f, 0.498f, 0.501f);
    const ImU32 cTextHalf = C(0.498f, 0.498f, 0.501f, 0.5f);
    const ImU32 cPillBg   = C(0.15f, 0.15f, 0.16f, 0.5f);
    const ImU32 cOrange   = C(0.92f, 0.505f, 0.17f);

    const std::string& name = m->getName();
    const ImVec2 size(520, 58);
    const ImGuiID id = win->GetID(name.c_str());
    const ImVec2 nameSz = CalcTextSize(name.c_str(), nullptr, true);   // default font
    ImRect bb(win->DC.CursorPos, win->DC.CursorPos + size);
    ItemSize(size, style.FramePadding.y);
    if (!ItemAdd(bb, id)) return 0;

    const float x0 = bb.Min.x, y0 = bb.Min.y, x1 = bb.Max.x, y1 = bb.Max.y;
    const float cy = y1 - size.y / 2.0f;
    const ImVec2 iconMax(x0 + 46, y1);
    const ImVec2 namePos(x0 + 58, y0);
    const float descX = x0 + 46 + 12 + 96;
    const ImRect strip(ImVec2(x1 - 20, y0), ImVec2(x1, y1));
    const ImVec2 tg(strip.Min.x - 46, (y1 - size.y / 2.0f) - 19.0f / 2.0f);
    const ImVec2 tgMax = tg + ImVec2(36, 19);
    const ImRect mainR(ImVec2(x0, y0), ImVec2(x1 - 92, y1));
    ImRect reorderR(ImVec2(x1 - 92, y0), ImVec2(x1 - 42, y1));
    ImRect deleteR(ImVec2(x1 - 42, y0), ImVec2(x1 - 17, y1));
    {
        ImVec2 c = reorderR.GetCenter(); reorderR = ImRect(c - ImVec2(10, 10), c + ImVec2(10, 10));
        ImVec2 d = deleteR.GetCenter();  deleteR  = ImRect(d - ImVec2(10, 10), d + ImVec2(10, 10));
    }

    const std::string kn = keyName(key);
    const std::string rebind = kn + " | REBIND";
    const char* label;
    if (!st.editing || m->waitingKey)
        label = m->waitingKey ? "X | Press a key" : (key ? kn.c_str() : "");
    else
        label = key ? rebind.c_str() : "BIND";
    const bool unboundIdle = !st.editing && key == 0;

    ImVec2 chk(18, 18);
    if (!st.editing || m->waitingKey) chk = ImVec2(0, 0);
    ImVec2 chkPos(tg.x - chk.x - 16, (y1 - size.y / 2.0f) - 9.0f);
    const ImRect chkR(chkPos, chkPos + chk + ImVec2(8, 0));
    if (!st.editing || m->waitingKey) chkPos.x = tg.x;

    pushFont(14.0f);
    const float lblW = CalcTextSize(label).x;
    popFont();
    const ImVec2 pillSz(lblW + 10, 18);
    ImVec2 pill(chkPos.x - (pillSz.x + 16), (y1 - size.y / 2.0f) - pillSz.y / 2.0f);
    ImVec2 pillMax = pill + pillSz + ImVec2(8, 0);
    if (unboundIdle) {
        float w = st.bindHover.step(st.bindHovered) + 18.0f;
        pill = pillMax - ImVec2(w, 18);
    }
    const ImRect pillR(pill, pillMax);

    const char* typeLbl = m->holdMode ? "     | Enables while held" : "     | Toggles on press";
    pushFont(14.0f);
    const float typeW = CalcTextSize(typeLbl).x;
    popFont();
    const ImVec2 typeSz(typeW + 10, 18);
    const ImVec2 typeP(pill.x - (typeSz.x + 16), (y1 - size.y / 2.0f) - typeSz.y / 2.0f);
    const ImRect typeR(typeP, typeP + typeSz + ImVec2(8, 0));

    const bool showBind = warnBound || st.editing || IsMouseHoveringRect(bb.Min, bb.Max) || key != 0;

    pushFont(15.0f);
    std::string desc = moduleSummary(m, (int)(pill.x - descX));
    popFont();
    if (warnBound) desc = "Must be bound to use";
    else if (warnGame) desc = "Use via keybind while in game";
    const ImVec2 descMin(descX, pill.y - 1.0f);
    const ImVec2 descMax(descX, descMin.y + 17.0f);

    // ---- interaction (sub-buttons first: the first hovered item wins)
    int ret = 0;
    bool held = false;
    bool hovReorder = false, hovDelete = false;
    if (editMode) {
        ImGuiID rid = win->GetID((name + "arr").c_str());
        ItemAdd(reorderR, rid);
        if (ButtonBehavior(reorderR, rid, &hovReorder, &held, ImGuiButtonFlags_PressedOnClick)) ret = 4;
        ImGuiID did = win->GetID((name + "delete").c_str());
        ItemAdd(deleteR, did);
        if (ButtonBehavior(deleteR, did, &hovDelete, &held)) ret = 5;
    }
    if (!st.editing && !editMode) {
        ImGuiID bid = win->GetID((name + "bind").c_str());
        ItemAdd(pillR, bid);
        if (ButtonBehavior(pillR, bid, &st.bindHovered, &held)) ret = key == 0 ? 7 : 3;
    }
    bool hovChk = false, hovType = false;
    if (st.editing && !editMode) {
        ImGuiID oid = win->GetID((name + "bind_ok").c_str());
        ItemAdd(chkR, oid);
        if (ButtonBehavior(chkR, oid, &hovChk, &held)) ret = 6;
        ImGuiID sid = win->GetID((name + "bind_set").c_str());
        ItemAdd(pillR, sid);
        if (ButtonBehavior(pillR, sid, &st.bindHovered, &held)) ret = 7;
        if (!m->isKeybindOnly()) {
            ImGuiID tid = win->GetID((name + "bind_type").c_str());
            ItemAdd(typeR, tid);
            if (ButtonBehavior(typeR, tid, &hovType, &held)) ret = 8;
        }
    }
    bool hovCard = false;
    if (!editMode) {
        bool hovStrip = false;
        ImGuiID sid = win->GetID((name + "set").c_str());
        ItemAdd(strip, sid);
        if (ButtonBehavior(strip, sid, &hovStrip, &held)) ret = 2;
        if (ButtonBehavior(bb, id, &hovCard, &held)) ret = 1;
    }

    // ---- drawing
    ImDrawList* dl = win->DrawList;
    if (!editMode) {
        RenderFrame(bb.Min + ImVec2(0, 2), bb.Max + ImVec2(0, 2), IM_COL32(0, 0, 0, 0x19), false, 6.0f);
        RenderFrame(bb.Min, bb.Max, en ? cOn : cOff, false, 6.0f);
    } else {
        RenderFrame(bb.Min, bb.Max, cOff, false, 6.0f);
        RenderFrame(mainR.Min, mainR.Max, cOn, false, 6.0f);
    }
    dl->AddRectFilled(bb.Min, iconMax, cIconBox, 6.0f, corners(5));
    dl->AddRectFilled(bb.Min, iconMax, warnBound ? cOrange : cAccentA, 6.0f, corners(5));

    const ImVec2 its = texSize(name);
    const ImVec2 io((float)(int)((iconMax.x - x0) / 2.0f - (float)((int)its.x / 2)),
                    (float)(int)((iconMax.y - y0) / 2.0f - (float)((int)its.y / 2)));
    dl->AddImage(tex(name), bb.Min + io, bb.Min + io + its, ImVec2(0, 0), ImVec2(1, 1), cGrey);
    dl->AddImage(tex(name), bb.Min + io, bb.Min + io + its, ImVec2(0, 0), ImVec2(1, 1),
                 warnBound ? IM_COL32_WHITE : C(1, 1, 1, anim));

    if (!editMode) {
        dl->AddRectFilled(strip.Min, strip.Max, en ? cStripOn : cStripOff, 4.0f, corners(10));
        ImVec2 gs = texSize("Group");
        ImVec2 gp = strip.Min + ImVec2(8, 22);
        dl->AddImage(tex("Group"), gp, gp + gs, ImVec2(0, 0), ImVec2(1, 1),
                     open ? IM_COL32_WHITE : (en ? cGrey : cGreyHalf));
    }
    if (hovCard) RenderFrame(bb.Min, bb.Max, IM_COL32(255, 255, 255, 5), false, 4.0f);

    PushStyleColor(ImGuiCol_Text, en ? IM_COL32_WHITE : cText);
    pushFont(16.0f, true);
    RenderTextClipped(namePos + style.FramePadding, bb.Max - style.FramePadding, name.c_str(), nullptr,
                      &nameSz, ImVec2(0, 0.5f), &bb);
    popFont();
    PopStyleColor(1);

    if (!editMode && showBind) {
        if (st.editing && !m->waitingKey) {
            if (hovChk) pillFilled(dl, chkR.Min, chkR.Max, en ? cLine : cLineHalf);
            pillOutline(dl, chkR.Min, chkR.Max, cAccent, 1.0f);
            ImVec2 cp = chkR.Min + ImVec2(7, 5);
            dl->AddImage(tex("Check"), cp, cp + ImVec2(11, 9), ImVec2(0, 0), ImVec2(1, 1), cAccent);
        }
        if (!en) pillFilled(dl, pillR.Min, pillR.Max, cPillBg);
        if (st.bindHovered) pillFilled(dl, pillR.Min, pillR.Max, warnBound ? cOrange : (en ? cLine : cLineHalf));
        pillOutline(dl, pillR.Min, pillR.Max, warnBound ? cOrange : (en ? cLine : cLineHalf), 1.0f);
        if (!unboundIdle) {
            if (!m->isKeybindOnly() && st.editing && !m->waitingKey && key != 0) {
                if (hovType) pillFilled(dl, typeR.Min, typeR.Max, en ? cLine : cLineHalf);
                pillOutline(dl, typeR.Min, typeR.Max, en ? cLine : cLineHalf, 1.0f);
                pushFont(14.0f);
                ImVec2 sp = typeR.Min + ImVec2(7, 4);
                dl->AddImage(tex("Switch"), sp, sp + ImVec2(14, 10), ImVec2(0, 0), ImVec2(1, 1), cText);
                PushStyleColor(ImGuiCol_Text, en ? cText : cTextHalf);
                RenderTextClipped(typeR.Min + ImVec2(0, 1), typeR.Max, typeLbl, nullptr, nullptr,
                                  ImVec2(0.5f, 0.5f), &bb);
                PopStyleColor(1);
                popFont();
            }
            pushFont(14.0f);
            PushStyleColor(ImGuiCol_Text, warnBound ? cOrange : (en ? cText : cTextHalf));
            RenderTextClipped(pillR.Min + ImVec2(0, 1), pillR.Max, label, nullptr, nullptr,
                              ImVec2(0.5f, 0.5f), &bb);
            PopStyleColor(1);
            popFont();
        } else if (!st.bindHovered) {
            ImVec2 bp = pillR.Min + ImVec2(5, 5);
            dl->AddImage(tex("Bind"), bp, bp + ImVec2(8, 8), ImVec2(0, 0), ImVec2(1, 1), en ? cGrey : cGreyHalf);
        } else {
            ImVec2 ep = pillR.Min + ImVec2((pillR.Max.x - pillR.Min.x) / 2.0f - 5.0f, 3.5f);
            dl->AddImage(tex("Edit_Bind"), ep, ep + ImVec2(10, 10), ImVec2(0, 0), ImVec2(1, 1), en ? cGrey : cGreyHalf);
        }
    }

    if (!st.editing) {
        pushFont(15.0f);
        PushStyleColor(ImGuiCol_Text, warnBound ? cOrange : (en ? cText : cTextHalf));
        RenderTextClipped(descMin, descMax, desc.c_str(), nullptr, nullptr, ImVec2(0, 0.5f), &bb);
        PopStyleColor(1);
        popFont();
    }

    if (!editMode) {
        if (!en) pillOutline(dl, tg, tgMax, cToggleOff, 2.0f);
        else     pillFilled(dl, tg, tgMax, cAccentA);
        float k = (m->isKeybindOnly() && key != 0) ? 0.5f : anim;
        ImVec2 knob(tg.x + k * 16.0f + 10.0f, tgMax.y - (tgMax.y - tg.y) / 2.0f);
        dl->AddCircleFilled(knob, 6.5f, en ? IM_COL32_WHITE : cKnobOff, 50);
    } else {
        ImU32 rc = cGrey;
        if (hovReorder) { dl->AddCircleFilled(reorderR.GetCenter(), 10.0f, cStripOn, 12); rc = IM_COL32_WHITE; }
        dl->AddImage(tex("Reorder"), reorderR.Min, reorderR.Max, ImVec2(0, 0), ImVec2(1, 1), rc);
        ImU32 dc = cGrey;
        if (hovDelete) { dl->AddCircleFilled(deleteR.GetCenter(), 10.0f, cStripOn, 12); dc = IM_COL32_WHITE; }
        dl->AddImage(tex("Delete"), deleteR.Min + ImVec2(1, 1), deleteR.Max - ImVec2(1, 1),
                     ImVec2(0, 0), ImVec2(1, 1), dc);
    }
    if (dim) RenderFrame(bb.Min, bb.Max, IM_COL32(0, 0, 0, 0x30), false, 6.0f);
    return ret;
}

// ---------------------------------------------------------------------------------------
// Setting widgets
// ---------------------------------------------------------------------------------------
// FUN_140087730 — label + 36x19 pill toggle, right-aligned.
static bool toggleWidget(const char* label, const char* idStr, bool* v, ImVec2 tsz, float anim) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiStyle& st = GetStyle();
    const ImU32 cAcc = C(accent(), 1.0f);
    const ImU32 cKnobOff = C(0.28f, 0.29f, 0.3f);
    const ImU32 cOutline = C(0.23f, 0.23f, 0.25f, 0.5f);
    const ImU32 cText = *v ? IM_COL32(0xd2, 0xd2, 0xd2, 0xff) : C(0.38f, 0.39f, 0.41f);
    ImGuiID id = win->GetID(idStr);
    ImVec2 lsz = CalcTextSize(label, nullptr, true);
    ImVec2 pos = win->DC.CursorPos;
    float w = (win->Rect().Max.x - pos.x) - st.FramePadding.x;
    if (!label[0]) w = tsz.x;
    ImRect bb(pos, pos + ImVec2(w, lsz.y + st.FramePadding.y * 2.0f));
    ItemSize(bb, st.FramePadding.y);
    if (!ItemAdd(bb, id)) return false;
    ImVec2 tMax = bb.Max, tMin = bb.Max - tsz;
    bool hov = false, held = false;
    bool pressed = ButtonBehavior(bb, id, &hov, &held);
    if (pressed) { *v = !*v; MarkItemEdited(id); }
    ImDrawList* dl = win->DrawList;
    dl->AddText(ImVec2(bb.Min.x, bb.Min.y + st.FramePadding.y), cText, label);
    if (!*v) pillOutline(dl, tMin, tMax, cOutline, 2.0f);
    else     pillFilled(dl, tMin, tMax, cAcc);
    float kx = anim < 0 ? (*v ? 26.0f : 10.0f) : anim * 16.0f + 10.0f;
    ImVec2 knob(tMin.x + kx, tMax.y - (tMax.y - tMin.y) / 2.0f);
    dl->AddCircleFilled(knob, 6.5f, *v ? IM_COL32_WHITE : cKnobOff, 50);
    return pressed;
}

// FUN_14008b1d0 — label (15 px, grey) + value input on the right, then a 14-px slider
// with a 2-px track (accent left of the grab) and a round grab.
static bool sliderWidget(const char* label, const char* idStr, ImGuiDataType type, void* v,
                         const void* vmin, const void* vmax, const char* fmt) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& st = GetStyle();
    ImGuiID id = win->GetID(idStr);
    const bool active = GetActiveID() == id;
    ImVec4 acc = accent();
    ImU32 cAcc = active ? C(acc.x - 0.1f, acc.y - 0.1f, acc.z - 0.1f, acc.w) : C(acc, 1.0f);
    const ImU32 cTrack = C(0.32f, 0.33f, 0.35f);
    const ImU32 cLabel = C(0.49f, 0.49f, 0.49f);

    ImVec2 pos = win->DC.CursorPos;
    float W = (win->Rect().Max.x - pos.x) - st.FramePadding.x;
    pushFont(15.0f);
    ImVec2 lsz = CalcTextSize(label, nullptr, true);
    float valW = CalcTextSize("AA.AA", nullptr, true).x;
    popFont();
    ImVec2 labelPos = pos + ImVec2(0, 6) - ImVec2(0, 3);
    ImVec2 box(valW, lsz.y + 2.0f);
    ImVec2 dashPos((pos.x + W - box.x) - 5.0f, pos.y + box.y);

    // value box
    char inId[300];
    snprintf(inId, sizeof(inId), "##%sin", idStr);
    float indent = (W - box.x) - 5.0f;
    Indent(indent);
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    pushFont(15.0f);
    // FUN_14008e450(label "", GetID("%sin"), box, type, v, step NULL, step_fast NULL, fmt,
    // 0x40000000, 6): the no-step path -- DataTypeFormatString into a 6-byte buffer, CharsDecimal
    // added, FUN_140099ba0 with flags | AutoSelectAll | NoMarkEdited (0x200010), 0x40000000 =
    // right-aligned text (ReconRightAlign); on true DataTypeApplyOpFromText and
    // MarkItemEdited(LastItemId) if the value changed. Nothing clamps the typed value to
    // [vmin, vmax] (no clamp in FUN_14008b1d0 either).
    bool changed = false;
    {
        char buf[64];
        DataTypeFormatString(buf, 6, type, v, fmt);
        PushItemFlag(ImGuiItemFlags_NoMarkEdited, true);
        const bool ok = InputTextEx(inId, nullptr, buf, 6, box,
                                    ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll
                                    | ImGuiInputTextFlags_ReconRightAlign);
        PopItemFlag();
        if (ok) {
            changed = DataTypeApplyFromText(buf, type, v, fmt);
            if (changed) MarkItemEdited(g.LastItemData.ID);
        }
    }
    popFont();
    ItemSize(ImVec2(0, 4) + ImVec2(0, 6), st.FramePadding.y);
    PopStyleColor(1);
    PopStyleVar(2);
    Unindent(indent);
    win->DC.CursorPos.y += 2.0f;

    const float sh = 14.0f;
    ImVec2 sp = win->DC.CursorPos;
    ImRect bb(sp, sp + ImVec2(W, sh));
    ItemSize(bb, st.FramePadding.y);
    if (!ItemAdd(bb, id)) return false;   // FUN_14008b1d0 returns 0 here even if the box changed
    // 1.77 SliderScalar activation (FUN_14008b1d0): FocusableItemRegister || (hovered && click)
    // || NavActivateId || NavInputId -> SetActiveID, SetFocusID, FocusWindow, nav dir L|R. The
    // temp-input start (focus / Ctrl+click / NavInputId) is computed but never used (no
    // TempInputScalar call). 1.93 merges the focus/nav-input cases into NavActivateId.
    const bool hovered = ItemHoverable(bb, id, g.LastItemData.ItemFlags);
    if (!TempInputIsActive(id)) {
        const bool clicked = hovered && g.IO.MouseClicked[0];
        if (clicked || g.NavActivateId == id) {
            SetActiveID(id, win);
            SetFocusID(id, win);
            FocusWindow(win);
            g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
        }
    }

    ImDrawList* dl = win->DrawList;
    dl->AddImage(tex("Dashes"), dashPos + ImVec2(5, 2), dashPos + ImVec2(38, 1) + ImVec2(5, 2),
                 ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0xff, 0xff, 0xff, 0x80));
    pushFont(15.0f);
    dl->AddText(labelPos, cLabel, label);
    popFont();

    ImRect grab;
    // FUN_14008abb0 (slider behaviour) || box changed -> MarkItemEdited(slider id) (FUN_140049430)
    const bool dragged = SliderBehavior(bb, id, type, v, vmin, vmax, fmt, 0, &grab);
    changed = dragged || changed;
    if (changed) MarkItemEdited(id);

    const float th = 2.0f;
    ImVec2 L(bb.Min.x, bb.Min.y + (sh / 2.0f - 1.0f));
    ImVec2 R(bb.Max.x, bb.Min.y + sh / 2.0f + th / 2.0f);
    float gc = grab.Min.x + (grab.Max.x - grab.Min.x) / 2.0f;
    float gw = 14.0f;
    ImVec2 l1(gc - gw / 2.0f - 3.0f, R.y), r0(gc + gw / 2.0f + 3.0f, L.y);
    if (L.x < l1.x) pillFilled(dl, L, l1, cAcc);
    if (r0.x < R.x) pillFilled(dl, r0, R, cTrack);
    if (active) gw += 2.0f;
    dl->AddCircleFilled(ImVec2(gc, bb.Min.y + (bb.Max.y - bb.Min.y) / 2.0f), gw / 2.0f, cAcc, 25);
    return changed;
}

// FUN_14008e060 — round v to `prec` decimals: step = DAT_1404431f8[prec] (1, 0.1, ... 1e-9)
// for prec 0..9, else powf(10, -prec); m = fmodf(|v|, step); round half-up on the magnitude.
static float roundToPrecision(float v, int prec) {
    static const float kStep[10] = { 1.0f, 0.1f, 0.01f, 0.001f, 0.0001f, 1e-05f, 1e-06f, 1e-07f, 1e-08f, 1e-09f };
    const float step = (prec >= 0 && prec < 10) ? kStep[prec] : powf(10.0f, (float)-prec);
    float a = std::fabs(v);
    const float m = fmodf(a, step);
    a = (step * 0.5f < m) ? a + (step - m) : a - m;
    return v >= 0.0f ? a : -a;
}

// FUN_1400840c0 — 1.77 SliderCalcRatioFromValueT<float>(v, vmin, vmax, power, linear_zero_pos).
static float rangeRatio(float v, float vmin, float vmax, float power, float lz) {
    if (vmin == vmax) return 0.0f;
    const bool is_power = power < 0.99999f || power > 1.00001f;
    const float vc = vmin < vmax ? ImClamp(v, vmin, vmax) : ImClamp(v, vmax, vmin);
    if (is_power) {
        if (vc < 0.0f) {
            const float f = 1.0f - (vc - vmin) / (ImMin(0.0f, vmax) - vmin);
            return (1.0f - powf(f, 1.0f / power)) * lz;
        }
        const float f = (vc - ImMax(0.0f, vmin)) / (vmax - ImMax(0.0f, vmin));
        return lz + powf(f, 1.0f / power) * (1.0f - lz);
    }
    return (vc - vmin) / (vmax - vmin);
}

// FUN_14008c020 — range behaviour + render on bb. DAT_1404fe1b8 / DAT_1404fe1bc: the grab
// being dragged this frame / the grab that was dragged last frame (1 = lo, 2 = hi).
static int s_rangeGrab = 0;      // DAT_1404fe1b8
static int s_rangeGrabPrev = 0;  // DAT_1404fe1bc
static bool rangeBehavior(const ImRect& bb, ImGuiID id, float* lo, float* hi, float vmin, float vmax,
                          float power, int prec) {
    using namespace ImGui;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = GetCurrentWindow();
    const ImVec4 acc = accent();
    const ImU32 cAcc = C(acc.x, acc.y, acc.z, acc.w);
    const ImU32 cHi = C((float)(acc.x + 0.1), (float)(acc.y + 0.1), (float)(acc.z + 0.1), 1.0f);
    const ImU32 cTrack = C(0.32f, 0.33f, 0.35f);
    (void)C(0.38f, 0.39f, 0.41f);   // computed by the original, never used
    const bool active = GetActiveID() == id;
    const float G = g.Style.GrabMinSize;
    const float usable = bb.GetWidth() - 2.0f * G;
    const float xlo = bb.Min.x + G;
    const float xhi = bb.Max.x - G;

    float lz;
    if (vmin * vmax < 0.0f) {
        const float a = powf(std::fabs(0.0f - vmin), 1.0f / power);
        const float b = powf(std::fabs(vmax - 0.0f), 1.0f / power);
        lz = a / (a + b);
    } else {
        lz = vmin < 0.0f ? 1.0f : 0.0f;
    }

    // The original (1.77) hover-tests bb here a second time. 1.93 counts every ItemHoverable
    // with the hovered id as a separate item and shows a "conflicting ID" error, so the hover
    // result of the caller's ItemHoverable (same bb, same id, this frame) is reused instead.
    if (g.HoveredId == id && g.IO.MouseClicked[0]) {
        SetActiveID(id, window);
        FocusWindow(window);
    }

    bool changed = false;
    float v = 0.0f;
    if (g.ActiveId == id) {
        if (!g.IO.MouseDown[0]) {
            SetActiveID(0, GetCurrentWindow());
        } else {
            const float half = G / 2.0f;
            float t = usable > 0.0f ? ImClamp((g.IO.MousePos.x - xlo) / usable, 0.0f, 1.0f) : 0.0f;
            v = roundToPrecision(ImLerp(vmin, vmax, t), prec);
            int sel = 0;
            if (*lo != v || *hi != v) {
                const float dl = std::fabs(*lo - v), dh = std::fabs(*hi - v);
                const float diff = ImMax(dl, dh) - ImMin(dl, dh);
                if (diff <= 0.05)
                    sel = s_rangeGrabPrev == 1 ? 1 : (s_rangeGrabPrev == 2 ? 2 : 0);
                else if (dh <= dl) { if (dh < dl) sel = 2; }
                else sel = 1;
            }
            const float off = sel == 1 ? half : (sel == 2 ? -half : 0.0f);
            t = usable > 0.0f ? ImClamp((g.IO.MousePos.x + off - xlo) / usable, 0.0f, 1.0f) : 0.0f;
            v = roundToPrecision(ImLerp(vmin, vmax, t), prec);
            if (*lo != v || *hi != v) {
                s_rangeGrab = std::fabs(*hi - v) <= std::fabs(*lo - v) ? 2 : 1;
                changed = true;
            }
        }
    }
    if (!changed) {
        s_rangeGrab = 0;
        s_rangeGrabPrev = 0;
    } else if (s_rangeGrabPrev == 0 || s_rangeGrabPrev == s_rangeGrab) {
        if (s_rangeGrab == 1) *lo = v;
        if (s_rangeGrab == 2) *hi = v;
        s_rangeGrabPrev = s_rangeGrab;
    } else {
        if (s_rangeGrabPrev == 1 && s_rangeGrab == 2) *lo = (float)(*hi - 0.01);
        if (s_rangeGrabPrev == 2 && s_rangeGrab == 1) *hi = (float)(*lo + 0.01);
    }
    const float sl = (active && s_rangeGrab == 1) ? 1.0f : 0.0f;
    const float sh = (active && s_rangeGrab == 2) ? 1.0f : 0.0f;

    ImDrawList* dl = window->DrawList;
    // Left arrow at the lo grab
    const float gxlo = floorf(ImLerp(xlo, xhi, rangeRatio(*lo, vmin, vmax, power, lz)));
    ImVec2 ls = texSize("LeftArrow");
    const int lhw = (int)(ls.x * 0.5), lhh = (int)(ls.y * 0.5);
    const ImRect L(ImVec2(gxlo - lhw, bb.Min.y + 0.0f), ImVec2(gxlo, bb.Min.y + 0.0f + lhh));
    dl->AddImage(tex("LeftArrow"), L.Min - ImVec2(sl, sl), L.Max + ImVec2(sl, sl), ImVec2(0, 0), ImVec2(1, 1),
                 (active && s_rangeGrab == 1) ? cHi : cAcc);
    // Right arrow at the hi grab
    const float gxhi = floorf(ImLerp(xlo, xhi, rangeRatio(*hi, vmin, vmax, power, lz)));
    ImVec2 rs = texSize("RightArrow");
    const int rhw = (int)(rs.x * 0.5), rhh = (int)(rs.y * 0.5);
    const ImRect R(ImVec2(gxhi, bb.Min.y + 0.0f), ImVec2(gxhi + rhw, bb.Min.y + 0.0f + rhh));
    dl->AddImage(tex("RightArrow"), R.Min - ImVec2(sh, sh), R.Max + ImVec2(sh, sh), ImVec2(0, 0), ImVec2(1, 1),
                 (active && s_rangeGrab == 2) ? cHi : cAcc);

    // FUN_140072710(dl, min, max, col, 30, 1.0) bars
    const float midY = L.Min.y + (L.Max.y - L.Min.y) / 2.0f;
    ImRect mid(ImVec2(L.Min.x, midY), ImVec2(R.Max.x, midY));
    mid.Min.x += G + 3.0f; mid.Min.y -= 1.0f;
    mid.Max.x -= G + 3.0f; mid.Max.y += 1.0f;
    if (mid.Max.x - mid.Min.x > 2.0f) pillFilled(dl, mid.Min, mid.Max, active ? cHi : cAcc);
    const ImVec2 l0(bb.Min.x, midY - 1.0f), l1(L.Min.x - 3.0f, midY + 1.0f);
    const ImVec2 r0(R.Max.x + 3.0f, midY - 1.0f), r1(bb.Max.x, midY + 1.0f);
    if (l1.x > l0.x) pillFilled(dl, l0, l1, cTrack);
    if (r1.x > r0.x) pillFilled(dl, r0, r1, cTrack);
    return changed;
}

// FUN_14008e450 (no-step path) — value box: DataTypeFormatString into a `bufSize` buffer,
// CharsDecimal added (flags had no hex/scientific), custom InputTextEx FUN_140099ba0 with
// flags | AutoSelectAll | NoMarkEdited (0x200010); on true DataTypeApplyOpFromText and
// MarkItemEdited(LastItemId) if the value changed.
// Flag 0x40000000 (passed by FUN_14008d220) makes FUN_140099ba0 right-align the text
// (0x14009c8ae); ported into the vendored ImGui as ImGuiInputTextFlags_ReconRightAlign.
static bool rangeValueBox(const char* idLabel, float* p, const ImVec2& size, const char* fmt, int bufSize) {
    using namespace ImGui;
    char buf[64];
    DataTypeFormatString(buf, bufSize, ImGuiDataType_Float, p, fmt);
    PushItemFlag(ImGuiItemFlags_NoMarkEdited, true);
    bool ok = InputTextEx(idLabel, nullptr, buf, bufSize, size,
                          ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll
                          | ImGuiInputTextFlags_ReconRightAlign);
    PopItemFlag();
    bool changed = false;
    if (ok) {
        changed = DataTypeApplyFromText(buf, ImGuiDataType_Float, p, fmt);
        if (changed) MarkItemEdited(GImGui->LastItemData.ID);
    }
    return changed;
}

// FUN_14008d220 (label, idStr, size(unused), lo, hi, vmin, vmax, fmt, power) — literal.
// Caller FUN_140164c50: fmt = hundredths(+0x238) ? "%.2f" : "%.0f", power = 1.0.
static bool rangeWidget(const char* label, const char* idStr, float* lo, float* hi, float vmin, float vmax,
                        const char* fmt, float power) {
    using namespace ImGui;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = GetCurrentWindow();
    if (window->SkipItems) return false;
    const ImGuiStyle& st = g.Style;
    const ImU32 cLabel = C(0.49f, 0.49f, 0.49f);
    char idBuf[300];
    snprintf(idBuf, sizeof(idBuf), "##%sin", idStr);    // id1 = GetID("%sin")
    char id2Buf[300];
    snprintf(id2Buf, sizeof(id2Buf), "##%sin2", idStr); // id2 = GetID("%sin2")
    const ImGuiID id = window->GetID(idStr);

    const ImVec2 pos = window->DC.CursorPos;
    const float W = (window->Rect().Max.x - pos.x) - st.FramePadding.x;
    ImVec2 lsz(0, 0);
    float boxW = 0.0f;
    {   // pushFont (FUN_14019a450) returns whether it pushed; the recon's always pushes
        pushFont(14.0f);
        lsz = CalcTextSize(label, nullptr, true);
        boxW = CalcTextSize("00000").x;
        popFont();
    }
    const ImRect labelR(pos + ImVec2(0, 6) - ImVec2(0, 3), pos + ImVec2(0, 6) + lsz - ImVec2(0, 3));
    const ImVec2 box(boxW, lsz.y + 2.0f);
    const ImVec2 iconSz(18, 9);
    const float indent = W - (box.x * 2.0f + iconSz.x);

    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    Indent(indent);
    pushFont(14.0f);
    const bool c1 = rangeValueBox(idBuf, lo, box, fmt, 5);
    const ImVec2 r1max = GetItemRectMax();
    const ImVec2 ip(GetItemRectMax().x + 4.0f + 4.0f, GetItemRectMin().y + 4.0f);
    window->DrawList->AddImage(tex("Range"), ip, ip + ImVec2(12, 9), ImVec2(0, 0), ImVec2(1, 1), 0xffffffff);
    SameLine(0, -1);
    Dummy(iconSz);
    SameLine(0, -1);
    const bool c2 = rangeValueBox(id2Buf, hi, box, fmt, 5);
    const ImVec2 r2max = GetItemRectMax();
    if (c1 && *hi < *lo) *lo = (float)(*hi - 0.01);
    if (c2 && *hi < *lo) *hi = (float)(*lo + 0.01);
    const bool changed = c1 || c2;
    popFont();
    ItemSize(ImVec2(0, 4) + ImVec2(0, 6), st.FramePadding.y);
    Unindent(indent);
    PopStyleColor(1);
    PopStyleVar(2);

    const ImRect bb(window->DC.CursorPos, window->DC.CursorPos + ImVec2(W + 4.0f, 14.0f));
    ItemSize(bb, st.FramePadding.y);
    if (!ItemAdd(bb, id)) return false;

    // 1.77 SliderScalar activation (temp-input start computed but unused by the original)
    const bool hovered = ItemHoverable(bb, id, g.LastItemData.ItemFlags);
    if (!TempInputIsActive(id)) {
        const bool clicked = hovered && g.IO.MouseClicked[0];
        if (clicked || g.NavActivateId == id) {
            SetActiveID(id, window);
            SetFocusID(id, window);
            FocusWindow(window);
            g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
        }
    }

    // "Dashes" under each value box, tint 0x80ffffff
    for (const ImVec2& m : { r1max, r2max })
        window->DrawList->AddImage(tex("Dashes"), m - ImVec2(38, 1) + ImVec2(4, 2), m + ImVec2(4, 2),
                                   ImVec2(0, 0), ImVec2(1, 1), 0x80ffffff);
    {
        pushFont(15.0f);
        window->DrawList->AddText(labelR.Min, cLabel, label);
        popFont();
    }

    const bool r = rangeBehavior(bb, id, lo, hi, vmin, vmax, power, 2);
    if (changed || r) MarkItemEdited(id);
    return changed || r;
}

// FUN_1400334c0 -- the GUI Theme widget (vtable 0x140443120 slot 0): an int slider 0..6 over
// the INTERNAL theme index (+0x64c), drawn as 7 colour segments (DAT_1404e8a50) with the
// "Gui_Nipple" texture as the knob, the name on the left and the theme name right-aligned
// above. ImGui 1.77 -> 1.93: FocusableItemRegister is gone (SliderScalar's 1.93 activation
// test is used: click or nav-activate), SliderBehavior has no power argument (1.0 = linear).
static const char* const kThemeNamesInternal[7] =                       // PTR table 0x1404e8a70
    { "Cherry", "Fire", "Gold", "Mint", "Cobalt", "Amethyst", "Watermelon" };
static const int kThemeDisplayToInternalG[7] = { 0, 4, 3, 2, 1, 6, 5 };
static ImU32 themeColorInternal(int i) {                                 // DAT_1404e8a50[i]
    for (int d = 0; d < 7; ++d) if (kThemeDisplayToInternalG[d] == i) return kThemeColors[d];
    return kThemeColors[1];
}
static bool themeSlider(EnumSetting* s) {
    using namespace ImGui;
    int value = (s->value >= 0 && s->value < 7) ? kThemeDisplayToInternalG[s->value] : 4;   // +0x64c
    const int vmin = 0, vmax = 6;                                        // local_188 / local_1a8
    const char* themeName = kThemeNamesInternal[value];                  // read before any change
    const float h = 12.0f;
    ImGuiWindow* window = GetCurrentWindow();
    if (window->SkipItems) return false;
    pushFont(14.0f);
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    // 0x1400335b5: GetID(setting+0x10c), the key FUN_140034470 writes with "%s%i%i" (name,
    // ctx, idx). The Options ctor builds GUI Theme with ctx = entry id (-4) and idx 7
    // (0x14017a4a4..0x14017a4c1) -> "GUI Theme-47"; the recon's keyCtx rule gives the same.
    char key10c[0x100];
    {
        Module* owner = ModuleManager::get().featureById(-4);
        snprintf(key10c, sizeof(key10c), "%s%i%i", s->name.c_str(),
                 s->keyCtx >= 0 ? s->keyCtx : (owner ? owner->getId() : -4), s->index);
    }
    const ImGuiID id = window->GetID(key10c);
    // FUN_140023760(window) = ImRect(Pos, Pos + Size) (window->Rect()); +8 is its Max.x.
    // style+0x38 = FramePadding. (Was ContentRegionRect.Max.x -- narrower by the padding.)
    const float w = (window->Rect().Max.x - window->DC.CursorPos.x) - style.FramePadding.x;
    char nameId[256] = {};
    snprintf(nameId, sizeof(nameId), "%sname", s->name.c_str());
    const ImGuiID id2 = window->GetID(nameId);
    const ImVec2 labelSize = CalcTextSize(s->name.c_str(), nullptr, true, -1.0f);
    const ImVec2 labelPos = window->DC.CursorPos;                        // local_190
    const ImRect labelBb(labelPos, labelPos + labelSize);
    ItemSize(labelBb, -1.0f);
    if (!ItemAdd(labelBb, id2)) { popFont(); return false; }
    const ImRect frame(window->DC.CursorPos, window->DC.CursorPos + ImVec2(w, h));
    const ImRect total(frame.Min, frame.Max);
    ItemSize(total, -1.0f);
    if (!ItemAdd(total, id, &frame)) { popFont(); return false; }
    const bool hovered = ItemHoverable(frame, id, ImGuiItemFlags_None);
    const bool clicked = hovered && g.IO.MouseClicked[0];
    if (clicked || g.NavActivateId == id) {
        SetActiveID(id, window);
        SetFocusID(id, window);
        FocusWindow(window);
        g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
    }
    const int n = vmax + 1;
    const int seg = (int)(w / (float)n - 1.0);                           // local_330
    double x = 1.0;
    for (int i = 0; i < n; ++i) {
        const ImVec2 p0((float)(frame.Min.x + x), (float)((frame.Min.y + h / 2.0) - 2.0 / 2.0));
        window->DrawList->AddRectFilled(p0, p0 + ImVec2((float)seg, 2.0f), themeColorInternal(i), 0.0f);
        x = x + seg + 1.0;
    }
    ImRect grab;
    const bool changed = SliderBehavior(frame, id, ImGuiDataType_S32, &value, &vmin, &vmax, "%i", 0, &grab);   // DAT_140425944 "%i"
    if (changed) {
        MarkItemEdited(id);
        for (int d = 0; d < 7; ++d) if (kThemeDisplayToInternalG[d] == value) s->value = d;   // +0x648 refresh
    }
    const ImVec2 ts = texSize("Gui_Nipple");
    const int texW = (int)ts.x, texH = (int)ts.y;
    const double free = (double)(seg - texW);                            // local_2a0
    static int    s_prev = value;                                        // DAT_1404fe2ec
    static int    s_from = 0;                                            // DAT_1404fe2f0
    static double s_pos = 0.0;                                           // DAT_1404fe2f8
    static bool   s_moving = false, s_up = false;                        // DAT_1404fe300 / 301
    static double s_step = 0.0;                                          // DAT_1404fe308
    double target = frame.Min.x + ((double)seg + 1.0) * value;
    if (s_prev != value) {
        s_from = s_prev;
        s_pos = frame.Min.x + ((double)seg + 1.0) * s_prev;
        s_moving = true;
        s_up = s_prev < value;
        s_step = ((s_pos < target ? target : s_pos) - (target < s_pos ? target : s_pos)) / 100.0 + 2.0;
    }
    if (s_moving) {
        if (!s_up) { if (s_pos <= target) s_moving = false; else s_pos -= s_step; }
        else       { if (target <= s_pos) s_moving = false; else s_pos += s_step; }
        target = s_pos;
    }
    const ImVec2 knob((float)target, (float)((frame.Min.y + h / 2.0) - 2.0 / 2.0));
    const ImVec2 pos = (knob - ImVec2(0.0f, (float)((double)(texH / 2) - 2.0 / 2.0))) + ImVec2((float)(free / 2.0), 0.0f);
    window->DrawList->AddImage(tex("Gui_Nipple"), pos, pos + ImVec2((float)texW, (float)texH),
                               ImVec2(0, 0), ImVec2(1, 1), themeColorInternal(value));
    s_prev = value;
    if (labelSize.x > 0.0f) {
        RenderText(labelPos, s->name.c_str(), nullptr, true);
        const ImVec2 tsz = CalcTextSize(themeName, nullptr, true, -1.0f);
        RenderText(labelPos + ImVec2(w - (tsz.x + 1.0f), 0.0f), themeName, nullptr, true);
    }
    popFont();
    return changed;
}

// FUN_140034570(setting): the setting's description (+0x218) as a hover tooltip. Called at the
// end of the bool (0x14001c63f), enum (0x1400226e4), range (0x140164fec) and int slider
// (0x14018127c) draws. Gate: !(client+0x31, FUN_14019bc60) || setting+0x221; then the last
// item hovered, a description, and "Show tooltips" (FUN_140034450 +0x500) on.
// client+0x31 is set only by unrecovered code and is treated as clear (as in Sync.cpp).
// FUN_14007dba0 is ImGui::Text(fmt, ...) (varargs -> TextV FUN_14007dc00; also called as
// ("%i.%i.%i", 3, 4, 2)), with the description as the format. No description contains '%',
// so TextUnformatted draws the same text.
static void settingTooltip(Setting* s) {
    using namespace ImGui;
    const bool clientFlag31 = false;
    if (clientFlag31 && !s->keepOnPrune) return;
    // The original tests the description pointer (+0x218) for non-null; the recon's std::string
    // can only test empty (differs only for a non-null empty description; none is known).
    if (!IsItemHovered(0) || s->description.empty()) return;
    ModuleManager& mm = ModuleManager::get();
    if (!mm.showTooltips || !mm.showTooltips->value) return;
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
    PushStyleVar(ImGuiStyleVar_WindowRounding, 3.0f);
    PushStyleColor(ImGuiCol_PopupBg, (ImU32)0xff2b2828);
    PushStyleColor(ImGuiCol_Text, (ImU32)0xffd2d2d2);
    BeginTooltip();
    pushFont(14.0f);
    TextUnformatted(s->description.c_str());
    popFont();
    EndTooltip();
    PopStyleColor(2);
    PopStyleVar(2);
}

// FUN_140088900(label, strId, preview, flags, arrowMode, width) -- VapeLite's modified 1.77
// BeginCombo. Callers: the enum row FUN_1400222e0 (flags 0x21, arrowMode 0) and the Profiles
// sort combo FUN_140161da0 (flags 0x21, arrowMode 1); both pass width = CalcItemWidth()
// (FUN_1400571a0) as the 6th argument. 1.77 ImGuiComboFlags values are the same bits in 1.93.
// - ID from strId (FUN_140048df0); label only feeds CalcTextSize(label, NULL, true) for the
//   frame height (no label is drawn and total_bb == frame_bb).
// - Frame width: arrowMode ? width : window->Rect().Max.x - cursor.x - FramePadding.x * 2
//   (FUN_140023760 = window Pos..Pos+Size). Popup min width w = NoPreview ? arrow : width.
// - While the popup is open and arrowMode == 0 nothing of the frame is drawn (the popup is
//   placed at frame.Min and covers it).
// - Draw order (literal): preview text at frame.Min + ItemInnerSpacing (+0x50) clipped to
//   (Max.x - arrow, Max.y); "Arrow" image 6x3 at (Max.x - 6 - 12, Min.y + h/2 - 2), tint white
//   when hovered else (0.49,0.49,0.49); "ArrowUp" only when arrowMode && open; frame border;
//   nav highlight (TypeDefault, all corners); frame fill (FrameBg/FrameBgHovered, all corners)
//   unless NoPreview; arrow button only without NoArrowButton.
// - Popup: SetNextWindowPos(frame.Min) when the "##Combo_%02d" window (BeginPopupStack size)
//   already exists and was active (arrowMode: then (Min.x, Max.y)); WindowPadding
//   (0, WindowPadding.y), PopupBorderSize 0, Border white, SetNextWindowSize(frameW, 0), Begin
//   with 0x4000143 = Popup | NoSavedSettings | AlwaysAutoResize | NoResize | NoTitleBar (same
//   bit values in 1.93; wf() is not used because it masks bits >= 16).
static bool vapeCombo(const char* label, const char* strId, const char* preview, ImGuiComboFlags flags,
                      bool arrowMode, float width) {
    using namespace ImGui;
    ImGuiContext& g = *GImGui;
    const bool hasConstraint = (g.NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasSizeConstraint) != 0;
    g.NextWindowData.HasFlags &= ~ImGuiNextWindowDataFlags_HasSizeConstraint;
    ImGuiWindow* window = GetCurrentWindow();
    if (window->SkipItems) return false;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId);
    const float arrowSize = (flags & ImGuiComboFlags_NoArrowButton) ? 0.0f : GetFrameHeight();
    const ImVec2 labelSize = CalcTextSize(label, nullptr, true);
    const float w = (flags & ImGuiComboFlags_NoPreview) ? arrowSize : width;
    const ImVec2 pos = window->DC.CursorPos;
    const float frameW = arrowMode ? width : (window->Rect().Max.x - pos.x) - style.FramePadding.x * 2.0f;
    const ImRect frame(pos, pos + ImVec2(frameW, labelSize.y + style.FramePadding.y * 2.0f));
    const ImRect total(frame.Min, frame.Max + ImVec2(0.0f, 0.0f));
    ItemSize(total, style.FramePadding.y);
    if (!ItemAdd(total, id, &frame)) return false;
    bool hovered = false, held = false;
    const bool pressed = ButtonBehavior(frame, id, &hovered, &held);
    bool popupOpen = IsPopupOpen(id, ImGuiPopupFlags_None);
    const ImVec2 valueMax(frame.Max.x - arrowSize, frame.Max.y);
    const ImU32 frameCol = GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    if (!popupOpen || arrowMode) {
        if (preview && !(flags & ImGuiComboFlags_NoPreview))
            RenderTextClipped(frame.Min + style.ItemInnerSpacing, valueMax, preview, nullptr, nullptr, ImVec2(0, 0), nullptr);
        const ImVec2 asz(6.0f, 3.0f);
        const ImVec2 ap((frame.Max.x - asz.x) - 12.0f, (frame.Min.y + (frame.Max.y - frame.Min.y) / 2.0f) - 2.0f);
        const ImU32 tint = hovered ? 0xffffffffu : C(0.49f, 0.49f, 0.49f, 1.0f);
        window->DrawList->AddImage(tex((arrowMode && popupOpen) ? "ArrowUp" : "Arrow"), ap, ap + asz,
                                   ImVec2(0, 0), ImVec2(1, 1), tint);
        RenderFrameBorder(frame.Min, frame.Max, style.FrameRounding);
        RenderNavCursor(frame, id);
        if (!(flags & ImGuiComboFlags_NoPreview))
            window->DrawList->AddRectFilled(frame.Min, ImVec2(frame.Max.x - arrowSize, frame.Max.y), frameCol,
                                            style.FrameRounding, corners(0xf));
        if (!(flags & ImGuiComboFlags_NoArrowButton)) {
            const int cf = (arrowSize < w) ? 10 : 0xf;
            const ImU32 bgCol = GetColorU32((!popupOpen && !hovered) ? ImGuiCol_Button : ImGuiCol_ButtonHovered);
            window->DrawList->AddRectFilled(ImVec2(frame.Max.x - arrowSize, frame.Min.y), frame.Max, bgCol,
                                            style.FrameRounding, corners(cf));
            // FUN_14007d3b0(pos, ImGuiDir_Down, 1.0): pre-1.76 RenderArrow on the window draw list.
            // UNSURE: its colour is assumed to be ImGuiCol_Text (not traced; no caller reaches here).
            RenderArrow(window->DrawList, ImVec2((frame.Max.x - arrowSize) + style.FramePadding.y,
                                                 frame.Min.y + style.FramePadding.y),
                        GetColorU32(ImGuiCol_Text), ImGuiDir_Down, 1.0f);
        }
    }
    if ((pressed || g.NavActivateId == id) && !popupOpen) {
        if (window->DC.NavLayerCurrent == ImGuiNavLayer_Main) window->NavLastIds[0] = id;
        OpenPopupEx(id, ImGuiPopupFlags_None);
        popupOpen = true;
    }
    if (!popupOpen) return false;
    if (hasConstraint) {
        g.NextWindowData.HasFlags |= ImGuiNextWindowDataFlags_HasSizeConstraint;
        g.NextWindowData.SizeConstraintRect.Min.x = ImMax(g.NextWindowData.SizeConstraintRect.Min.x, w);
    } else {
        if ((flags & ImGuiComboFlags_HeightMask_) == 0) flags |= ImGuiComboFlags_HeightRegular;
        int items = -1;
        if (flags & ImGuiComboFlags_HeightRegular)    items = 8;
        else if (flags & ImGuiComboFlags_HeightSmall) items = 4;
        else if (flags & ImGuiComboFlags_HeightLarge) items = 20;
        // FUN_140088890 (CalcMaxPopupHeightFromItemCount)
        const float maxH = items < 1 ? FLT_MAX
            : (g.FontSize + style.ItemSpacing.y) * (float)items - style.ItemSpacing.y + style.WindowPadding.y * 2.0f;
        SetNextWindowSizeConstraints(ImVec2(w, 0.0f), ImVec2(FLT_MAX, maxH));
    }
    char name[16];
    ImFormatString(name, IM_COUNTOF(name), "##Combo_%02d", g.BeginPopupStack.Size);
    if (ImGuiWindow* pw = FindWindowByName(name))
        if (pw->WasActive) {
            // CalcWindowExpectedSize (FUN_14004f760) is called but its result is unused.
            if (flags & ImGuiComboFlags_PopupAlignLeft) pw->AutoPosLastDirection = ImGuiDir_Left;
            SetNextWindowPos(frame.Min, 0, ImVec2(0, 0));
            if (arrowMode) SetNextWindowPos(ImVec2(frame.Min.x, frame.Max.y), 0, ImVec2(0, 0));
        }
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, style.WindowPadding.y));
    PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    PushStyleColor(ImGuiCol_Border, ImVec4(1, 1, 1, 1));
    SetNextWindowSize(ImVec2(frameW, 0.0f), 0);
    if (!Begin(name, nullptr, ImGuiWindowFlags_Popup | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize
                                  | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        // Unreachable (stock 1.77/1.93 assert here). The original pops 3 vars after pushing 2;
        // kept literal.
        EndPopup();
        PopStyleColor(1);
        PopStyleVar(3);
        return false;
    }
    PopStyleColor(1);
    PopStyleVar(2);
    return true;
}

// FUN_1400894d0: the combo end is EndPopup() only (FUN_140058d10).
static void vapeEndCombo() { ImGui::EndPopup(); }

// FUN_1400a1e60(label, selected, flags, size (unused), posFrac) -- VapeLite's modified 1.77
// Selectable. Full width of the current window (Rect().Max.x - cursor.x, FUN_140023760),
// height = text height + FramePadding.y * 2, ItemSize under ItemSpacing (0,0), text at
// pos + ItemInnerSpacing clipped to pos + size with SelectableTextAlign, highlight drawn with
// PopupRounding and corner mask 3 (posFrac == 0), 0xc (posFrac == 1) or none.
// Both callers pass flags 0; the flag branches are ported with 1.77 bit values (the public
// SpanAllColumns 2 / AllowDoubleClick 4 / Disabled 8 / AllowItemOverlap 0x10 / DontClosePopups 1
// bits are unchanged in 1.93; internal 1.77 bits: NoHoldingActiveID 1<<20, SelectOnClick 1<<21,
// SelectOnRelease 1<<22, DrawHoveredWhenHeld 1<<24, SetNavIdOnHover 1<<25).
static bool vapeSelectable(const char* label, bool selected, int flags, const ImVec2& /*sizeArg*/, float posFrac) {
    using namespace ImGui;
    ImGuiWindow* window = GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const bool spanCols = (flags & ImGuiSelectableFlags_SpanAllColumns) != 0;
    if (spanCols && window->DC.CurrentColumns) PushColumnsBackground();
    const ImGuiID id = window->GetID(label);
    const ImVec2 labelSize = CalcTextSize(label, nullptr, true);
    ImVec2 pos = window->DC.CursorPos;
    const float w = window->Rect().Max.x - pos.x;
    const ImVec2 size(w, labelSize.y + style.FramePadding.y * 2.0f);
    pos.y += window->DC.CurrLineTextBaseOffset;
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ItemSize(size, 0.0f);
    PopStyleVar(1);
    const ImVec2 textMin = pos + style.ItemInnerSpacing;
    const ImVec2 textMax(pos.x + size.x, pos.y + size.y);
    const ImRect bb(pos.x, pos.y, pos.x + w, textMax.y);
    // (the stock half-ItemSpacing values are computed here but never applied to bb)
    bool added;
    if (flags & ImGuiSelectableFlags_Disabled) {
        // 1.77 window->DC.ItemFlags |= Disabled | NoNavDefaultFocus (0x14) around ItemAdd
        PushItemFlag(ImGuiItemFlags_Disabled | ImGuiItemFlags_NoNavDefaultFocus, true);
        added = ItemAdd(bb, id);
        PopItemFlag();
    } else {
        added = ItemAdd(bb, id);
    }
    if (!added) {
        if (spanCols && window->DC.CurrentColumns) PopColumnsBackground();
        return false;
    }
    ImGuiButtonFlags bf = 0;
    if (flags & (1 << 20)) bf |= ImGuiButtonFlags_NoHoldingActiveId;
    if (flags & (1 << 21)) bf |= ImGuiButtonFlags_PressedOnClick;
    if (flags & (1 << 22)) bf |= ImGuiButtonFlags_PressedOnRelease;
    // Disabled -> 1.77 ImGuiButtonFlags_Disabled (0x400); 1.93 ButtonBehavior reads the item's
    // Disabled flag set by ItemAdd above instead.
    if (flags & ImGuiSelectableFlags_AllowDoubleClick) bf |= ImGuiButtonFlags_PressedOnClickRelease | ImGuiButtonFlags_PressedOnDoubleClick;
    if (flags & ImGuiSelectableFlags_AllowOverlap) bf |= ImGuiButtonFlags_AllowOverlap;   // also replaces SetItemAllowOverlap
    if (flags & ImGuiSelectableFlags_Disabled) selected = false;
    bool hovered = false, held = false;
    const bool pressed = ButtonBehavior(bb, id, &hovered, &held, bf);
    if ((pressed || (hovered && (flags & (1 << 25)))) && !g.NavHighlightItemUnderNav && g.NavWindow == window
        && g.NavLayer == window->DC.NavLayerCurrent) {
        g.NavCursorVisible = false;   // 1.77 g.NavDisableHighlight = true
        SetNavID(id, window->DC.NavLayerCurrent, g.CurrentFocusScopeId, WindowRectAbsToRel(window, bb));
    }
    if (pressed) MarkItemEdited(id);
    if (held && (flags & (1 << 24))) hovered = true;
    if (hovered || selected) {
        const ImU32 col = GetColorU32((held && hovered) ? ImGuiCol_HeaderActive : hovered ? ImGuiCol_HeaderHovered : ImGuiCol_Header);
        const int cf = (posFrac == 0.0f) ? 3 : (posFrac == 1.0f ? 0xc : 0);
        // FUN_140047d10 = RenderFrame(min, max, col, border=false, rounding, corners)
        window->DrawList->AddRectFilled(bb.Min, bb.Max, col, style.PopupRounding, corners(cf));
        // FUN_140048070(bb, id, TypeThin, cf). DEVIATION: 1.93 RenderNavCursor has no corner mask
        // (nav highlight only, keyboard navigation).
        RenderNavCursor(bb, id, ImGuiNavRenderCursorFlags_Compact, style.FrameRounding);
    }
    if (spanCols && window->DC.CurrentColumns) PopColumnsBackground();
    if (flags & ImGuiSelectableFlags_Disabled) PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
    RenderTextClipped(textMin, textMax, label, nullptr, &labelSize, style.SelectableTextAlign, &bb);
    if (flags & ImGuiSelectableFlags_Disabled) PopStyleColor(1);
    if (pressed && (window->Flags & ImGuiWindowFlags_Popup) && !(flags & ImGuiSelectableFlags_NoAutoClosePopups)
        && (g.LastItemData.ItemFlags & ImGuiItemFlags_AutoClosePopups))   // 1.77: !(DC.ItemFlags & SelectableDontClosePopup)
        CloseCurrentPopup();
    return pressed;
}

// FUN_1400222e0 + FUN_140088900 -- "Name: Option" combo (vapeCombo, flags 0x21 =
// PopupAlignLeft | NoArrowButton, arrowMode 0, width CalcItemWidth()), items vapeSelectable
// (label, selected, 0, (0,0), i / (n - 1)); the selected item gets SetItemDefaultFocus
// (FUN_140056160).
static bool enumWidget(EnumSetting* e) {
    using namespace ImGui;
    char preview[256];
    snprintf(preview, sizeof(preview), "%s: %s", e->name.c_str(),
             (e->value >= 0 && e->value < (int)e->options.size()) ? e->options[e->value].c_str() : "");
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_FrameBgHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_HeaderHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_PopupBg, V(0.15f, 0.15f, 0.16f));
    PushStyleColor(ImGuiCol_Header, V(0.23f, 0.23f, 0.25f));
    PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f));
    PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    PushStyleVar(ImGuiStyleVar_PopupRounding, 3.0f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 8));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(8, 8));
    bool changed = false;
    // label = name (+0xc), strId = +0x10c; the recon uses the name as the ID string, as for the
    // other setting widgets.
    const float itemW = CalcItemWidth();
    if (vapeCombo(e->name.c_str(), e->name.c_str(), preview, ImGuiComboFlags_PopupAlignLeft | ImGuiComboFlags_NoArrowButton,
                  false, itemW)) {
        const int n = (int)e->options.size();
        for (int i = 0; i < n; ++i) {
            bool sel = e->value == i;
            const float frac = (float)i / ((float)n - 1.0f);
            if (vapeSelectable(e->options[i].c_str(), sel, 0, ImVec2(0, 0), frac)) { e->value = i; changed = true; }
            if (sel) SetItemDefaultFocus();
        }
        vapeEndCombo();
    }
    PopStyleVar(5);
    PopStyleColor(6);
    return changed;
}

static void hsv2rgb(float h, float s, float v, float& r, float& g, float& b) {
    ColorSetting tmp("", h, 1.0f, s, v);
    tmp.rgb(r, g, b);
}

// FUN_1400842d0 — the horizontal colour track used by every colour slider (`mode` 0 hue,
// 1 saturation, 2 vibrance, 3 opacity). bb is the 14-px strip under the label; the 4-px bar
// sits 5 px from its top with a 3-px gap either side of a 14-px round grab (16 px and
// 0xd2d2d2 while dragged). `precision` > 0 rounds the value (FUN_14008e060).
static bool colorTrack(const ImRect& bb, ImGuiID id, float* v, float vmin, float vmax, int precision,
                       int mode, float h, float s, float val) {
    using namespace ImGui;
    ImGuiContext& g = *GImGui;
    ImGuiWindow* win = GetCurrentWindow();
    float grab = 14.0f;
    const float usable = (bb.Max.x - bb.Min.x) - grab;
    const float lo = bb.Min.x + 7.0f, hi = bb.Max.x - 7.0f;
    bool changed = false;
    if (g.ActiveId == id) {
        if (!g.IO.MouseDown[0]) ClearActiveID();
        else {
            float t = usable <= 0.0f ? 0.0f : ImClamp((g.IO.MousePos.x - lo) / usable, 0.0f, 1.0f);
            float nv = ImLerp(vmin, vmax, t);
            if (precision != 0) {
                const float step = powf(10.0f, (float)-precision);
                float a = fabsf(nv), m = fmodf(a, step);
                a = (step * 0.5f < m) ? a + (step - m) : a - m;
                nv = nv >= 0.0f ? a : -a;
            }
            if (*v != nv) { *v = nv; changed = true; }
            // FUN_1400842d0 @0x1400848a7: io.KeyShift (IO+0x141) or a double click ends the drag.
            if (GetIO().KeyShift || IsMouseDoubleClicked(0)) { changed = true; ClearActiveID(); }
        }
    }
    const float t = vmin == vmax ? 0.0f : (ImClamp(*v, ImMin(vmin, vmax), ImMax(vmin, vmax)) - vmin) / (vmax - vmin);
    const float gx = ImLerp(lo, hi, t);
    const ImVec2 tMin(bb.Min.x, bb.Min.y + (grab / 2.0f - 2.0f));
    const ImVec2 tMax(bb.Max.x, bb.Min.y + grab / 2.0f + 2.0f);
    const ImVec2 leftEnd((float)((double)(gx - grab / 2.0f) - 3.0), tMax.y);
    const ImVec2 rightStart((float)((double)(gx + grab / 2.0f) + 3.0), tMin.y);
    const float u1 = (leftEnd.x - bb.Min.x) / (bb.Max.x - bb.Min.x);
    const float u2 = (rightStart.x - bb.Min.x) / (bb.Max.x - bb.Min.x);
    ImDrawList* dl = win->DrawList;
    const bool drawLeft = (double)tMin.x + 3.0 < (double)leftEnd.x;
    const bool drawRight = (double)rightStart.x < (double)tMax.x - 3.0;
    if (mode == 3) {
        float r, gg, b;
        hsv2rgb(h, s, val, r, gg, b);
        const ImU32 tint = C(r, gg, b, 1.0f);
        if (drawLeft) {
            dl->AddImage(tex("Opacity_Back"), tMin, leftEnd, ImVec2(0, 0), ImVec2(u1, 1), IM_COL32_WHITE);
            dl->AddImage(tex("Opacity_Gradient"), tMin, leftEnd, ImVec2(0, 0), ImVec2(u1, 1), tint);
        }
        if (drawRight) {
            dl->AddImage(tex("Opacity_Back"), rightStart, tMax, ImVec2(u2, 0), ImVec2(1, 1), IM_COL32_WHITE);
            dl->AddImage(tex("Opacity_Gradient"), rightStart, tMax, ImVec2(u2, 0), ImVec2(1, 1), tint);
        }
    } else {
        const char* tn = mode < 1 ? "Rainbow" : mode == 1 ? "Saturation" : "Vibrance";
        if (drawLeft)  dl->AddImage(tex(tn), tMin, leftEnd, ImVec2(0, 0), ImVec2(u1, 1), IM_COL32_WHITE);
        if (drawRight) dl->AddImage(tex(tn), rightStart, tMax, ImVec2(u2, 0), ImVec2(1, 1), IM_COL32_WHITE);
    }
    const bool active = g.ActiveId == id;
    if (active) grab += 2.0f;
    ImVec2 c(gx, bb.Min.y + (bb.Max.y - bb.Min.y) / 2.0f);
    dl->AddCircleFilled(c, grab / 2.0f, active ? 0xffd2d2d2 : IM_COL32_WHITE, 30);
    return changed;
}

// FUN_14008a240 — colour slider row: label at the top left, a 21x21 swatch (Color_Back under
// the colour, only for modes < 1) at the top right, and the track along the bottom
// GrabMinSize px of a 39-px frame. Mode -1 is the inline row of a colour setting: the swatch
// moves 6 px left, gets its own hit box ("<id>ex") and a 2x10 "ColorSettings" handle.
// Returns 1 when the value changed, 2 when the swatch was clicked.
static int colorSlider(const char* label, const char* idStr, float* v, int mode,
                       float h, float s, float val, float alpha) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return 0;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& st = g.Style;
    char exId[100];
    snprintf(exId, sizeof(exId), "%sex", idStr);
    const ImGuiID id = win->GetID(idStr);
    const ImGuiID id2 = win->GetID(exId);
    const ImVec2 pos = win->DC.CursorPos;
    ImVec2 lsz = CalcTextSize(label, nullptr, true);
    if (!label[0]) lsz = ImVec2(0, 0);
    const float w = (win->Rect().Max.x - pos.x) - st.FramePadding.x;
    const ImRect frame(pos, pos + ImVec2(w, 39.0f));
    const ImRect slider(ImVec2(frame.Min.x, frame.Max.y - st.GrabMinSize), frame.Max);
    const float off = mode == -1 ? 6.0f : 0.0f;
    const ImVec2 swMin((frame.Max.x - 21.0f) - off, frame.Min.y);
    const ImRect swatch(swMin, swMin + ImVec2(21, 21));
    if (!ItemAdd(slider, id)) { ItemSize(frame, st.FramePadding.y); return 0; }
    if (mode == -1) ItemAdd(swatch, id2);
    ItemSize(frame, st.FramePadding.y);
    const bool hovered = ItemHoverable(slider, id, 0);
    bool clicked2 = false;
    if (mode == -1) {
        bool hv = false, hd = false;
        clicked2 = ButtonBehavior(swatch, id2, &hv, &hd, 0);
    }
    // FUN_14008a240: focus_requested = FocusableItemRegister (FUN_1400498f0); if (focus_requested
    // || (hovered && io.MouseClicked[0])) { SetActiveID (FUN_1400491b0); FocusWindow
    // (FUN_140055560) } -- no SetFocusID and no NavActivateId / NavInputId test here. Tab focus
    // maps to 1.93's tabbing activation. UNSURE: the (focus_requested || io.KeyCtrl) branch then
    // zeroes g+0x3240, a context field not identified; not ported.
    const bool focusRequested = g.NavActivateId == id && (g.NavActivateFlags & ImGuiActivateFlags_FromTabbing);
    if (focusRequested || (hovered && g.IO.MouseClicked[0])) {
        SetActiveID(id, win);
        FocusWindow(win);
    }
    if (mode < 1) {
        float r, gg, b;
        hsv2rgb(h, s, val, r, gg, b);
        win->DrawList->AddImageRounded(tex("Color_Back"), swatch.Min, swatch.Max, ImVec2(0, 0), ImVec2(1, 1),
                                       IM_COL32_WHITE, 4.0f, corners(15));
        win->DrawList->AddRectFilled(swatch.Min, swatch.Max, C(r, gg, b, alpha), 4.0f, corners(15));
    }
    if (mode == -1) {
        ImVec2 p(swatch.Max.x + 3.0f, swatch.Min.y + 6.0f);
        win->DrawList->AddImage(tex("ColorSettings"), p, p + ImVec2(2, 10), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE);
    }
    const bool changed = colorTrack(slider, id, v, 0.0f, mode < 1 ? 360.0f : 1.0f, mode < 1 ? 1 : 0,
                                    mode, h, s, val);
    if (lsz.x > 0.0f) RenderText(pos, label);
    return changed ? 1 : clicked2 ? 2 : 0;
}

// FUN_14001e850 — a colour setting's page in the sub-panel.
static bool colorPage(ColorSetting* c) {
    using namespace ImGui;
    PushStyleVar(ImGuiStyleVar_GrabMinSize, 14.0f);
    PushStyleColor(ImGuiCol_Text, V(0.49f, 0.49f, 0.49f));
    pushFont(14.0f);
    char id[4][300];
    for (int i = 0; i < 4; ++i) snprintf(id[i], sizeof(id[i]), "%slabelc%d", c->name.c_str(), i + 1);
    int a = colorSlider("Color",      id[0], &c->hue,   0, c->hue, c->sat, c->vib, c->alpha);
    int b = colorSlider("Saturation", id[1], &c->sat,   1, c->hue, c->sat, c->vib, c->alpha);
    int d = colorSlider("Vibrance",   id[2], &c->vib,   2, c->hue, c->sat, c->vib, c->alpha);
    int e = colorSlider("Opacity",    id[3], &c->alpha, 3, c->hue, c->sat, c->vib, c->alpha);
    popFont();
    PopStyleColor(1);
    PopStyleVar(1);
    bool rb = toggleWidget("Rainbow", c->name.c_str(), &c->rainbow, ImVec2(36, 19), -1.0f);
    return a || b || d || e || rb;
}

// FUN_140023810 — Team Color: label (left) and the selected colour's name (right), then a
// 15-px strip of 16 2-px swatches; the selected one is drawn as a half-size "Diamond" with
// 3-px gaps around it. An int slider (0..15) over the strip picks the index.
static bool chatColorWidget(ChatColorSetting* e) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiStyle& st = GetStyle();
    const float rowH = 15.0f;
    const ImGuiID id = win->GetID(e->name.c_str());
    const float w = (win->Rect().Max.x - win->DC.CursorPos.x) - st.FramePadding.x;
    char nameId[300];
    snprintf(nameId, sizeof(nameId), "%sname", e->name.c_str());
    const ImGuiID nid = win->GetID(nameId);
    const ImVec2 lsz = CalcTextSize(e->name.c_str(), nullptr, true);
    const ImVec2 lpos = win->DC.CursorPos;
    ImRect lbb(lpos, lpos + lsz);
    ItemSize(lbb, -1.0f);
    if (!ItemAdd(lbb, nid)) return false;
    ImRect row(win->DC.CursorPos, win->DC.CursorPos + ImVec2(w, rowH));
    ItemSize(row, -1.0f);
    if (!ItemAdd(row, id, &row)) return false;
    // FUN_140023810: FocusableItemRegister || (hovered && click) || NavActivateId || NavInputId
    // -> SetActiveID, SetFocusID, FocusWindow, ActiveIdAllowNavDirFlags |= L|R (no temp-input
    // branch). 1.93 merges the focus/nav-input cases into NavActivateId (as in rangeWidget).
    ImGuiContext& g = *GImGui;
    const bool hovered = ItemHoverable(row, id, 0);
    if ((hovered && g.IO.MouseClicked[0]) || g.NavActivateId == id) {
        SetActiveID(id, win);
        SetFocusID(id, win);
        FocusWindow(win);
        g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
    }
    const int n = (int)e->options.size();
    const double segW = (double)((w - 6.0f) / (float)n) - 1.0;
    double x = 1.0;
    for (int i = 0; i < n; ++i) {
        if (i == e->value || i - 1 == e->value) x += 3.0;
        ImVec2 p((float)((double)row.Min.x + x), (float)((double)(row.Min.y + rowH / 2.0f) - 1.0));
        if (i == e->value) {
            ImVec2 ts = texSize("Diamond");
            int tw = (int)((double)(int)ts.x * 0.5), th = (int)((double)(int)ts.y * 0.5);
            ImVec2 q = p - ImVec2(2.0f, (float)(th / 2 - 1));
            win->DrawList->AddImage(tex("Diamond"), q, q + ImVec2((float)tw, (float)th), ImVec2(0, 0), ImVec2(1, 1),
                                    ChatColorSetting::kColors[i]);
        } else {
            win->DrawList->AddRectFilled(p, p + ImVec2((float)segW, 2.0f), ChatColorSetting::kColors[i]);
        }
        x += segW + 1.0;
    }
    int lo = 0, hi = 15;
    ImRect grabBB;
    bool changed = SliderBehavior(row, id, ImGuiDataType_S32, &e->value, &lo, &hi, "%d", 0, &grabBB);
    if (changed) MarkItemEdited(id);
    if (lsz.x > 0.0f) {
        RenderText(lpos, e->name.c_str());
        const char* opt = e->options[e->value].c_str();
        ImVec2 osz = CalcTextSize(opt, nullptr, true);
        RenderText(lpos + ImVec2(w - osz.x, 0), opt);
    }
    return changed;
}

// FUN_1400832d0 — two-line button: title in the current font, subtitle below in `subSize`
// and `subCol`, both clipped to the frame and placed with ButtonTextAlign.
static bool twoLineButton(const char* title, const char* subtitle, const char* idStr, float subSize,
                          ImVec4 subCol, ImVec2 size) {
    using namespace ImGui;
    ImGuiWindow* win = GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiStyle& st = GetStyle();
    const ImGuiID id = win->GetID(idStr);
    ImVec2 tsz = CalcTextSize(title, nullptr, true);
    pushFont(subSize);
    ImVec2 ssz = CalcTextSize(subtitle, nullptr, true);
    tsz.y = tsz.y + st.FramePadding.y + ssz.y;
    popFont();
    const ImVec2 pos = win->DC.CursorPos;
    ImVec2 sz = CalcItemSize(size, tsz.x + st.FramePadding.x * 2.0f, tsz.y + st.FramePadding.y * 2.0f);
    const ImRect bb(pos, pos + sz);
    ItemSize(sz, st.FramePadding.y);
    if (!ItemAdd(bb, id)) return false;
    bool hov = false, held = false;
    bool pressed = ButtonBehavior(bb, id, &hov, &held, 0);
    const ImU32 col = GetColorU32((held && hov) ? ImGuiCol_ButtonActive : hov ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    RenderNavCursor(bb, id);
    RenderFrame(bb.Min, bb.Max, col, true, st.FrameRounding);
    RenderTextClipped(bb.Min + st.FramePadding, bb.Max - st.FramePadding, title, nullptr, &tsz, st.ButtonTextAlign, &bb);
    PushStyleColor(ImGuiCol_Text, subCol);
    pushFont(subSize);
    RenderTextClipped(bb.Min + st.FramePadding + ImVec2(0, ssz.y), bb.Max - st.FramePadding, subtitle, nullptr,
                      &ssz, st.ButtonTextAlign, &bb);
    popFont();
    PopStyleColor(1);
    return pressed;
}

// Dispatch (setting vtable[0]); bools and enums then render their own children.
static bool ownsSetting(const Module* m, const Setting* s) {
    if (!m) return false;
    for (auto& p : m->getSettings()) if (p.get() == s) return true;
    return false;
}

// The registry entry a setting belongs to. In the binary every setting syncs itself with the
// ctx its ctor received (the owner's id), wherever it is drawn; the recon's sync sites used
// the open module only, so settings drawn on the Options page (feature -4: Text GUI, Mode,
// Chroma, ...) never reached the payload after the initial push (fixed 2026-12-05: the
// in-game Text GUI stayed on / stayed Internal).
static Module* settingOwner(Module* open, const Setting* s) {
    if (ownsSetting(open, s)) return open;
    ModuleManager& mm = ModuleManager::get();
    for (auto& f : mm.getFeatures()) if (ownsSetting(f.get(), s)) return f.get();
    for (auto& m : mm.getModules())  if (ownsSetting(m.get(), s)) return m.get();
    if (Module* g = mm.global()) if (ownsSetting(g, s)) return g;
    return nullptr;
}

bool GUI::renderSetting(Setting* s) {
    using namespace ImGui;
    bool changed = false;
    PushID(s);
    if (s == ModuleManager::get().optTheme) {
        // GUI Theme is not an enum in the binary (FUN_1400333f0, colour-type, own draw slot).
        changed = themeSlider(ModuleManager::get().optTheme);
    } else if (auto* b = dynamic_cast<BoolSetting*>(s)) {
        // FUN_14001c4f0
        PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.2f));
        auto it = m_settingAnim.find(s);
        if (it == m_settingAnim.end()) {
            it = m_settingAnim.emplace(s, Anim(0, 100, 7, false)).first;   // BoolSetting ctor @0x14001c274: FUN_140013880(0, 100, 7.0, 0, 1) -> +0x250 (starts at 0)
        }
        float a = it->second.step(b->value) / 100.0f;
        changed = toggleWidget(b->name.c_str(), b->name.c_str(), &b->value, ImVec2(36, 19), a);
        if (changed) if (Module* own = settingOwner(m_openModule, b)) Sync::boolValue(own, b);
        PopStyleColor(1);
        PopStyleVar(1);
        settingTooltip(b);                                   // 0x14001c63f
        if (b->value && g_curSettings)
            for (Setting* k : childrenOf(*g_curSettings, b))
                if (k->parentSetting == b && !k->parentEnum) changed |= renderSetting(k);
    } else if (auto* i = dynamic_cast<IntSetting*>(s)) {
        // FUN_140180fc0
        PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.2f));
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 12.0f);
        if (i->floatFlag) {
            // 0x14018105d: hundredths (+0x25a) -> float slider (type 8) over +0x260 = value/100
            // with min/100 .. max/100 and "%.2f" (0x14043ec74), power 1. The recon keeps the raw
            // int and derives the float each frame.
            // UNSURE: 0x140180f30 -- the write-back of +0x260 into +0x264 is virtualized;
            // rounded to the nearest hundredth here.
            float v  = (float)((double)i->value / 100.0);
            float mn = (float)((double)i->min / 100.0);
            float mx = (float)((double)i->max / 100.0);
            changed = sliderWidget(i->name.c_str(), i->name.c_str(), ImGuiDataType_Float, &v, &mn, &mx, "%.2f");
            if (changed) i->value = (int)std::lround((double)v * 100.0);
        } else {
            // 0x140181165: int slider (type 4) over +0x264, "%.0f" (0x14043ec6c; 1.77 patches
            // it to "%d" for S32).
            changed = sliderWidget(i->name.c_str(), i->name.c_str(), ImGuiDataType_S32, &i->value, &i->min, &i->max, "%d");
        }
        if (changed) if (Module* own = settingOwner(m_openModule, i)) Sync::intValue(own, i);
        PopStyleVar(1);
        PopStyleColor(1);
        PopStyleVar(1);
        settingTooltip(i);                                   // 0x14018127c (FUN_140180fc0)
    } else if (auto* f = dynamic_cast<FloatSetting*>(s)) {
        PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.2f));
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 12.0f);
        changed = sliderWidget(f->name.c_str(), f->name.c_str(), ImGuiDataType_Float, &f->value, &f->min, &f->max, "%.2f");
        PopStyleVar(1);
        PopStyleColor(1);
        PopStyleVar(1);
    } else if (auto* r = dynamic_cast<RangeSetting*>(s);
               r && r->singleGate && static_cast<BoolSetting*>(r->singleGate)->value) {
        // FUN_140164c50 0x140164c76..0x140164cbe: +0x230 set and FUN_14001c410 true -> the inner
        // low setting's vtable[0] FUN_140180fc0 (the IntSetting row above), then return. The
        // inner setting (FUN_1401647c0 -> FUN_140180ba0, name "%s" 0x14043b97c = range name)
        // carries the range's hundredths flag; min/max = the range bounds.
        PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
        PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.2f));
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 12.0f);
        if (r->hundredths) {
            float mn = r->absMin, mx = r->absMax;   // already in units (min/100 .. max/100)
            changed = sliderWidget(r->name.c_str(), r->name.c_str(), ImGuiDataType_Float, &r->lo, &mn, &mx, "%.2f");
            if (changed) r->lo = (float)std::lround((double)r->lo * 100.0) / 100.0f;
        } else {
            int v = (int)r->lo, mn = (int)r->absMin, mx = (int)r->absMax;
            changed = sliderWidget(r->name.c_str(), r->name.c_str(), ImGuiDataType_S32, &v, &mn, &mx, "%d");
            if (changed) r->lo = (float)v;
        }
        if (changed) if (Module* own = settingOwner(m_openModule, r)) Sync::rangeValue(own, r);
        PopStyleVar(1);
        PopStyleColor(1);
        PopStyleVar(1);
        // settingTooltip: the inner setting has no description and no +0x221 flag -> nothing.
    } else if (auto* r = dynamic_cast<RangeSetting*>(s)) {
        // FUN_140164c50. Only GrabMinSize (1.77 var 0x12) = 8 is pushed (0x140164cd5) and one
        // var popped (0x140164fdf); no FrameRounding / Border push (asm, and TTD goal3_frames.json
        // RangeWidget AAA1EC:26A6 / AAA1FF:25AF).
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 8.0f);
        changed = rangeWidget(r->name.c_str(), r->name.c_str(), &r->lo, &r->hi, r->absMin, r->absMax,
                              r->hundredths ? "%.2f" : "%.0f", 1.0f);
        if (changed) if (Module* own = settingOwner(m_openModule, r)) Sync::rangeValue(own, r);
        PopStyleVar(1);
        settingTooltip(r);                                   // 0x140164fec
    } else if (auto* tc = dynamic_cast<ChatColorSetting*>(s)) {
        // FUN_140023810; a change goes through FUN_1400228b0 (set + message 112).
        if (chatColorWidget(tc)) { changed = true; if (Module* own = settingOwner(m_openModule, tc)) Sync::enumValue(own, tc); }
    } else if (auto* e = dynamic_cast<EnumSetting*>(s)) {
        // A changed enum/colour pushes message 112/114 through its sync slot
        // (vtables 0x140442eb8 / 0x140442e60 → FUN_140022840 / FUN_14001ec70).
        if (enumWidget(e)) { changed = true; if (Module* own = settingOwner(m_openModule, e)) Sync::enumValue(own, e); }
        settingTooltip(e);                                   // 0x1400226e4
        if (g_curSettings)
            for (Setting* k : childrenOf(*g_curSettings, e))
                if (k->parentEnum == e && k->parentEnumOption == e->value) changed |= renderSetting(k);
    } else if (auto* c = dynamic_cast<ColorSetting*>(s)) {
        // FUN_14001dca0: hue row; double-clicking the track toggles rainbow, the swatch opens
        // the colour page in the sub-panel.
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 14.0f);
        PushStyleColor(ImGuiCol_Text, V(0.49f, 0.49f, 0.49f));
        pushFont(14.0f);
        int r = colorSlider(c->name.c_str(), c->name.c_str(), &c->hue, -1, c->hue, c->sat, c->vib, c->alpha);
        popFont();
        PopStyleColor(1);
        PopStyleVar(1);
        if (r == 1) {
            if (IsMouseDoubleClicked(0)) c->rainbow = !c->rainbow;
            if (Module* own = settingOwner(m_openModule, c)) Sync::color(own, c);
        }
        if (r == 2) openSubPanel(c);
        changed = r == 1;
    } else if (auto* g = dynamic_cast<GroupSetting*>(s)) {
        // FUN_140025f80 (group vtable 0x140442f18 [0]). It first looks up registry entry -6
        // (FUN_14019b560 -> FUN_14000ac10 -> FUN_1400b9890(.., -6)) only to pass it to
        // FUN_140178d10, which never reads that argument -- no effect, not reproduced.
        PushStyleColor(ImGuiCol_Button, V(0.15f, 0.15f, 0.16f, 1.0f));          // 0x140026035 (1.77 col 0x15)
        PushStyleColor(ImGuiCol_ButtonHovered, V(0.71f, 0.8f, 0.8f, 0.12f));    // 0x140026075 (0x16)
        PushStyleColor(ImGuiCol_ButtonActive, V(0.71f, 0.8f, 0.8f, 0.08f));     // 0x1400260b5 (0x17)
        PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f, 1.0f));          // 0x1400260f5 (5)
        PushStyleColor(ImGuiCol_Text, V(1, 1, 1, 1));                           // 0x140026104 (0)
        PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);                     // 0x140026116 (1.77 var 0xc)
        PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 6.0f));              // 0x14002613b (1.77 var 0xa)
        // Summary: every child's vtable+0x30 text (buffer 0x64, zeroed per child) appended when
        // non-empty (FUN_140012a30 + FUN_1400265f0), 0x140026162..0x140026266.
        std::string text;
        for (Setting* c : g->children) {
            std::string t = settingSummaryText(g_curSettings, c);
            if (!t.empty()) text += t;
        }
        if (text.empty()) {
            text += "Empty - Click to configure";                               // 0x140425208, 0x140026342
        } else {
            text = text.substr(0, text.size() - 2);                             // 0x1400262a8
            if (text.size() > 0x23) {                                           // 0x1400262de
                text = text.substr(0, 0x23);
                text += "...";                                                  // 0x140425200
            }
        }
        pushFont(16.0f);                                                        // FUN_14019a450(16, 0)
        // width = FUN_14004e280 (1.77 GetItemRectSize: window+0x11c LastItemRect).x, height 0.
        // In AimAssist's panel the previous item is the Item whitelist widget's last item (its
        // toggle, or its Configure button while enabled; FUN_1400283b0).
        const ImVec2 size(GetItemRectSize().x, 0);
        char id[0x400];
        snprintf(id, sizeof(id), "Configure%s%i", g->name.c_str(), g->index);   // +0x230, FUN_140025dc0
        // FUN_1400832d0(+0xc name, summary, +0x230 id, 14, &colour 0.49, &size)
        if (twoLineButton(g->name.c_str(), text.c_str(), id, 14.0f, V(0.49f, 0.49f, 0.49f, 1.0f), size))
            openSubPanel(g);                                                    // FUN_140178d10(entry, this)
        popFont();                                                              // FUN_1400559c0
        PopStyleVar(2);
        PopStyleColor(5);
        changed = false;                                                        // returns 0 (0x14002646e)
    } else if (auto* bl = dynamic_cast<BlockListSetting*>(s)) {
        // FUN_14016cb40: "Edit Blocks" button listing the block names.
        (void)bl;
        PushStyleColor(ImGuiCol_Button, V(0.15f, 0.15f, 0.16f));
        PushStyleColor(ImGuiCol_ButtonHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
        PushStyleColor(ImGuiCol_ButtonActive, V(0.71f, 0.8f, 0.8f, 0.08f));
        PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f));
        PushStyleColor(ImGuiCol_Text, V(1, 1, 1));
        PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);
        PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 6));
        std::string text;
        for (auto& b : SearchBlocks::get().list()) { text += b->name; text += ", "; }
        if (text.empty()) text = "Empty - Click to configure";
        else if (text.size() < 0x24) text = text.substr(0, text.size() - 2);
        else text = text.substr(0, 0x23) + "...";
        pushFont(16.0f);
        if (twoLineButton("Edit Blocks", text.c_str(), "blocksedit", 14.0f, V(0.49f, 0.49f, 0.49f),
                          ImVec2(GetItemRectSize().x, 0)))   // FUN_14004e280 = GetItemRectSize() (last item)
            openSubPanel(s);
        popFont();
        PopStyleVar(2);
        PopStyleColor(5);
    } else if (auto* w = dynamic_cast<ItemWhitelistSetting*>(s)) {
        // FUN_1400283b0 (whitelist vtable 0x140442fc0 [0]). The registry entry -6 lookup
        // (FUN_1400b9890) only feeds FUN_140178d10's unused first argument.
        // Ctor FUN_1400280c0: +0x434 = "Use %s", +0x454 = "Use%s%i" (name, idx),
        // +0x494 = "Configure%s%i", +0x350 = copy of the name.
        char useLabel[0x100], useId[0x100];
        snprintf(useLabel, sizeof(useLabel), "Use %s", w->name.c_str());
        snprintf(useId, sizeof(useId), "Use%s%i", w->name.c_str(), w->index);
        // FUN_140087730(+0x434, +0x454, &+0x4d0, ImVec2(36, 19), -1.0f)
        if (toggleWidget(useLabel, useId, &w->enabled, ImVec2(36.0f, 19.0f), -1.0f)) {
            if (!w->enabled) openSubPanel(nullptr);                             // FUN_140178d10(page, 0)
            if (Module* own = settingOwner(m_openModule, w)) Sync::whitelist(own, w); // FUN_140029550
        }
        if (w->enabled) {
            PushStyleColor(ImGuiCol_Button, V(0.15f, 0.15f, 0.16f, 1.0f));      // 1.77 col 0x15
            PushStyleColor(ImGuiCol_ButtonHovered, V(0.71f, 0.8f, 0.8f, 0.12f)); // 0x16
            PushStyleColor(ImGuiCol_ButtonActive, V(0.71f, 0.8f, 0.8f, 0.08f));  // 0x17
            PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f, 1.0f));       // 5
            PushStyleColor(ImGuiCol_Text, V(1, 1, 1, 1));                        // 0
            PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);                  // 1.77 var 0xc
            PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 6.0f));           // 1.77 var 0xa
            // every item (+0x4b8) then ", " (DAT_1404255a0), FUN_1400265c0
            std::string text;
            for (auto& item : w->items) { text += item; text += ", "; }
            if (text.empty()) {
                text += "Empty - Click to configure";                            // 0x1404255a8
            } else if (text.size() < 0x24) {
                text = text.substr(0, text.size() - 2);
            } else {
                text = text.substr(0, 0x23);
                text += "...";                                                   // DAT_1404255a4
            }
            pushFont(16.0f);                                                     // FUN_14019a450(16, 0)
            // FUN_14004e280 = GetItemRectSize (the toggle above), height 0
            const ImVec2 size(GetItemRectSize().x, 0);
            char cfgId[0x100];
            snprintf(cfgId, sizeof(cfgId), "Configure%s%i", w->name.c_str(), w->index);
            // FUN_1400832d0(+0x350 name, summary, +0x494, 14, &grey 0.49, &size)
            if (twoLineButton(w->name.c_str(), text.c_str(), cfgId, 14.0f, V(0.49f, 0.49f, 0.49f, 1.0f), size))
                openSubPanel(w);                                                 // FUN_140178d10(page, this)
            popFont();                                                           // FUN_1400559c0
            PopStyleVar(2);
            PopStyleColor(5);
        }
        changed = false;   // both paths return 0; the toggle syncs through FUN_140029550 itself
    }
    PopID();
    return changed;
}

// ---------------------------------------------------------------------------------------
// FUN_140197390 / FUN_140197f40 — settings panel frame shared by the module panel and the
// macro panel. panelBegin draws the window, header and Back button and leaves the title text
// to the caller (font 16, colour 0.82 pushed); panelBody opens the scrolling child;
// panelEnd closes everything and returns the content height.
// param_7 (`inputs`) false → dimmed header/body (alpha 0.5) and NoInputs window flags.
// ---------------------------------------------------------------------------------------
static int panelBegin(float px, float py, float pw, float ph, const char* title, bool inputs) {
    using namespace ImGui;
    int ret = 0;
    ImU32 cHead = C(0.15f, 0.15f, 0.16f);
    ImU32 cBody = C(0.121f, 0.121f, 0.133f);
    unsigned flags = 7;
    if (!inputs) {
        cHead = C(0.15f, 0.15f, 0.16f, 0.5f);
        cBody = C(0.121f, 0.121f, 0.13f, 0.5f);
        flags |= 0xc0200;
    }
    SetNextWindowPos(ImVec2(px, py + kY), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(pw, ph), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    PushStyleColor(ImGuiCol_WindowBg, V(0.2f, 0.2f, 0.2f, 0.0f));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    Begin(title, nullptr, wf(flags));
    PopStyleColor(1);
    ImDrawList* dl = GetWindowDrawList();
    ImVec2 hMin(px, py + kY), hMax(px + pw, py + 42 + kY);
    dl->AddRectFilled(hMin, hMax, cHead, 6.0f, corners(1));
    dl->AddRectFilled(ImVec2(hMin.x, hMax.y), ImVec2(hMax.x, GetCurrentWindow()->Rect().Max.y), cBody, 6.0f, corners(4));
    Indent(18.0f);
    Dummy(ImVec2(0, 8));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    if (texButton("Back", "Back", texSize("Back"), C(0.35f, 0.36f, 0.38f), C(1, 1, 1))) ret = 1;
    SameLine(0, 12.0f);
    pushFont(16.0f);
    PushStyleColor(ImGuiCol_Text, V(0.82f, 0.82f, 0.82f));
    TextUnformatted(title);
    PopStyleColor(1);
    popFont();
    return ret;
}

// `inputs` must be the value passed to panelBegin: the body child gets the window's flags.
static void panelBody(float pw, float ph, const char* title, bool inputs) {
    using namespace ImGui;
    PopStyleColor(3);   // Button colours pushed by panelBegin
    Unindent(18.0f);
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    Dummy(ImVec2(0, 2));
    PopStyleVar(1);
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(20, GetStyle().FramePadding.y));
    char childId[300];
    snprintf(childId, sizeof(childId), "%schild", title);
    // The child flags are the window's flags (7, or 7 | 0xc0200 without inputs): TTD
    // goal3_frames.json ColourHue CE8B7A:3F3 / ListDelete B057EC:2662 BeginChildEx flags 0xd0207
    // (= 0x10000 from BeginChildFrame | 0xc0207) under a panel Begin with 0xc0207.
    // The child is id-only (window name "<title>/%08X": TTD <dyn len> = title + 9, e.g.
    // RangeWidget AAA16C:71C len 30 under a len-21 title), as in FUN_1401957e0's BeginChildFrame.
    // UNSURE: 0x140197a94 -- the rest of FUN_140197390 is virtualized, so the id string is not
    // visible; "%schild" (0x140441c88, used by FUN_1401957e0) is kept.
    const unsigned flags = inputs ? 7u : (7u | 0xc0200u);
    BeginChild(GetID(childId), ImVec2(pw, ph - 42.0f), ImGuiChildFlags_FrameStyle, wf(flags));
    PopStyleColor(1);
    Dummy(ImVec2(0, 4));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 10));
}

static int panelEnd() {
    using namespace ImGui;
    PopStyleVar(1);
    Dummy(ImVec2(0, 0));
    int contentH = (int)GetCurrentWindow()->ContentSize.y;
    EndChild();
    PopStyleVar(1);
    End();
    PopStyleVar(3);
    PopStyleColor(1);
    return contentH;
}

// ---------------------------------------------------------------------------------------
// FUN_140178390 + FUN_140197390/FUN_140197f40 — module settings panel (260 px, slides in)
// ---------------------------------------------------------------------------------------
void GUI::renderSettingsPanel() {
    using namespace ImGui;
    static Anim slide(547, 805, 8, true);   // DAT_1404fe478: FUN_140013880(0x223, 0x325, 8.0, 1, 1)
    static Anim grow(0, 0, 7, false, false);   // 0x1401785d8: FUN_140013880(0, 0, 7.0, 0, linear 0)
    static Anim sub(0, 20, 7, false);   // DAT_1404fe488: shrinks the panel while the sub-panel is out
    int x = slide.get(m_sidebar);
    if (m_sidebar && x >= 805) { m_openModule = nullptr; return; }
    Module* m = m_openModule;

    // FUN_140178390: to = +0x460; a change against the last frame's value (DAT_1404fe274)
    // forces "changed" (+0x22); target = +0x460 >= 1 && !((double)to < value).
    // (Fixed 2026-12-05: both steps were missing, so the panel never re-grew or shrank.)
    static int s_prevExtra = 0;   // DAT_1404fe274
    grow.to = (float)m_panelExtra;
    if (m_panelExtra != s_prevExtra) grow.changed = true;
    int ex = grow.get(m_panelExtra >= 1 && !((double)m_panelExtra < grow.v));
    s_prevExtra = m_panelExtra;
    int sh = sub.get(!m_subClosed);
    const float px = (float)x;
    const float py = (float)(int)((94.0 - (double)ex * 0.8) + (double)(sh / 2));
    const float pw = 260.0f;
    const float ph = (float)((ex + 381) - sh);
    const bool inputs = m_subClosed;    // FUN_140178390(param_1 = sub-panel open)

    char title[256];
    snprintf(title, sizeof(title), "%s Settings", m->getName().c_str());
    const bool fav = std::find(m_favorites.begin(), m_favorites.end(), m) != m_favorites.end();

    int ret = panelBegin(px, py, pw, ph, title, inputs);
    // Favorite star (FUN_140178390): orange when favorited, dark otherwise; hover tints differ.
    ImVec2 fs = texSize("Favorite");
    ImU32 tint  = fav ? C(0.92f, 0.5f, 0.17f) : C(0.082f, 0.086f, 0.094f);
    ImU32 tintH = fav ? C(0.82f, 0.6f, 0.15f) : C(0.7f, 0.38f, 0.12f);
    SameLine(GetWindowWidth() - fs.x - 24.0f, -1.0f);
    if (texButton("Favorite", "Favorite", fs, tint, tintH)) ret = 2;
    panelBody(pw, ph, title, inputs);

    g_curSettings = &m->getSettings();
    for (auto& up : m->getSettings()) {
        Setting* s = up.get();
        if (s->parentSetting || s->parentEnum) continue;   // children render under their parent
        pushFont(16.0f);
        renderSetting(s);
        popFont();
    }
    g_curSettings = nullptr;

    int contentH = panelEnd();

    contentH += 0x30;
    const int base = 381;
    if (base - 5 < contentH) m_panelExtra = std::min(contentH - base + 5, 120);
    else m_panelExtra = 0;
    // FUN_140178390: +0x460 = 0 while the sub-panel is open (DAT_1404ce54b == 0).
    if (!m_subClosed) m_panelExtra = 0;

    if (ret == 1) openModule(nullptr);   // FUN_1401750a0(0)
    if (ret == 2) {
        if (fav) m_favorites.erase(std::remove(m_favorites.begin(), m_favorites.end(), m), m_favorites.end());
        else m_favorites.push_back(m);
    }
}

// ---------------------------------------------------------------------------------------
// FUN_140178a50 — 250x381 panel at y 94 sliding between x 557 and 805, titled with the
// setting's name; Back closes it. A page that reports a change gets its sync slot.
// ---------------------------------------------------------------------------------------
void GUI::renderSubPanel() {
    using namespace ImGui;
    static Anim slide(557, 805, 7, true);   // DAT_1404fded8 (static init 0x140002060): FUN_140013880(0x325 - 0xf8, 0x325, 7.0, 1, 1)
    const int x = slide.get(m_subClosed);
    if (!m_subPanel) return;
    // FUN_1400560c0 (SetNextWindowFocus) while the animator's changed flag (+0x22) is set,
    // i.e. on the open/close transition, so the panel comes in front of the settings panel.
    static bool s_prevClosed = true;
    if (m_subClosed != s_prevClosed) { SetNextWindowFocus(); s_prevClosed = m_subClosed; }
    char title[256];
    // obj+0xc: for the blocks page the object is the "Search Blocks" feature itself.
    snprintf(title, sizeof(title), "%s",
             dynamic_cast<BlockListSetting*>(m_subPanel) ? "Search Blocks" : m_subPanel->name.c_str());
    int ret = panelBegin((float)x, 94.0f, 250.0f, 381.0f, title, true);
    panelBody(250.0f, 381.0f, title, true);
    if (auto* c = dynamic_cast<ColorSetting*>(m_subPanel)) {
        if (colorPage(c)) if (Module* own = settingOwner(m_openModule, c)) Sync::color(own, c);
    } else if (dynamic_cast<BlockListSetting*>(m_subPanel)) {
        renderBlocksPage();
    } else if (auto* g = dynamic_cast<GroupSetting*>(m_subPanel)) {
        // FUN_1400264a0 (group vtable [1]): for each +0x630 child, if (!client+0x31 ||
        // child+0x221) and child->draw() -> child->vtable+0x20 (sync). No pushFont here, unlike
        // the module panel loop. Returns 0, so FUN_140178a50 never calls the group's sync.
        // client+0x31 (FUN_14019bc60) is treated as clear, as in the prune/tooltip notes in
        // Setting.h. renderSetting syncs a changed child itself. g_curSettings lets bool
        // children (Teams by color) find their own children.
        g_curSettings = m_openModule ? &m_openModule->getSettings() : nullptr;
        for (Setting* c : g->children) renderSetting(c);
        g_curSettings = nullptr;
    } else if (auto* w = dynamic_cast<ItemWhitelistSetting*>(m_subPanel)) {
        renderWhitelistPage(w);   // whitelist vtable [1]; returns 0, so no vtable+0x20 call
    }
    panelEnd();
    if (ret == 1) openSubPanel(nullptr);
}

// FUN_14016deb0 — Search Blocks page: a bordered "inputblocks" box with the "Block Name / ID"
// input and a round Add button, then one row per block. Adding, toggling, recolouring or
// deleting pushes message 113 once at the end.
bool GUI::renderBlocksPage() {
    using namespace ImGui;
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 14));
    PushStyleColor(ImGuiCol_ChildBg, V(0.082f, 0.086f, 0.094f));
    PushStyleColor(ImGuiCol_Border, V(0.239f, 0.239f, 0.25f));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);   // 1.77 var 0xc
    PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
    BeginChild("inputblocks", ImVec2(210, 36), ImGuiChildFlags_Borders, 0);
    PopStyleVar(2);
    PopStyleColor(2);
    pushFont(15.0f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 10));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(10, 0));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Text, V(0.49f, 0.49f, 0.49f));
    // FUN_14008e9a0("Block Name / ID", "blockadd", (170,26), DAT_1404fe250, 0x1e, 0x20)
    // (FUN_14016deb0) -> FUN_140095e00: see ImGuiInputTextFlags_ReconVapeLabel.
    bool add = InputTextEx("Block Name / ID", "blockadd", m_blockInput, 0x1e, ImVec2(170, 26),
                           ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_ReconVapeLabel);
    const bool inputIdle = !IsItemActive();
    PopStyleColor(2);
    PopStyleVar(2);
    popFont();
    SameLine(0, -1);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 7));
    bool click = texButton("blockaddbutton", "Add", ImVec2(21, 21), C(0.35f, 0.36f, 0.38f), C(1, 1, 1),
                           C(0.176f, 0.18f, 0.188f));
    if ((click || add) && m_blockInput[0]) {
        // FUN_14016e890: id = _time64 as text, then FUN_14016f340(name, id).
        SearchBlocks::get().add(m_blockInput, std::to_string((long long)_time64(nullptr)));
        Sync::searchBlocks();                                  // FUN_14016c960
        memset(m_blockInput, 0, sizeof(m_blockInput));
    }
    PopStyleVar(1);
    if (inputIdle && !IsItemHovered()) memset(m_blockInput, 0, sizeof(m_blockInput));
    EndChild();
    PopStyleVar(1);
    PopStyleColor(3);

    SearchBlock* del = nullptr;
    for (auto& b : SearchBlocks::get().list()) {
        int r = blockRow(b.get());
        if (r == 1 || r == 3) m_blocksDirty = true;
        if (r == 2) del = b.get();
    }
    if (del) {
        SearchBlocks::get().remove(del->id);
        m_blocksDirty = true;
    }
    if (m_blocksDirty) {
        Sync::searchBlocks();
        m_blocksDirty = false;
    }
    return false;
}

// FUN_140029670(w, item, sync): append a copy unless an equal string (strcmp) is already
// listed; with `sync`, FUN_140029550 (message 111).
static void whitelistAdd(Module* owner, ItemWhitelistSetting* w, const char* item, bool sync) {
    for (auto& it : w->items) if (it == item) return;
    w->items.push_back(item);
    if (sync && owner) Sync::whitelist(owner, w);
}

// FUN_140029750(w, item, sync): rebuild +0x4b8 without the entries equal to `item`; with
// `sync`, FUN_140029550.
static void whitelistRemove(Module* owner, ItemWhitelistSetting* w, const std::string& item, bool sync) {
    std::vector<std::string> keep;
    for (auto& it : w->items) if (it != item) keep.push_back(it);
    w->items = keep;
    if (sync && owner) Sync::whitelist(owner, w);
}

static void hoverTooltip(const char* text);   // FUN_140197fb0 (defined below)

// FUN_140028900 -- whitelist editor (vtable 0x140442fc0 [1]), drawn in the sub-panel.
bool GUI::renderWhitelistPage(ItemWhitelistSetting* w) {
    using namespace ImGui;
    // 0x140028930: items.size() > 10 is computed into a local that is never read.
    char childId[0x100];
    snprintf(childId, sizeof(childId), "%sc", (std::string("Configure") + w->name +
                                                std::to_string(w->index)).c_str());   // DAT_1404255c4, +0x494
    const ImVec4 grey(0.49f, 0.49f, 0.49f, 1.0f);                                    // 0x140447694
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));                                   // 0x1400289e9 (0x15)
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));                            // 0x140028a15 (0x16)
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));                             // 0x140028a41 (0x17)
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 14.0f));                        // 0x140028a66 (1.77 var 0xd)
    PushStyleColor(ImGuiCol_ChildBg, V(0.082f, 0.086f, 0.094f, 1.0f));                // 0x140028aa6 (3)
    PushStyleColor(ImGuiCol_Border, V(0.239f, 0.239f, 0.25f, 1.0f));                  // 0x140028ae6 (5)
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);                                // 0x140028af8 (0xc)
    PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);                                  // 0x140028b0a (6)
    // FUN_140057530 = width of the rect at window+0x268.
    // window+0x268 is ContentRegionRect (FUN_140057440 reads its Max at +0x270), so this is
    // GetWindowContentRegionWidth.
    BeginChild(childId, ImVec2(GetCurrentWindow()->ContentRegionRect.GetWidth(), 36.0f),
               ImGuiChildFlags_Borders, 0);                                           // FUN_14004e610(.., 1, 0)
    PopStyleVar(2);
    PopStyleColor(2);
    pushFont(15.0f);                                                                  // 0x140028b60
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 10.0f));                   // 0x140028b8a (0xa)
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(10.0f, 0));                   // 0x140028baf (0xe)
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));                                  // 0x140028bdb (7)
    PushStyleColor(ImGuiCol_Text, grey);                                              // 0x140028bea (0)
    // FUN_14008e9a0(hint "Add Item" 0x1404255c8, id +0x3d4 "input%s", (width - 36, 26),
    // buf +0x3b4, 0x20, flags 0x20 = EnterReturnsTrue, 0, 0).
    // FUN_14008e9a0(label, id, size, buf, n, flags) -> FUN_140095e00, VapeLite's modified
    // InputTextEx: GetID(id); "Add Item" drawn in-frame only while empty and inactive; item
    // width = frame + ItemInnerSpacing.x. Ported as ImGuiInputTextFlags_ReconVapeLabel.
    char inputId[0x100];
    snprintf(inputId, sizeof(inputId), "input%s", w->name.c_str());
    const bool enter = InputTextEx("Add Item", inputId, w->input, 0x20,
                                   ImVec2(GetCurrentWindow()->ContentRegionRect.GetWidth() - 36.0f, 26.0f),
                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_ReconVapeLabel);
    const bool notActive = !IsItemActive();                                           // FUN_14004e0f0
    PopStyleColor(2);
    PopStyleVar(2);
    popFont();
    hoverTooltip("Common item names: hand, swords, shovels, axes, pickaxes, blocks, slot [1-9]");   // 0x1404255e0
    SameLine(0, -1.0f);                                                               // FUN_140056c10
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 7.0f));                        // 0x140028cfb
    char addId[0x100];
    snprintf(addId, sizeof(addId), "add%s", w->name.c_str());                         // +0x414
    // FUN_140086e70(tex "Add" 0x140425630, id, (21,21), uv (0,0)-(1,1), -1, bg 0,
    // tint (0.35,0.36,0.38), hover tint 1, hover circle (0.176,0.18,0.188), circle 0)
    const bool click = texButton(addId, "Add", ImVec2(21.0f, 21.0f), C(0.35f, 0.36f, 0.38f), C(1, 1, 1),
                                 C(0.176f, 0.18f, 0.188f));
    if ((click || enter) && w->input[0]) {
        whitelistAdd(m_openModule, w, w->input, true);                                // FUN_140029670(.., 1)
        memset(w->input, 0, sizeof(w->input));
    }
    PopStyleVar(1);
    if (notActive && !IsItemHovered(0)) memset(w->input, 0, sizeof(w->input));       // FUN_140049530(0)
    EndChild();                                                                       // FUN_14004e6b0

    PushStyleColor(ImGuiCol_ChildBg, V(0.15f, 0.15f, 0.16f, 1.0f));                  // 0x140029053 (3)
    PushStyleColor(ImGuiCol_Border, V(0, 0, 0, 0));                                   // 0x14002907f (5)
    PushStyleColor(ImGuiCol_Text, grey);                                              // 0x14002908e (0)
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);                                // 0x14002909b (0xc)
    PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);                                  // 0x1400290ad (6)
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2.0f));                         // 0x1400290d2 (0xd)
    pushFont(14.0f);                                                                  // 0x1400290e1
    std::string pending;
    bool havePending = false;
    int i = 0;
    for (auto& item : w->items) {
        char rowId[0x200], delId[0x200];
        snprintf(rowId, sizeof(rowId), "%s%i", item.c_str(), i);                      // DAT_140425634
        BeginChild(rowId, ImVec2(GetCurrentWindow()->ContentRegionRect.GetWidth(), 28.0f),
                   ImGuiChildFlags_None, 0);                                          // FUN_14004e610(.., 0, 0)
        Indent(14.0f);                                                                // FUN_140056f60
        Dummy(ImVec2(0, 4.0f));                                                       // FUN_140088270
        // FUN_14007dba0 = Text(item) with the item as the format (see settingTooltip). RECON
        // guard: TextUnformatted -- a user-typed '%' would be read as a conversion there.
        TextUnformatted(item.c_str());
        SameLine(GetCurrentWindow()->ContentRegionRect.GetWidth() - 22.0f, -1.0f);
        snprintf(delId, sizeof(delId), "%s%idel", item.c_str(), i);                   // DAT_140425640
        PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));                       // 0x14002925d
        // FUN_140086e70(tex "Delete" 0x140425648, id, (18,18), same colours as Add)
        if (texButton(delId, "Delete", ImVec2(18.0f, 18.0f), C(0.35f, 0.36f, 0.38f), C(1, 1, 1),
                      C(0.176f, 0.18f, 0.188f))) {
            pending = item;
            havePending = true;
        }
        PopStyleVar(1);
        Unindent(14.0f);                                                              // FUN_140057010
        EndChild();
        ++i;
    }
    if (havePending) whitelistRemove(m_openModule, w, pending, true);                 // FUN_140029750(.., 1)
    popFont();
    PopStyleVar(3);
    PopStyleColor(3);
    PopStyleVar(1);    // ItemSpacing (0, 14)
    PopStyleColor(3);  // Button colours
    return false;
}

// FUN_14016cfd0 — one block: a 210-px bordered frame in the block's colour, 36 px tall or
// 166 px when expanded. Header: arrow + name button (toggles expansion), enable toggle and
// a Delete button; expanded: Color / Saturation / Vibrance sliders that recompute RGB.
// Returns 1 toggled, 2 delete, 3 recoloured.
int GUI::blockRow(SearchBlock* b) {
    using namespace ImGui;
    int ret = 0;
    char frameId[300], toggleId[300], openId[300], delId[300], hueId[300], satId[300], vibId[300];
    snprintf(frameId, sizeof(frameId), "frame%s", b->id.c_str());
    snprintf(toggleId, sizeof(toggleId), "toggle%s", b->id.c_str());
    snprintf(openId, sizeof(openId), "open%s", b->id.c_str());
    snprintf(delId, sizeof(delId), "del%s", b->id.c_str());
    snprintf(hueId, sizeof(hueId), "hue%s", b->id.c_str());
    snprintf(satId, sizeof(satId), "sat%s", b->id.c_str());
    snprintf(vibId, sizeof(vibId), "vib%s", b->id.c_str());
    const char* arrow = b->flag11 ? "ArrowUp" : "Arrow";
    const ImVec4 grey(0.49f, 0.49f, 0.49f, 1.0f);

    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_ChildBg, V(0.15f, 0.15f, 0.16f));
    PushStyleColor(ImGuiCol_Border, V(b->r, b->g, b->b));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);
    PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
    Dummy(ImVec2(0, 6));
    BeginChild(frameId, ImVec2(210, b->flag11 ? 166.0f : 36.0f), ImGuiChildFlags_Borders, 0);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 0));
    Dummy(ImVec2(0, 2));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    PushStyleColor(ImGuiCol_Text, b->enabled ? V(1, 1, 1) : grey);
    pushFont(15.0f);
    if (labeledImageButton(openId, arrow, b->name.c_str(), ImVec2(6, 3), ImVec2(140, 32), -1.0f, 0,
                           C(0.49f, 0.49f, 0.5f)))
        b->flag11 = !b->flag11;
    popFont();
    PopStyleColor(1);
    PopStyleVar(1);
    SameLine(0, -1);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 3));
    if (toggleWidget("", toggleId, &b->enabled, ImVec2(36, 19), -1.0f)) ret = 1;
    PopStyleVar(1);
    SameLine(0, -1);
    Dummy(ImVec2(6, 0));
    SameLine(0, -1);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 7));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (texButton(delId, "Delete", ImVec2(18, 18), C(0.35f, 0.36f, 0.38f), C(1, 1, 1), C(0.176f, 0.18f, 0.188f)))
        ret = 2;
    PopStyleVar(2);
    PopStyleColor(3);
    if (b->flag11) {
        Indent(12.0f);
        PushStyleVar(ImGuiStyleVar_GrabMinSize, 14.0f);
        PushStyleColor(ImGuiCol_Text, grey);
        pushFont(14.0f);
        int a = colorSlider("Color", hueId, &b->hue, 0, b->hue, b->sat, b->val, 1.0f);
        int s = colorSlider("Saturation", satId, &b->sat, 1, b->hue, b->sat, b->val, 1.0f);
        int v = colorSlider("Vibrance", vibId, &b->val, 2, b->hue, b->sat, b->val, 1.0f);
        if (a || s || v) {
            SearchBlocks::hsvToRgb(b->hue, b->sat, b->val, b->r, b->g, b->b);
            ret = 3;
        }
        popFont();
        PopStyleColor(1);
        PopStyleVar(1);
        Unindent(12.0f);
    }
    PopStyleVar(1);
    EndChild();
    PopStyleVar(2);
    PopStyleColor(2);
    PopStyleVar(1);
    return ret;
}

// ---------------------------------------------------------------------------------------
// FUN_1401957e0 — "Options" page (Settings icon): dims the GUI and slides in the GUI's own
// settings (feature -4) with the version string.
// ---------------------------------------------------------------------------------------
void GUI::renderOptionsPage() {
    using namespace ImGui;
    const int pw = 0x104;   // 260
    const int ph = 0x1fb - ((int)kOptY - (int)kY);
    static Anim slide((float)(0x327 - pw), 0x325, 10, true);   // DAT_1404fe790: (0x327 - 0x104, 0x325, 10.0, 1, 1)
    static Anim dim(0, 30, 10, false);   // DAT_1404fe7a0: FUN_140013880(0, 0x1e, 10.0, 0, 1)
    int x = slide.get(!m_optionsOpen);
    if (!m_optionsOpen && x >= 0x325) return;

    float dimA = dim.get(m_optionsOpen) / 100.0f;
    SetNextWindowPos(ImVec2(1, kOptY + 1), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(803, (float)(0x1f9 - ((int)kOptY - (int)kY))), ImGuiCond_Always);
    unsigned bf = 0x7f;
    // 0x140195b02: |= 0x2000 (1.77 NoBringToFrontOnFocus) when FUN_140174e70(dim animator
    // DAT_1404fe7a0) is true, i.e. the dim has reached its target (open or closed). TTD
    // goal3_frames.json Options E9E1B1:1569: "settings_blur" flags 0x207f while fully open.
    if (dim.finished()) bf |= 0x2000;
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, dimA));
    PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.0f));
    Begin("settings_blur", nullptr, wf(bf));
    End();
    PopStyleColor(2);

    bool back = false;
    const ImU32 cHead = C(0.15f, 0.15f, 0.16f);
    const ImU32 cBody = C(0.12f, 0.12f, 0.13f);
    SetNextWindowPos(ImVec2((float)x, kOptY), ImGuiCond_Always);
    SetNextWindowSize(ImVec2((float)pw, (float)ph), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    PushStyleColor(ImGuiCol_WindowBg, V(0.2f, 0.2f, 0.2f, 0.0f));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    // FUN_1400560c0 (SetNextWindowFocus) only while the slide animator's "changed" flag (+0x22)
    // is set, i.e. on the open/close transition — not every frame (that would close popups).
    static bool s_prevOpen = false;
    if (m_optionsOpen != s_prevOpen) { SetNextWindowFocus(); s_prevOpen = m_optionsOpen; }
    Begin("Options", nullptr, wf(7));
    PopStyleColor(1);
    ImDrawList* dl = GetWindowDrawList();
    ImVec2 hMin((float)x, kOptY), hMax((float)(x + pw), kOptY + 42);
    dl->AddRectFilled(hMin, hMax, cHead, 0.0f, corners(0xf));
    dl->AddRectFilled(ImVec2(hMin.x, hMax.y), ImVec2(hMax.x, GetCurrentWindow()->Rect().Max.y), cBody, 0.0f, corners(0xf));
    Indent(18.0f);
    Dummy(ImVec2(0, 8));
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
    if (texButton("backbutton", "Back", texSize("Back"), C(0.35f, 0.36f, 0.38f), C(1, 1, 1))) back = true;
    SameLine(0, 12.0f);
    pushFont(16.0f);
    PushStyleColor(ImGuiCol_Text, V(0.82f, 0.82f, 0.82f));
    Text("%s", "Options");
    PopStyleColor(1);
    popFont();
    pushFont(12.0f, true);
    // FUN_1401957e0: fVar6 = FUN_14015fd10() (GetContentRegionAvail().x, read before the
    // SameLine), then FUN_140056c10(fVar6 - 30.0, -1). (Was GetWindowWidth() - 48.)
    {
        const float avail = GetContentRegionAvail().x;
        SameLine(avail - 30.0f, -1.0f);
    }
    PushStyleColor(ImGuiCol_Text, V(0.34f, 0.36f, 0.38f));
    Text("%i.%i.%i", 3, 4, 2);
    PopStyleColor(1);
    popFont();
    PopStyleColor(3);
    Unindent(18.0f);
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    Dummy(ImVec2(0, 2));
    PopStyleVar(1);
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(20, GetStyle().FramePadding.y));
    // 0x1401963bc..0x140196418: id = window GetID("%schild" (0x140441c88) % "Options"), then
    // BeginChildFrame(id, ...) (FUN_14004e940) -- an id-only child, window name "Options/%08X"
    // (TTD Options E9E1B8:960: <dyn len=16>).
    BeginChild(GetID("Optionschild"), ImVec2((float)pw, (float)(ph - 0x32)), ImGuiChildFlags_FrameStyle, wf(7));
    PopStyleColor(1);
    Dummy(ImVec2(0, 4));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 10));

    // GUI settings feature (FUN_14017a470), in registration order:
    //   GUI Theme, feature -9, feature -8, feature -2 (FUN_1400bb150 wrappers that call the
    //   wrapped feature's vtable+0x68), separator (FUN_140181480 → ImGui::Separator),
    //   Middleclick friends, Temp Disable, Text GUI {Mode, Chroma Text GUI}, separator.
    // VERIFIED ids (original exe's settings API, 2026-12-02): -9 = Self Destruct, -8 = In-Game
    // GUI, -2 = Hide -- so the order is Self Destruct, In-Game GUI, Hide.
    GuiSettings& gs = guiSettings();
    pullOptionSettings();
    g_curSettings = gs.list;
    auto draw = [&](Setting* st) { pushFont(16.0f); renderSetting(st); popFont(); };
    draw(gs.theme);
    ModuleManager& mm = ModuleManager::get();
    Module* sd = mm.featureById(-9);
    Module* igg = mm.featureById(-8);
    Module* hide = mm.featureById(-2);
    bindFeature("Self Destruct bind", &mm.sdEnabled->value, sd->keyPtr(), &sd->waitingKey, "bindsd");
    bindFeature("Enable In-Game GUI", &mm.igGuiEnabled->value, igg->keyPtr(), &igg->waitingKey, "bindgui");
    bindFeature("Enable Hide", &mm.hideEnabled->value, hide->keyPtr(), &hide->waitingKey, "bindhide");
    Separator();
    draw(gs.middleclick);
    draw(gs.tempDisable);
    draw(gs.textGui);
    Separator();
    // FUN_14017a3c0 (the -4 entry's vtable+0x60, called at 0x1401964a3) draws every top-level
    // setting of its vector +0x490 (vtable[0], parent +0x228 == 0), then calls vtable+0x60 of
    // +0x540 = the "global" entry (ctor FUN_14017a2f0 -> FUN_140032170(-10, "global"), vtable
    // 0x1404430b0, slot +0x60 = FUN_1400322e0): the same loop over ITS settings -- "Save module
    // states" (idx 0) and "Show tooltips" (idx 1). TTD Options E9E1BC..E9E1F3: 8 bool rows.
    for (Setting* st : { (Setting*)mm.saveModuleStates, (Setting*)mm.showTooltips })
        if (st && !st->parentSetting) draw(st);
    g_curSettings = nullptr;
    pullOptionSettings();

    PopStyleVar(1);
    EndChild();
    PopStyleVar(1);
    End();
    PopStyleVar(3);
    PopStyleColor(1);
    if (back) m_optionsOpen = false;
}

// FUN_140174120 (bindhide) / FUN_140174800 (bindgui) / FUN_14017dbc0 (bindsd): the feature's
// bool (+0x4f8), and while it is on, a full-width 28-px bind button. Click: waiting → cancel;
// unbound → wait for a key; bound → unbind.
// The registry entries own these settings; the GUI fields mirror them for the code that reads
// the fields (overlay feeds, HUD, middle-click handler).
void GUI::pullOptionSettings() {
    ModuleManager& mm = ModuleManager::get();
    if (!mm.optMiddleclick) return;
    m_middleclickFriends = mm.optMiddleclick->value;
    m_tempDisable        = mm.optTempDisable->value;
    m_textGui            = mm.optTextGui->value;
    m_textGuiMode        = mm.optMode->value;
    m_chromaTextGui      = mm.optChroma->value;
    m_guiTheme           = mm.optTheme->value;
    m_bindHideEnabled    = mm.hideEnabled->value;
    m_bindGuiEnabled     = mm.igGuiEnabled->value;
    m_bindCloseEnabled   = mm.sdEnabled->value;
}

// Config load writes the fields; this hands them to the registry entries once.
void GUI::pushOptionSettings() {
    ModuleManager& mm = ModuleManager::get();
    if (!mm.optMiddleclick) return;
    mm.optMiddleclick->value = m_middleclickFriends;
    mm.optTempDisable->value = m_tempDisable;
    mm.optTextGui->value     = m_textGui;
    mm.optMode->value        = m_textGuiMode;
    mm.optChroma->value      = m_chromaTextGui;
    mm.optTheme->value       = m_guiTheme;
    mm.hideEnabled->value    = m_bindHideEnabled;
    mm.igGuiEnabled->value   = m_bindGuiEnabled;
    mm.sdEnabled->value      = m_bindCloseEnabled;
}

bool GUI::bindFeature(const char* boolName, bool* enabled, int* key, bool* waiting, const char* id) {
    using namespace ImGui;
    pushFont(16.0f);
    PushStyleVar(ImGuiStyleVar_FrameRounding, 2.0f);
    PushStyleColor(ImGuiCol_Border, V(0.1f, 0.12f, 0.16f, 0.2f));
    auto it = m_settingAnim.find((Setting*)(void*)enabled);
    if (it == m_settingAnim.end()) {
        it = m_settingAnim.emplace((Setting*)(void*)enabled, Anim(0, 100, 7, false)).first;   // BoolSetting ctor @0x14001c274: FUN_140013880(0, 100, 7.0, 0, 1) -> +0x250 (starts at 0)
    }
    float a = it->second.step(*enabled) / 100.0f;
    toggleWidget(boolName, boolName, enabled, ImVec2(36, 19), a);
    PopStyleColor(1);
    PopStyleVar(1);
    popFont();
    if (!*enabled) return false;

    const bool wait = *waiting;
    const bool unbound = *key == 0;
    std::string kn = keyName(*key);
    const char* label = wait ? "PRESS A KEY TO ASSIGN..." : (unbound ? "UNBOUND | CLICK TO BIND" : kn.c_str());
    ImVec4 btn  = wait ? V(0.18f, 0.18f, 0.2f) : (unbound ? V(0.12f, 0.12f, 0.13f) : V(0.15f, 0.15f, 0.16f));
    ImVec4 text = wait ? V(1, 1, 1) : (unbound ? V(0.82f, 0.82f, 0.82f) : accent());
    PushStyleColor(ImGuiCol_Button, btn);
    PushStyleColor(ImGuiCol_ButtonHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_ButtonActive, V(0.71f, 0.8f, 0.8f, 0.08f));
    PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f));
    PushStyleColor(ImGuiCol_Text, text);
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.25f);
    pushFont(14.0f);
    char full[128];
    snprintf(full, sizeof(full), "%s##%s", label, id);
    bool pressed = Button(full, ImVec2(GetContentRegionAvail().x, 28.0f));
    if (pressed) {
        if (wait) *waiting = false;
        else if (unbound) *waiting = true;
        else { *waiting = false; *key = 0; }
    }
    popFont();
    PopStyleVar(1);
    PopStyleColor(5);
    return pressed;
}

// FUN_140197fb0(text, 0) — hover tooltip, shown only while "Show tooltips" (global feature
// FUN_140034450 +0x500) is on.
static void hoverTooltip(const char* text) {
    using namespace ImGui;
    ModuleManager& mm = ModuleManager::get();
    if (!IsItemHovered(0) || !mm.showTooltips || !mm.showTooltips->value) return;
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
    PushStyleVar(ImGuiStyleVar_WindowRounding, 3.0f);
    PushStyleColor(ImGuiCol_PopupBg, (ImU32)0xff2b2828);
    PushStyleColor(ImGuiCol_Text, (ImU32)0xffd2d2d2);
    BeginTooltip();
    pushFont(14.0f);
    Text("%s", text);
    popFont();
    EndTooltip();
    PopStyleColor(2);
    PopStyleVar(2);
}

// FUN_140181a20 — Sync button (Sync feature's vtable+0x68), left of the Settings icon.
// busy = feature+0x4f8 byte (cloud sync in progress; cloud sync is not reconstructed, so the
// recon only has the spinning angle DAT_1404fe28c). secs = FUN_140181580 (seconds since the
// last sync). The 25-ms timer is feature+0x508 (FUN_140183530 / FUN_140183510).
void GUI::renderSyncButton() {
    using namespace ImGui;
    if (!m_syncInit) { m_syncTimer = GetTickCount(); m_syncInit = true; }
    ModuleManager& smm = ModuleManager::get();
    const bool busy = smm.syncBusy();          // feature+0x4f8
    const int secs = smm.syncSecs();           // FUN_140181580
    std::string texName = "Sync";                         // DAT_14043edb0
    ImVec2 ts = texSize(texName);
    ImVec4 tint(0.35f, 0.36f, 0.38f, 1.0f), tintH(1, 1, 1, 1);
    if (!busy && m_syncAngle == 0.0f) {
        if (secs < 60) { tint = ImVec4(0.35f, 0.36f, 0.38f, 0.3f); tintH = ImVec4(0.35f, 0.36f, 0.38f, 0.3f); }
    } else {
        tint = ImVec4(0.35f, 0.36f, 0.38f, 0.6f); tintH = ImVec4(0.35f, 0.36f, 0.38f, 0.6f);
    }
    ModuleManager& mm = ModuleManager::get();
    const bool enabled = m_syncAngle == 0.0f && !busy && mm.saveModuleStates && mm.saveModuleStates->value;
    if (enabled) {
        tint = ImVec4(1, 1, 1, 1); tintH = ImVec4(1, 1, 1, 1);
        if (secs < 60) { tint = ImVec4(1, 1, 1, 0.5f); tintH = ImVec4(1, 1, 1, 0.5f); }
        texName = "Sync_Enabled_1";
        ts = texSize(texName);
    }
    if ((busy || m_syncAngle != 0.0f) && GetTickCount() - m_syncTimer >= 25) {
        m_syncAngle += 10.0f;
        m_syncTimer = GetTickCount();
    }
    const ImVec2 sz((float)((int)ts.x / 2), (float)((int)ts.y / 2));
    ImGuiWindow* w = GetCurrentWindow();
    if (enabled) {
        const ImVec2 pos = w->DC.CursorPos;
        const ImVec4 acc = accent();
        w->DrawList->AddImage(tex("Sync_Enabled_2"), pos, pos + sz, ImVec2(0, 0), ImVec2(1, 1), C(acc.x, acc.y, acc.z, acc.w));
        w->DrawList->AddImage(tex("Sync_Enabled_2"), pos, pos + sz, ImVec2(0, 0), ImVec2(1, 1), C(0.35f, 0.36f, 0.38f, 0.3f));
    }
    // FUN_1400869f0(tex, angle rad, size, uv0, uv1, pad -1, bg (0,0,0,0), tint, tintHover)
    bool pressed = false;
    ImGuiID id = w->GetID("#image");
    ImRect bb(w->DC.CursorPos, w->DC.CursorPos + sz);
    ItemSize(bb);
    if (ItemAdd(bb, id)) {
        bool hov = false, held = false;
        pressed = ButtonBehavior(bb, id, &hov, &held);
        float ang = m_syncAngle * 3.1415927f / 180.0f, c = cosf(ang), sn = sinf(ang);
        ImVec2 ctr = bb.GetCenter(), h = sz * 0.5f;
        auto rot = [&](float x, float y) { return ImVec2(ctr.x + x * c - y * sn, ctr.y + x * sn + y * c); };
        const ImVec4& t = hov ? tintH : tint;
        w->DrawList->AddImageQuad(tex(texName), rot(-h.x, -h.y), rot(h.x, -h.y), rot(h.x, h.y), rot(-h.x, h.y),
                                  ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), C(t, t.w));
    }
    // 0x140181e9a: pressed and FUN_140181580 > 60 -> vtable+0x38(1, 0) (FUN_140181970: busy,
    // worker thread). The spin starts from the busy flag above.
    if (pressed && secs > 60)
        if (Module* f = smm.featureById(0)) f->queueToggle(true, false);
    if (!enabled) {
        SameLine(0, -1);
        Dummy(ImVec2(4, 7));
        SameLine(0, -1);
    }
    hoverTooltip("Sync settings - Saves your settings to the cloud\nMake sure to sync your settings after changing any settings");
    if (m_syncAngle >= 360.0f) m_syncAngle = 0.0f;
}

// ---------------------------------------------------------------------------------------
// Tab pages (feature vtable+0x60). Friends FUN_1400308d0, Macros FUN_1400ae8c0,
// Profiles FUN_1401631d0. Each has a 198-px "list" window on the left (title button, an
// "Add new ..." input with a round accent "Add" button, separator) and a "rightside" window.
// Window flags: 0x47, or 0xc2247 while the Options page has the inputs.
// ---------------------------------------------------------------------------------------

// Left-column header: Button colours must already be transparent. Font 18.
static bool pageTitle(const char* label, bool selected, ImVec4 textCol) {
    using namespace ImGui;
    pushFont(18.0f);
    PushStyleColor(ImGuiCol_Text, textCol);
    bool r = categoryButton(label, ImVec2(0, 35), selected, C(accent(), 1.0f));
    PopStyleColor(1);
    popFont();
    return r;
}

// The "Add new ..." row shared by the three pages: Indent(5), hint input (avail-32 x 20,
// EnterReturnsTrue), Unindent, SameLine, 21x21 "Add" image button on an accent circle
// (accent + 0.1 while hovered), Separator. Returns true on Enter or click.
static bool addRow(const char* hint, const char* id, char* buf, int bufSize) {
    using namespace ImGui;
    const ImVec4 acc = accent();
    pushFont(16.0f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_Text, V(0.49f, 0.49f, 0.49f));
    Indent(5.0f);
    // FUN_14008e9a0(label, id, ...) -> FUN_140095e00 (Friends 0x1400308d0, Macros 0x1400ae8c0,
    // Profiles 0x140162550): the id string is hashed, the label is the in-frame placeholder.
    // Width: FUN_140057530 = GetWindowContentRegionWidth() (window+0x268 ContentRegionRect width),
    // which the Indent(5) does not shrink -- not GetContentRegionAvail().x.
    bool add = InputTextEx(hint, id, buf, bufSize,
                           ImVec2((ImGui::GetCurrentWindow()->ContentRegionRect.GetWidth() - 27.0f) - 5.0f, 20.0f),
                           ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_ReconVapeLabel);
    Unindent(5.0f);
    SameLine(0, -1);
    if (!add)
        add = texButton("addbutton", "Add", ImVec2(21, 21), C(1, 1, 1), C(1, 1, 1),
                        C(acc.x + 0.1f, acc.y + 0.1f, acc.z + 0.1f, acc.w), C(acc, acc.w));
    Separator();
    PopStyleColor(2);
    PopStyleVar(2);
    popFont();
    return add;
}

// Grey 18x18 "Delete" image button with a white 10% hover circle (friend rows, macro rows,
// profile tiles).
static bool deleteButton(const char* id) {
    using namespace ImGui;
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
    bool r = texButton(id, "Delete", ImVec2(18, 18), C(0.35f, 0.36f, 0.38f), C(1, 1, 1), C(1, 1, 1, 0.1f));
    PopStyleVar(1);
    return r;
}

static void beginSideWindow(const char* name, float x, float w, unsigned flags) {
    using namespace ImGui;
    SetNextWindowPos(ImVec2(x, kY + 93), ImGuiCond_Always);
    SetNextWindowSize(ImVec2(w, 409), ImGuiCond_Always);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    PushStyleColor(ImGuiCol_WindowBg, V(0, 0, 0, 0));
    Begin(name, nullptr, wf(flags));
    PopStyleColor(1);
    PopStyleVar(1);
}

static void pushClearButtons() {
    using namespace ImGui;
    PushStyleColor(ImGuiCol_Button, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonHovered, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_ButtonActive, V(0, 0, 0, 0));
}

// Friend / macro row background (402x58): shadow, accent strip (TL|BL), body (TR|BR).
static void rowBackground(ImDrawList* dl, ImVec2 p, ImVec2 q, ImU32 body) {
    dl->AddRectFilled(p, ImVec2(q.x, q.y + 1), IM_COL32(0, 0, 0, 0x19), 4.0f, corners(15));
    dl->AddRectFilled(p, ImVec2(p.x + 30, q.y), C(accent(), accent().w), 5.0f, corners(5));
    dl->AddRectFilled(ImVec2(p.x + 5, p.y), q, body, 4.0f, corners(10));
}

// FUN_1400ac8c0: macro bind names. Mouse codes -100/-99/-98/0x20000/0x10000 are M1..M5;
// other keys use GetKeyNameTextA (extended bit for navigation keys), "error" on failure.
void keyNameMacro(int key, char* out) {   // also used by bridge request 8 (SettingsApi.cpp)
    out[0] = 0;
    if (key != 0) {
        if (key == -100) { strcpy(out, "M1"); return; }
        if (key == -99)  { strcpy(out, "M2"); return; }
        if (key == -98)  { strcpy(out, "M3"); return; }
        if (key == 0x20000) { strcpy(out, "M4"); return; }
        if (key == 0x10000) { strcpy(out, "M5"); return; }
    }
    UINT sc = MapVirtualKeyW((UINT)key, 0);
    switch (key) {
    case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28:
    case 0x2d: case 0x2e: case 0x6f: case 0x90:
        sc |= 0x100; break;
    }
    if (GetKeyNameTextA((LONG)(sc << 16), out, 0x100) == 0) strcpy(out, "error");
}

// ---- Friends (FUN_1400308d0 + list FUN_140030140) ----
void GUI::renderFriendsPage(bool inputs) {
    using namespace ImGui;
    const unsigned flags = inputs ? 0x47 : 0xc2247;
    static char s_addFriend[32];   // DAT_1404fe190 (input limited to 20 bytes)

    beginSideWindow("list", 30, 198, flags);
    pushClearButtons();
    pageTitle("Your Friends", true, V(1, 1, 1));
    Dummy(ImVec2(0, 36));
    if (addRow("Add new friend", "addfriend", s_addFriend, 20) && s_addFriend[0]) {
        Friends::get().add(s_addFriend);
        memset(s_addFriend, 0, sizeof(s_addFriend));
    }
    PopStyleColor(3);
    End();

    beginSideWindow("rightside", 280, 410, flags);
    pushClearButtons();
    Dummy(ImVec2(1, 1));
    std::string remove;
    const std::vector<std::string> names = Friends::get().list();
    for (const std::string& name : names) {
        BeginChild(name.c_str(), ImVec2(402, 58), 0, 0);
        ImVec2 p = GetCursorScreenPos(), q(p.x + 402.0f, p.y + 58.0f);
        bool hov = IsMouseHoveringRect(p, q, true);
        ImU32 body = hov ? C(0.156f, 0.156f, 0.168f) : C(0.121f, 0.121f, 0.133f);
        ImDrawList* dl = GetWindowDrawList();
        rowBackground(dl, p, q, body);
        pushFont(16.0f, true);
        RenderTextClipped(ImVec2(p.x + 22, p.y), q, name.c_str(), nullptr, nullptr, ImVec2(0, 0.5f));
        popFont();
        if (hov) {
            SetCursorPosX(360);
            SetCursorPosY(20);
            char id[300];
            snprintf(id, sizeof(id), "del%s", name.c_str());
            if (deleteButton(id)) remove = name;
        }
        EndChild();
    }
    if (!remove.empty()) Friends::get().remove(remove);
    PopStyleColor(3);
    End();
}

// ---- Macros (FUN_1400ae8c0, list FUN_1400ae7a0, row FUN_1400ad100) ----
// All ImGui ids use the macro's id (+0x00), the label is the item (+0x08).
// Row: name (16 bold); a bind pill ("BIND" orange when unbound, key name grey, "X | Press a
// key" while waiting); Delay / DCDelay icons with their values; a 19-px "Group" handle on the
// right that opens the macro's settings. Returns 1 when bound, 2 when Delete was pressed.
int GUI::macroRow(Macro* m) {
    using namespace ImGui;
    Macros& mc = Macros::get();
    int ret = 0;
    const ImU32 cBody    = C(0.121f, 0.121f, 0.133f);
    ImU32       cHandle  = C(0.184f, 0.184f, 0.2f, 0.5f);
    const ImU32 cPill    = C(0.23f, 0.23f, 0.25f);
    const ImU32 cKeyText = C(0.498f, 0.498f, 0.502f);
    const ImU32 cGrey    = C(0.35f, 0.36f, 0.38f);
    const ImU32 cOrange  = C(0.92f, 0.505f, 0.17f);

    BeginChild(m->id.c_str(), ImVec2(402, 58), 0, 0);
    ImGuiWindow* win = GetCurrentWindow();
    ImVec2 p = GetCursorScreenPos(), q(p.x + 402.0f, p.y + 58.0f);
    ImVec2 h0(q.x - 19.0f, p.y);
    ImRect handle(h0, q);

    char keyBuf[256] = {};
    keyNameMacro(m->key, keyBuf);
    const char* label = m->waitingKey ? "X | Press a key" : (m->key == 0 ? "BIND" : keyBuf);
    pushFont(14.0f);
    ImVec2 lsz = CalcTextSize(label);
    popFont();
    int ix = (int)(h0.x - 75.0f);
    ImVec2 dcPos((float)ix, p.y + 24.0f);
    if (m->doubleClick) ix -= 70;
    ImVec2 delayPos((float)ix, p.y + 24.0f);
    ImVec2 pill(lsz.x + 10.0f, 17.0f);
    ImVec2 b0((delayPos.x - 30.0f) - pill.x, (q.y - 29.0f) - pill.y / 2.0f);
    ImVec2 b1 = b0 + pill + ImVec2(8, 0);
    ImRect bind(b0, b1);

    char idH[300], idB[300];
    snprintf(idH, sizeof(idH), "%ss", m->id.c_str());
    snprintf(idB, sizeof(idB), "%sbind", m->id.c_str());
    ImGuiID gidH = win->GetID(idH), gidB = win->GetID(idB);
    ItemAdd(handle, gidH);
    ItemAdd(bind, gidB);
    bool bindHov = false, bindHeld = false, hHov = false, hHeld = false;
    bool bindPressed = ButtonBehavior(bind, gidB, &bindHov, &bindHeld, ImGuiButtonFlags_PressedOnClick);
    if (bindPressed) {
        if (!m->waitingKey) m->waitingKey = true;
        else { m->waitingKey = false; m->key = 0; }
    }
    bool handlePressed = ButtonBehavior(handle, gidH, &hHov, &hHeld);
    if (hHov) cHandle = C(0.184f, 0.184f, 0.2f, 0.8f);

    ImDrawList* dl = GetWindowDrawList();
    rowBackground(dl, p, q, cBody);
    if (IsMouseHoveringRect(p, q, true)) {
        SameLine(0, -1);
        SetCursorPosX(356);
        SetCursorPosY(21);
        char id[300];
        snprintf(id, sizeof(id), "%sdel", m->id.c_str());
        if (deleteButton(id)) ret = 2;
    }
    pillOutline(dl, b0, b1, m->key == 0 ? cOrange : cPill, 1.0f);
    pushFont(14.0f);
    PushStyleColor(ImGuiCol_Text, m->key == 0 ? cOrange : cKeyText);
    RenderTextClipped(b0 + ImVec2(0, 1), b1, label, nullptr, nullptr, ImVec2(0.5f, 0.5f));
    PopStyleColor(1);
    popFont();

    auto valueIcon = [&](const char* texName, ImVec2 pos, ImVec2 isz, int value) {
        dl->AddImage(tex(texName), pos, pos + isz, ImVec2(0, 0), ImVec2(1, 1), cGrey);
        char t[100];
        snprintf(t, sizeof(t), "%i", value);
        pushFont(16.0f);
        PushStyleColor(ImGuiCol_Text, IM_COL32(0x80, 0x7f, 0x7f, 0xff));
        RenderTextClipped(pos + ImVec2(18, -2), pos + ImVec2(46, 12), t, nullptr, nullptr, ImVec2(0, 0.5f));
        PopStyleColor(1);
        popFont();
    };
    valueIcon("Delay", delayPos, ImVec2(12, 12), m->delay);
    if (m->doubleClick) valueIcon("DCDelay", dcPos, ImVec2(12, 13), m->dcDelay);

    dl->AddRectFilled(h0, q, cHandle, 4.0f, corners(10));
    ImVec2 gs = texSize("Group");
    ImVec2 g0(h0.x + 8.0f, h0.y + 22.0f);
    const bool mine = mc.settingsOpen && mc.selected == m;
    dl->AddImage(tex("Group"), g0, g0 + gs, ImVec2(0, 0), ImVec2(1, 1), mine ? IM_COL32_WHITE : cGrey);
    pushFont(16.0f, true);
    RenderTextClipped(ImVec2(p.x + 22, p.y), q, m->item.c_str(), nullptr, nullptr, ImVec2(0, 0.5f));
    popFont();
    if (mc.settingsOpen && mc.selected && mc.selected != m)
        dl->AddRectFilled(p, q, IM_COL32(0, 0, 0, 0x40), 4.0f, corners(15));
    EndChild();

    if (handlePressed) mc.select(m);

    // Mouse buttons while waiting for a bind (io MouseDownDuration >= 0): M1 -100, M2 -99,
    // M3 -98, X1 0x10000, X2 0x20000. M1 on the bind pill itself is ignored.
    if (!bindPressed && m->waitingKey) {
        const ImGuiIO& io = GetIO();
        static const int kCodes[5] = { -100, -99, -98, 0x10000, 0x20000 };
        int code = 0;
        for (int i = 0; i < 5; ++i)
            if (io.MouseDownDuration[i] >= 0.0f) { code = kCodes[i]; break; }
        if (bindHov && code == -100) code = 0;
        if (code != 0) { m->key = code; m->waitingKey = false; ret = 1; }
    }
    return ret;
}

void GUI::renderMacrosPage(bool inputs) {
    using namespace ImGui;
    Macros& mc = Macros::get();
    unsigned flags = 0x47;
    if (!inputs) flags |= 0xc2200;
    static Anim leftX(-228, 30, 10, true);    // DAT_1404fe338
    static Anim rightX(138, 280, 10, true);   // DAT_1404fe318
    static Anim panelX(547, 805, 10, true);   // DAT_1404fe328
    static char s_addMacro[40];               // DAT_1404fe1c8 (input limited to 0x23 bytes)

    beginSideWindow("list", (float)leftX.get(!mc.settingsOpen), 198, flags);
    pushClearButtons();
    pageTitle("Your Macros", true, V(1, 1, 1));
    Dummy(ImVec2(0, 36));
    if (addRow("Add new macro", "addmacro", s_addMacro, 0x23) && s_addMacro[0]) {
        mc.add(s_addMacro);
        memset(s_addMacro, 0, sizeof(s_addMacro));
    }
    PopStyleColor(3);
    End();

    beginSideWindow("rightside", (float)rightX.get(!mc.settingsOpen), 410, flags);
    pushClearButtons();
    Dummy(ImVec2(1, 1));
    Macro* del = nullptr;
    for (size_t i = 0; i < mc.list().size(); ++i) {
        Macro* m = mc.list()[i].get();
        int r = macroRow(m);
        if (r == 1) mc.dirty = true;
        if (r == 2) del = m;
    }
    if (del) mc.remove(del);
    // FUN_1400ae7a0 tail: when +0x52a is set, FUN_1400acc80(DAT_1404fd408) sends the list as
    // message 105 (0x69), then +0x52a = 0. Only this page draw sends it.
    if (mc.dirty) { Sync::macros(); mc.dirty = false; }
    PopStyleColor(3);
    End();

    if (mc.selected) {
        int x = panelX.get(!mc.settingsOpen);
        char title[256];
        snprintf(title, sizeof(title), "%s Settings", mc.selected->item.c_str());
        int ret = panelBegin((float)x, 94, 260, 381, title, true);
        panelBody(260, 381, title, true);
        Macro* m = mc.selected;
        static const int kMin = 0, kMax = 1000;
        char id[300];
        pushFont(16.0f);
        snprintf(id, sizeof(id), "%sd", m->id.c_str());
        if (sliderWidget("Delay", id, ImGuiDataType_S32, &m->delay, &kMin, &kMax, "%d")) ret = 2;
        snprintf(id, sizeof(id), "%sdc", m->id.c_str());
        if (toggleWidget("Double Click", id, &m->doubleClick, ImVec2(36, 19), -1.0f)) ret = 2;
        if (m->doubleClick) {
            snprintf(id, sizeof(id), "%sdd", m->id.c_str());
            if (sliderWidget("Double Click Delay", id, ImGuiDataType_S32, &m->dcDelay, &kMin, &kMax, "%d")) ret = 2;
        }
        popFont();
        panelEnd();
        if (ret == 1) mc.select(nullptr);
        // FUN_1400ae8c0 tail: ret 2 -> FUN_1400acc80 (message 105) at once, not via +0x52a.
        if (ret == 2) Sync::macros();
    }
}

// ---- Profiles (FUN_1401631d0) ----
// Left (FUN_140162550): "Your Profiles" (scrolls to the top), the add row while the local
// section is in view, "Public profiles" (scrolls to the public section). Right: the local
// grid (FUN_140162320, 3 tiles per row), a "#sep" child, the public search bar + sort combo
// (FUN_140161da0) and the public grid (FUN_140161c20).
// Not reconstructed: public profiles come from the Vape server (list DAT_1404fde68, tiles
// FUN_140160af0 with Download / Copy / downloads count / days since update), so that grid is
// always empty here.
int GUI::profileTile(Profile* p, unsigned flags) {
    using namespace ImGui;
    int ret = 0;
    PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
    BeginChild(p->name.c_str(), ImVec2(163, 162), flags != 0 ? ImGuiChildFlags_Borders : 0, 0);
    ImGuiWindow* win = GetCurrentWindow();
    ImVec2 a = GetCursorScreenPos(), b(a.x + 160.0f, a.y + 160.0f);
    ImRect bb(a, b);
    char id[300];
    snprintf(id, sizeof(id), "id%s", p->name.c_str());
    ImGuiID gid = win->GetID(id);
    SetNextItemAllowOverlap();
    ItemAdd(bb, gid);
    bool hov = false, held = false;
    if (ButtonBehavior(bb, gid, &hov, &held, ImGuiButtonFlags_PressedOnClick)) ret = 1;
    ImU32 body = hov ? C(0.156f, 0.156f, 0.168f) : C(0.121f, 0.121f, 0.133f);
    ImDrawList* dl = GetWindowDrawList();
    dl->AddRectFilled(ImVec2(a.x - 1, a.y + 3), ImVec2(b.x + 1, b.y + 2.5f), IM_COL32(0, 0, 0, 0x14), 4.0f, corners(15));
    dl->AddRectFilled(a, b, body, 4.0f, corners(15));
    if (Profiles::get().current() == p) {
        ImVec2 cmax(b.x - 16.0f, b.y - 16.0f);
        dl->AddImage(tex("Check"), cmax - ImVec2(12, 9), cmax, ImVec2(0, 0), ImVec2(1, 1), C(accent(), accent().w));
    }
    pushFont(16.0f, true);
    RenderTextWrapped(ImVec2(a.x + 18, a.y + 20), p->name.c_str(), nullptr, 110.0f);
    popFont();

    SetCursorPosX(131);
    SetCursorPosY(12);
    snprintf(id, sizeof(id), "del%s", p->name.c_str());
    if (deleteButton(id)) ret = 2;

    SetCursorPosY(128);
    SetCursorPosX(12);
    const bool pub = p->isPublic;
    snprintf(id, sizeof(id), "pub%s", p->name.c_str());
    pushFont(14.0f);
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(2, 0));
    PushStyleColor(ImGuiCol_Text, pub ? V(1, 1, 1) : V(0.49f, 0.49f, 0.5f));
    ImU32 tint = pub ? C(accent(), accent().w) : C(0.35f, 0.36f, 0.38f);
    if (labeledImageButton(id, "Globe", pub ? "Public" : "Private", ImVec2(16, 16), ImVec2(0, 16), 2.0f, 0, tint))
        ret = 3;
    PopStyleColor(1);
    PopStyleVar(1);
    popFont();
    EndChild();
    PopStyleVar(1);
    return ret;
}

void GUI::renderProfilesPage(bool inputs) {
    using namespace ImGui;
    Profiles& pm = Profiles::get();
    const unsigned flags = inputs ? 0x47 : 0xc2247;   // DAT_1404fe0d8
    static char s_addProfile[32];                     // DAT_1404fe228 (input limited to 20)
    static char s_search[64];                         // DAT_1404fe0e0
    static int  s_sort = 0;                           // DAT_1404fe144: Downloads / Last Updated

    // ---- left (FUN_140162550) ----
    beginSideWindow("list", 30, 198, flags);
    pushClearButtons();
    if (pageTitle("Your Profiles", !m_profPublicView, m_profPublicView ? V(0.49f, 0.49f, 0.5f) : V(1, 1, 1)))
        m_profScrollTop = true;
    Dummy(ImVec2(0, 36));
    if (!m_profPublicView) {
        // The binary adds the profile even with an empty name; we skip that (it would be a
        // file with no name).
        if (addRow("Add new profile", "addprofile", s_addProfile, 20) && s_addProfile[0]) {
            pm.add(s_addProfile);
            memset(s_addProfile, 0, sizeof(s_addProfile));
        }
    }
    if (pageTitle("Public profiles", m_profPublicView, m_profPublicView ? V(1, 1, 1) : V(0.49f, 0.49f, 0.5f)))
        m_profScrollPublic = true;
    PopStyleColor(3);
    End();

    // ---- right ----
    beginSideWindow("rightside", 280, 505, flags);
    pushClearButtons();
    if (m_profScrollTop) { SetScrollY(0); m_profScrollTop = false; }

    // FUN_140162320 — local profiles
    Dummy(ImVec2(1, 2));
    PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3, 4));
    Profile* load = nullptr; Profile* del = nullptr; Profile* pub = nullptr;
    int n = 0;
    for (auto& up : pm.list()) {
        int r = profileTile(up.get(), flags);
        if (r == 1) load = up.get();
        if (r == 2) del = up.get();
        if (r == 3) pub = up.get();
        SameLine(0, -1);
        if (++n % 3 == 0) NewLine();
    }
    PopStyleVar(1);
    if (del) pm.remove(del);
    else if (load) pm.select(load);
    if (pub && pub != del) pm.setPublic(pub, !pub->isPublic);

    m_profPublicView = GetCursorPosY() < GetScrollY();
    NewLine();
    BeginChild("#sep", ImVec2(0, 10), flags != 0 ? ImGuiChildFlags_Borders : 0, 0);
    Dummy(ImVec2(0, 2));
    PushStyleColor(ImGuiCol_Separator, V(0.121f, 0.121f, 0.133f));
    Separator();
    PopStyleColor(1);
    Dummy(ImVec2(0, 2));
    EndChild();

    // FUN_140161da0 — public search bar and sort combo
    const ImU32 grey = C(0.35f, 0.36f, 0.38f);
    pushFont(14.0f);
    PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(32, 7));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(32, 0));
    PushStyleColor(ImGuiCol_FrameBg, V(0.121f, 0.121f, 0.133f));
    PushStyleColor(ImGuiCol_Text, m_profSearchActive ? IM_COL32_WHITE : grey);
    // FUN_14008ea10("Search profiles", "sp", (270,28), DAT_1404fe0e0, 0x40,
    //   EnterReturnsTrue|CallbackAlways (0x120), FUN_140161d80, null) -> custom body FUN_14009da20.
    // The body (decoded parts): id = GetID("sp"); the clear button (GetID("spcl"), bb =
    // (frame.Max.x - 26, frame.Min.y + 5) + (18,18), ButtonBehavior flags 1) is ItemAdded before
    // the frame; the placeholder is drawn at frame.Min + (ItemInnerSpacing.x, FramePadding.y)
    // only while inactive and empty; the label is never drawn beside the frame; item width =
    // frame + ItemInnerSpacing.x (FUN_14009da20, same core as FUN_140095e00) -> the
    // ReconVapeLabel flag. Stock InputTextEx stands in for the rest of the body.
    ImGuiWindow* spWin = GetCurrentWindow();
    const ImRect spFrame(spWin->DC.CursorPos, spWin->DC.CursorPos + ImVec2(270, 28));
    const ImGuiID clId = spWin->GetID("spcl");
    const ImRect clBB(ImVec2(spFrame.Max.x - 26, spFrame.Min.y + 5), ImVec2(spFrame.Max.x - 26, spFrame.Min.y + 5) + ImVec2(18, 18));
    bool clHov = false, clHeld = false, clPressed = false;
    if (ItemAdd(clBB, clId))
        clPressed = ButtonBehavior(clBB, clId, &clHov, &clHeld, 0);   // 1.77 flag 1 (Repeat): no effect on a clear
    // FUN_140161d80 -> FUN_14015fd30, returns 0: copy the buffer into the ImGuiTextFilter at
    // DAT_1404fdd50 and Build(); clear the filtered vector DAT_1404fde68; push every public
    // profile (list DAT_1404fdfc8 + 0x20) whose name passes the filter or whose +0x100 string
    // equals the filter text; std::sort with FUN_140163740. Public profiles come from the
    // server, which the recon does not reconstruct, so only the filter part has data here.
    struct SearchCb {
        static int cb(ImGuiInputTextCallbackData* d) {
            static ImGuiTextFilter s_filter;                 // DAT_1404fdd50
            ImStrncpy(s_filter.InputBuf, d->Buf, IM_ARRAYSIZE(s_filter.InputBuf));
            s_filter.Build();
            return 0;
        }
    };
    InputTextEx("Search profiles", "sp", s_search, sizeof(s_search), ImVec2(270, 28),
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways
                | ImGuiInputTextFlags_ReconVapeLabel, &SearchCb::cb);
    {
        const bool spActive = IsItemActive();
        ImDrawList* dl = spWin->DrawList;
        dl->AddImage(tex("Magnify"), spFrame.Min + ImVec2(12, 8), spFrame.Min + ImVec2(12, 8) + ImVec2(12, 12),
                     ImVec2(0, 0), ImVec2(1, 1), spActive ? IM_COL32_WHITE : grey);
        if (s_search[0]) {
            if (clHov)
                dl->AddCircleFilled(clBB.GetCenter(), clBB.GetWidth() / 2.0f, C(1, 1, 1, 0.1f), 30);
            dl->AddImage(tex("Delete"), clBB.Min, clBB.Max, ImVec2(0, 0), ImVec2(1, 1), clHov ? IM_COL32_WHITE : grey);
        }
        if (clPressed) memset(s_search, 0, sizeof(s_search));
    }
    if (m_profScrollPublic) { SetScrollHereY(0); m_profScrollPublic = false; }
    m_profSearchActive = IsItemActive();
    PopStyleColor(2);
    PopStyleVar(3);
    popFont();

    // FUN_14015fd10 = GetContentRegionAvail().x: FUN_1400574d0 = FUN_140057440
    // (GetContentRegionMaxAbs: ContentRegionRect.Max +0x270, WorkRect.Max.x +0x250 with
    // columns) minus DC.CursorPos (+0xd0). Read before the SameLine.
    {
        const float avail = GetContentRegionAvail().x;
        SameLine(avail - 170.0f, -1.0f);
    }
    static const char* kSort[2] = { "Downloads", "Last Updated" };
    char preview[256];
    snprintf(preview, sizeof(preview), "%s: %s", "Sort by", kSort[s_sort]);
    PushStyleColor(ImGuiCol_FrameBg, V(0, 0, 0, 0));
    PushStyleColor(ImGuiCol_FrameBgHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_HeaderHovered, V(0.71f, 0.8f, 0.8f, 0.12f));
    PushStyleColor(ImGuiCol_PopupBg, V(0.15f, 0.15f, 0.16f));
    PushStyleColor(ImGuiCol_Header, V(0.23f, 0.23f, 0.25f));
    PushStyleColor(ImGuiCol_Border, V(0.23f, 0.23f, 0.25f, 0.0f));
    PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    PushStyleVar(ImGuiStyleVar_PopupRounding, 3.0f);
    PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 8));
    PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(8, 8));
    pushFont(14.0f);
    PushItemWidth(155.0f);
    // FUN_140088900("nig", "nig2", preview, 0x21, arrowMode 1, CalcItemWidth() = 155); items
    // FUN_1400a1e60(kSort[i], false, 0, (60,0) (unused), i / (2 - 1)).
    if (vapeCombo("nig", "nig2", preview, ImGuiComboFlags_PopupAlignLeft | ImGuiComboFlags_NoArrowButton,
                  true, CalcItemWidth())) {
        const int n = 2;
        for (int i = 0; i < n; ++i)
            if (vapeSelectable(kSort[i], false, 0, ImVec2(60, 0), (float)i / ((float)n - 1.0f))) s_sort = i;   // + refresh (server)
        vapeEndCombo();
    }
    PopItemWidth();   // DEVIATION: FUN_140161da0 never pops its PushItemWidth(155); kept balanced for 1.93's stack checks
    popFont();
    PopStyleVar(6);
    PopStyleColor(6);

    // FUN_140161c20 — public profiles (server data; empty here)
    PopStyleColor(3);
    End();
}

// Text GUI (External mode), reconstructed from FUN_140152560.
// Coordinates are overlay-client pixels. The list is draggable even though the overlay
// is click-through: the binary polls the left button and cursor position directly.
void GUI::renderHUD() {
    ImGuiIO& io = ImGui::GetIO();

    int x = (int)m_textGuiX;
    int y = (int)m_textGuiY;
    const int oldX = x, oldY = y;
    if (m_hudBottom < 0) m_hudBottom = y;          // static init on first call

    // Binary: GetKeyState(VK_LBUTTON). GetKeyState only reflects input delivered to this
    // thread, so GetAsyncKeyState is used to observe clicks made inside the game.
    if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        m_hudHeld = false;
        m_hudGrabbed = false;
    } else {
        POINT pt;
        if (GetCursorPos(&pt) && ScreenToClient(m_overlay, &pt)) {
            bool inside = x < pt.x && y < pt.y && pt.y < m_hudBottom && pt.x < x + m_hudWidth;
            if (inside || m_hudGrabbed) {
                if (!m_hudHeld) {
                    m_hudGrabDX = pt.x - x;
                    m_hudGrabDY = pt.y - y;
                    m_hudGrabbed = true;
                }
                m_hudHeld = true;
                // 40%-alpha black backdrop around the list while dragging: glColor4d(0, 0, 0,
                // 0.4), glDisable(GL_TEXTURE_2D), one GL_QUADS, drawn immediately (before the
                // text, in the overlay's top-down feed coordinates).
                glColor4d(0.0, 0.0, 0.0, 0.4);
                glDisable(GL_TEXTURE_2D);
                glBegin(GL_QUADS);
                glVertex2d((double)(x - 2), (double)(y - 2));
                glVertex2d((double)(x + 2 + m_hudWidth), (double)(y - 2));
                glVertex2d((double)(x + 2 + m_hudWidth), (double)(m_hudBottom + 2));
                glVertex2d((double)(x - 2), (double)(m_hudBottom + 2));
                glEnd();
                x = pt.x - m_hudGrabDX;
                y = pt.y - m_hudGrabDY;
                // FUN_140152560: +0x24 = 1, so Internal mode re-sends 1003 with the new spot.
                // (Fixed 2026-12-05: was missing; 1003 went out only once per session.)
                if (TextGuiFeed* f = OverlayFeeds::textGui()) f->dirty = true;
            }
        }
    }

    // Clamp by reverting one pixel back toward the previous position. The binary's
    // height is overlay height + 30, so "height - 30" is the overlay's bottom edge.
    const int screenW = (int)io.DisplaySize.x;
    const int screenH = (int)io.DisplaySize.y;
    if (screenH < m_hudBottom)     { y = oldY - 1; m_hudHeld = m_hudGrabbed = false; }
    if (y < 0)                     { y = oldY + 1; m_hudHeld = m_hudGrabbed = false; }
    if (x < 0)                     { x = oldX + 1; m_hudHeld = m_hudGrabbed = false; }
    if (screenW < x + m_hudWidth)  { x = oldX - 1; m_hudHeld = m_hudGrabbed = false; }
    m_textGuiX = (float)x;
    m_textGuiY = (float)y;
    if (TextGuiFeed* f = OverlayFeeds::textGui()) { f->x = x; f->y = y; }   // same object +0x18/+0x1c

    // One line per listed registry entry, 18 px apart. FUN_140152560 walks the whole registry
    // (FUN_14000ac10: the features first, then the modules) and lists every entry with +0x216
    // (enabled) set and +0x11 clear. +0x11 is set only by the ctors of Sync settings (0,
    // FUN_1401814f0), Hide (-2, FUN_140173f90), In-Game GUI (-8) and Self Destruct (-9,
    // FUN_14017dad0) -- the features that can be enabled are thereby all kept off the list.
    // Text colour = the entry's +0xc, written by the registrar FUN_1400b9780 (ModuleManager::init,
    // TTD 2026-12-03), read as ARGB by FUN_14002ceb0. With Chroma, the hue steps -10 deg per line
    // from a base hue that advances 1 deg per frame, and the colour is packed
    // r | g<<8 | b<<16 | 0xff000000 (0x140152913) -- read back as ARGB, so red and blue swap.
    auto flag11 = [](int id) { return id == 0 || id == -2 || id == -8 || id == -9; };
    int lineY = y;
    float hue = m_hudHue;
    auto& feats = ModuleManager::get().getFeatures();
    auto& mods  = ModuleManager::get().getModules();
    for (auto* list : { &feats, &mods }) for (auto& mod : *list) {
        if (!mod->isEnabled() || flag11(mod->getId())) continue;
        unsigned col = mod->regColor;
        if (m_chromaTextGui) {
            hue -= 10.0f;
            if (hue <= 0.0f) hue = 360.0f;
            float r, g, b;
            ImGui::ColorConvertHSVtoRGB(hue / 360.0f, 1.0f, 1.0f, r, g, b);
            col = (unsigned)(int)(r * 255.0f) | ((unsigned)(int)(g * 255.0f) << 8)
                | ((unsigned)(int)(b * 255.0f) << 16) | 0xff000000u;
        }
        // FUN_14002d010(name, x, y, colour, size 0x14): shadow pass at (x+1, y+1) in 0xcc000000,
        // then the text; its result (the width) feeds the drag box width.
        const int w = OverlayFont::drawTextShadow(mod->getName().c_str(), x, lineY, col, 0x14);
        if (m_hudWidth < w) m_hudWidth = w;          // never shrinks, as in the binary
        lineY += 18;
    }
    m_hudBottom = lineY;

    m_hudHue += 1.0f;
    if (m_hudHue >= 360.0f) m_hudHue = 0.0f;
}

// The Options-page binds (In-Game GUI -8, Hide -2, Self Destruct -9) are registry entries:
// their keys go through the keyboard / mouse hooks' registry walk (FUN_1400aa0b0 /
// FUN_1400bb1e0) like module binds, and act in the entry's toggle (ModuleManager.cpp
// HideEntry / SelfDestructEntry, FUN_1401740d0 gate). Nothing is left for this hook.
void GUI::onKey(int) {}

static Module* feat(int id) { return ModuleManager::get().featureById(id); }
int  GUI::getBindGuiKey()   const { return feat(-8)->getKey(); }
int  GUI::getBindHideKey()  const { return feat(-2)->getKey(); }
int  GUI::getBindCloseKey() const { return feat(-9)->getKey(); }
void GUI::setBindGuiKey(int v)    { feat(-8)->setKey(v); }
void GUI::setBindHideKey(int v)   { feat(-2)->setKey(v); }
void GUI::setBindCloseKey(int v)  { feat(-9)->setKey(v); }

void GUI::shutdown() {
    HDC   ovDC = wglGetCurrentDC();
    HGLRC ovRC = wglGetCurrentContext();

    if (m_guiCtx) {
        wglMakeCurrent(m_guiDC, m_guiRC);
        ImGui::SetCurrentContext(m_guiCtx);
        Textures::get().release();
        ImGui_ImplOpenGL2_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(m_guiCtx);
        m_guiCtx = nullptr;
    }
    if (m_overlayCtx) {
        if (ovRC) wglMakeCurrent(ovDC, ovRC);
        ImGui::SetCurrentContext(m_overlayCtx);
        ImGui_ImplOpenGL2_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(m_overlayCtx);
        m_overlayCtx = nullptr;
    }
    wglMakeCurrent(nullptr, nullptr);
    if (m_guiRC)   { wglDeleteContext(m_guiRC); m_guiRC = nullptr; }
    if (m_guiDC)   { ReleaseDC(m_guiHwnd, m_guiDC); m_guiDC = nullptr; }
    if (m_guiHwnd) { DestroyWindow(m_guiHwnd); m_guiHwnd = nullptr; }
}
