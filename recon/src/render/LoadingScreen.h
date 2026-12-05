#pragma once
#include <windows.h>
#include <atomic>
#include <mutex>
#include <string>

// Startup state of the original (no window of its own). The startup screens are drawn by
// GUI::renderStartup (FUN_1401945b0) inside the ClickGUI window, which the original creates
// at launch (FUN_1401991f0) and which shows them while the startup flag below is set
// (0x14019a2ad: FUN_1400ab520() ? FUN_1401945b0() : FUN_140198090()).
// This replaces the former GDI stand-in window (290x240 "VapeLiteLoader"), which did not
// exist in the original: 290 / 240 are cursor positions of the picker (FUN_140194190).
class LoadingScreen {
public:
    static LoadingScreen& get();

    // Stage values of DAT_1404fd400 (FUN_1400ab530 / FUN_1400ab540), as dispatched by
    // FUN_1401945b0: -98 login, -97 / -96 Minecraft picker, -99 update, otherwise 0..10
    // loading stages (11 dots, "Stage %i/%i" with 0xb).
    enum : int { kLogin = -98, kPicker = -97, kPicker2 = -96, kUpdate = -99, kStages = 11 };

    // DAT_1404ce548 (FUN_1400ab520): starts 1 (.data). Its only writer is virtualized.
    bool active() const { return m_active.load(); }
    void finish() { m_active.store(false); }

    int  stage() const { return m_stage.load(); }            // FUN_1400ab530
    void setStage(int s) { m_stage.store(s); }               // FUN_1400ab540

    // FUN_1400ab580: copies the text into the 0x400 buffer DAT_1404fd000 and sets the error
    // flag DAT_1404fceec; FUN_1400ab570 / FUN_1400ab5e0 read them.
    void setError(const char* text);
    bool hasError() const { return m_error.load(); }
    std::string error() const;

    // DAT_1404fcdc9 (FUN_1400ab6d0 getter, FUN_1400ab670 setter: on a change it sleeps 2000 ms).
    bool nonForge() const { return m_nonForge.load(); }
    void setNonForge(bool v);

    // DAT_1404fd404: the PID chosen in the picker (FUN_1400ab7e0 setter, FUN_1400ab740 getter).
    // The watcher at 0x1400aa55a waits while it is 0.
    DWORD selectedPid() const { return m_pid.load(); }
    void  selectPid(DWORD pid) { m_pid.store(pid); }

private:
    LoadingScreen() = default;

    std::atomic<bool>  m_active{ true };
    std::atomic<int>   m_stage{ 0 };
    std::atomic<bool>  m_error{ false };
    std::atomic<bool>  m_nonForge{ false };
    std::atomic<DWORD> m_pid{ 0 };
    mutable std::mutex m_lock;
    char               m_errorText[0x400] = {};
};
