#include "Renderer.h"
#include "OverlayFeeds.h"
#include "OverlayFont.h"
#include "../gui/GUI.h"
#include "../core/MainSession.h"
#include <dwmapi.h>
#include <cstdio>

static const wchar_t* OVERLAY_CLASS = L"VapeLiteOverlay";

// FUN_140027120: the overlay covers the game's window rect inset by 10 px on the
// left/right/bottom and 30 px at the top (a fixed estimate of the client area).
static RECT overlayRectFor(HWND game) {
    RECT r = {};
    GetWindowRect(game, &r);
    RECT o;
    o.left   = r.left + 10;
    o.top    = r.top + 30;
    o.right  = r.right - 10;
    o.bottom = r.bottom - 10;
    return o;
}

Renderer& Renderer::get() {
    static Renderer instance;
    return instance;
}

bool Renderer::init(HWND targetWindow) {
    m_targetHwnd = targetWindow;
    if (!createOverlayWindow(targetWindow)) return false;
    if (!setupOpenGL()) return false;

    // GL blend for transparency
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    // FUN_140027430: FUN_14002cd90(100, 100) once the overlay's GL context is current; the real
    // size follows on the first refit (FUN_140027120 -> FUN_14002cdf0).
    OverlayFont::init(100, 100);

    m_running = true;
    return true;
}

bool Renderer::createOverlayWindow(HWND target) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = wndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = OVERLAY_CLASS;
    RegisterClassExW(&wc);

    RECT rc = overlayRectFor(target);
    m_width  = rc.right  - rc.left;
    m_height = rc.bottom - rc.top;
    m_lastGameRect = {};

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    m_overlayHwnd = CreateWindowExW(exStyle, OVERLAY_CLASS, L"VAPE LITE",
                                     WS_POPUP, rc.left, rc.top,
                                     m_width, m_height,
                                     nullptr, nullptr, hInst, nullptr);
    if (!m_overlayHwnd) return false;

    // A WS_EX_LAYERED window is NOT composited at all until one of
    // SetLayeredWindowAttributes / UpdateLayeredWindow has been called, so this call is
    // mandatory — without it the overlay exists, reports WS_VISIBLE, and draws nothing.
    // Alpha 255 is an identity multiplier, so DWM per-pixel alpha below still governs
    // actual transparency; it does NOT force the window uniformly opaque.
    SetLayeredWindowAttributes(m_overlayHwnd, 0, 255, LWA_ALPHA);

    // DWM per-pixel alpha: extend the DWM frame over the entire client area so that
    // OpenGL's alpha channel drives transparency.
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(m_overlayHwnd, &margins);

    ShowWindow(m_overlayHwnd, SW_SHOW);
    UpdateWindow(m_overlayHwnd);

    return true;
}

bool Renderer::setupOpenGL() {
    m_hdc = GetDC(m_overlayHwnd);

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize      = sizeof(pfd);
    pfd.nVersion   = 1;
    // PFD_SUPPORT_COMPOSITION is required for the GL alpha channel to composite under DWM.
    pfd.dwFlags    = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER
                   | PFD_SUPPORT_COMPOSITION;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int fmt = ChoosePixelFormat(m_hdc, &pfd);
    if (!fmt || !SetPixelFormat(m_hdc, fmt, &pfd)) return false;

    m_hglrc = wglCreateContext(m_hdc);
    if (!m_hglrc) return false;
    wglMakeCurrent(m_hdc, m_hglrc);
    return true;
}

// FUN_140027120 (called every 100 ms): keep the overlay topmost while the game has focus
// and re-fit it whenever the game window moves or resizes.
void Renderer::updateGeometry() {
    // Returns 0 (feeds skipped) without the main connection (FUN_140026f40), with an invalid
    // game window, or when FUN_140026fe0 is false. (Fixed 2026-12-05: the result used to be
    // discarded, so feeds and the External Text GUI kept drawing over other apps.)
    m_feedsOn = false;
    if (!MainSession::established()) return;
    if (!m_overlayHwnd || !IsWindow(m_targetHwnd)) return;
    // FUN_140026fe0: show/hide the overlay when feed activity changes; the rest of
    // FUN_140027120 runs only while a feed is active and the game or the ClickGUI is in front.
    if (!feedVisibility()) return;

    if (GetForegroundWindow() == m_targetHwnd)
        SetWindowPos(m_overlayHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    RECT r = {};
    GetWindowRect(m_targetHwnd, &r);
    RECT cur = {};
    GetWindowRect(m_overlayHwnd, &cur);
    // feed +8 = local_20.bottom - (local_20.top + 0x23): the game rect, with bottom -= 10 only
    // on a tick that refits the overlay (0x140027264). (Fixed 2026-12-05: was overlay h - 5.)
    int feedH = r.bottom - (r.top + 0x23);
    if (!EqualRect(&r, &m_lastGameRect) || cur.top != r.top + 30) {
        feedH -= 10;
        RECT o = overlayRectFor(m_targetHwnd);
        m_width  = o.right - o.left;
        m_height = o.bottom - o.top;
        // FUN_14002cdf0(W, H): the binary passes its viewport height (overlay + 30); the recon's
        // viewport is the overlay itself (OverlayFont::drawText).
        OverlayFont::setSize(m_width, m_height);
        SetWindowPos(m_overlayHwnd, nullptr, o.left, o.top, m_width, m_height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateWindow(m_overlayHwnd);
    }
    m_lastGameRect = r;
    OverlayFeeds::setHeight(feedH);
    m_feedsOn = true;
}

// FUN_140026fe0: inFront = foreground is the game (DAT_1404fcf18) or the ClickGUI window
// (FUN_14019a440). active = any overlay feed's vtable+8 (isActive) -- every feed is asked, no
// early exit. On a change of `active` against DAT_1404fe188 (starts 0): ShowWindow(overlay,
// active ? SW_SHOW : SW_HIDE) + UpdateWindow. Returns active && inFront.
bool Renderer::feedVisibility() {
    const bool inFront = GetForegroundWindow() == m_targetHwnd ||
                         GetForegroundWindow() == GUI::get().getWindow();
    const bool active = OverlayFeeds::anyActive();
    static bool s_last = false;                                  // DAT_1404fe188
    if (active != s_last) {
        ShowWindow(m_overlayHwnd, active ? SW_SHOW : SW_HIDE);
        UpdateWindow(m_overlayHwnd);
    }
    s_last = active;
    return active && inFront;
}

void Renderer::setTarget(HWND target) { m_targetHwnd = target; }

void Renderer::beginFrame() {
    wglMakeCurrent(m_hdc, m_hglrc);
    glViewport(0, 0, m_width, m_height);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void Renderer::endFrame() {
    SwapBuffers(m_hdc);
}

void Renderer::setVisible(bool visible) {
    ShowWindow(m_overlayHwnd, visible ? SW_SHOW : SW_HIDE);
}

bool Renderer::isVisible() const {
    return IsWindowVisible(m_overlayHwnd);
}

void Renderer::shutdown() {
    m_running = false;
    if (m_hglrc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(m_hglrc);
        m_hglrc = nullptr;
    }
    if (m_hdc) {
        ReleaseDC(m_overlayHwnd, m_hdc);
        m_hdc = nullptr;
    }
    if (m_overlayHwnd) {
        DestroyWindow(m_overlayHwnd);
        m_overlayHwnd = nullptr;
    }
}

LRESULT CALLBACK Renderer::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // The overlay is click-through and takes no ImGui input (the Text GUI polls the
    // mouse itself), so messages are not forwarded to any ImGui context.
    if (msg == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(hwnd, msg, wp, lp);
}
