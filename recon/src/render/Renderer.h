#pragma once
#include <windows.h>
#include <GL/gl.h>
#include <dwmapi.h>
#include <functional>

class Renderer {
public:
    static Renderer& get();

    bool init(HWND targetWindow);
    void shutdown();

    bool isRunning() const { return m_running; }

    void beginFrame();
    void endFrame();
    void updateGeometry();          // FUN_140027120 (result kept in feedsOn)
    // FUN_140027430 local_90: the last FUN_140027120 result (starts 1); the feed loop runs
    // only while it is set.
    bool feedsOn() const { return m_feedsOn; }
    void setFeedsOn(bool on) { m_feedsOn = on; }
    bool feedVisibility();          // FUN_140026fe0
    void setTarget(HWND target);

    void setVisible(bool visible);
    bool isVisible() const;

    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }

    HWND getOverlayHwnd() const { return m_overlayHwnd; }

private:
    Renderer() = default;

    bool createOverlayWindow(HWND target);
    bool setupOpenGL();
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);

    bool m_feedsOn = true;
    HWND m_overlayHwnd = nullptr;
    HWND m_targetHwnd  = nullptr;
    HDC  m_hdc         = nullptr;
    HGLRC m_hglrc      = nullptr;

    RECT m_lastGameRect = {};
    int  m_width  = 800;
    int  m_height = 600;
    bool m_running = false;
};
