#pragma once
#include <windows.h>
#include <string>
#include <vector>

// Reconstructed from FUN_140031660 and helpers (see GameFinder.cpp).
class GameFinder {
public:
    static GameFinder& get();

    // FUN_140031660: appends the PID of every running Minecraft candidate to `out`
    // (the caller clears it first, FUN_140029cc0). The picker FUN_140194190 calls it every
    // 2000 ms into its own static vector DAT_1404fe6f8.
    static void scan(std::vector<DWORD>& out);
    // Attaches to the PID chosen in the picker (DAT_1404fd404). UNSURE: the attach code is
    // virtualized; the recon opens the process and takes the window FUN_140031360 returns.
    bool select(DWORD pid);
    // FUN_1400313d0: first VISIBLE top-level window of the PID with a non-empty title whose
    // class is not "ConsoleWindowClass" (picker button title, FUN_140193e60).
    static HWND mainWindowOfPid(DWORD pid);

    // FUN_1400aaa50: scan into a local vector; 0 when no candidate, the PID when exactly one,
    // -1 when several. Called once by the startup flow before the picker (TTD 2026-12-03).
    static int autoPick();

    // Recon helper (former stand-in): scan, then attach to the first candidate.
    bool find();
    bool isFound() const { return m_hwnd != nullptr && m_pid != 0; }

    HWND getHwnd() const { return m_hwnd; }
    DWORD getPid() const { return m_pid; }
    HANDLE getProcess() const { return m_process; }
    const std::vector<DWORD>& getCandidates() const { return m_candidates; }

    // Returns true once Minecraft window is found and valid
    bool waitForGame(int timeoutMs = 0);

private:
    GameFinder() = default;

    static bool  isJavaProcessName(const wchar_t* exeName);   // FUN_1400315e0
    static char* readCommandLine(DWORD pid);                  // FUN_140025ac0
    static HWND  findWindowOfPid(DWORD pid);                  // FUN_140031360
    static BOOL CALLBACK enumWindowsCallback(HWND hwnd, LPARAM lParam); // FUN_1400312a0
    static BOOL CALLBACK enumMainWindowCallback(HWND hwnd, LPARAM lParam); // FUN_140031470

    std::vector<DWORD> m_candidates;
    HWND m_hwnd = nullptr;
    DWORD m_pid = 0;
    HANDLE m_process = nullptr;
    std::wstring m_windowTitle;
};
