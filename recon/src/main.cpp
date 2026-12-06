#include <windows.h>
#include <shellapi.h>
#include <GL/gl.h>
#include <dwmapi.h>
#include <cstdio>
#include <string>
#include <thread>
#include <ctime>
#include <string>
#include <atomic>
#include <chrono>

#include "core/ModuleManager.h"
#include "core/GameFinder.h"
#include "core/Config.h"
#include "core/Profiles.h"
#include "core/Sync.h"
#include "core/MainSession.h"
#include "core/TestLoader.h"
#include <thread>
#include "auth/Auth.h"
#include "render/Renderer.h"
#include "render/LoadingScreen.h"
#include "render/Timer.h"
#include "render/OverlayFeeds.h"
#include "network/HttpClient.h"
#include "network/UpdateChecker.h"
#include "gui/GUI.h"

// NOT RECONSTRUCTED (out of scope by decision, 2026-12-03):
//   vape.gg DNS wipe and process scan/kill -- 0x14016aba0, 0x1400b0280, 0x1400b00f0, 0x14016a740,
//     0x1401699a0, 0x1400aa570.
//   HWID / username collection -- 0x140156e70 and helpers.
//   Login form + network auth (FUN_1401945b0 stage -98 / FUN_140192d30); auth/ is a stand-in.
//   (The startup screens themselves -- logo, picker FUN_140194190, stage dots -- are
//   translated: GUI::renderStartup, state in render/LoadingScreen.)
//   Cloud sync, profile server messages, public profiles, update checker, loader relay
//     (network/UpdateChecker is a stand-in, not a translation).

// FUN_1400ab7f0 (same API sequence; "Failed to adjust token privileges").
static void acquireDebugPrivilege() {
    HANDLE hToken = nullptr;
    TOKEN_PRIVILEGES tp = {};
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &tp.Privileges[0].Luid))
        if (!AdjustTokenPrivileges(hToken, FALSE, &tp, 0, nullptr, nullptr))
            fprintf(stderr, "Failed to adjust token privileges\n");
    CloseHandle(hToken);
}

// FUN_1400bb610, installed by FUN_1400bb630 with SetUnhandledExceptionFilter: sets
// DAT_1404fceee (the mouse-hook loop FUN_1400bb4e0 then leaves) and returns -1
// (EXCEPTION_CONTINUE_EXECUTION).
static std::atomic<bool> s_mouseStop{ false };   // DAT_1404fceee
static LONG WINAPI unhandledFilter(EXCEPTION_POINTERS*) {
    s_mouseStop = true;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// One frame of the ClickGUI window plus a message pump, used while this thread waits during
// startup. In the original the window has its own thread (FUN_1401991f0 window loop at
// 0x14019a249: glfwPollEvents, 5-ms frame timer FUN_140183530(.., 5) else Sleep(1), header
// FUN_1401983a0, startup screen FUN_1401945b0 while DAT_1404ce548 is set, swap); the recon
// drives the same window from this thread. Returns false when the app should exit
// (WM_QUIT, or the exit flag DAT_1404fcdcf from the header close button / WM_CLOSE).
static bool startupFrame() {
    static Timer frameTick;
    if (frameTick.elapsed(5)) {
        frameTick.reset();
        GUI::get().renderWindow();
    } else {
        Sleep(1);
    }
    MSG msg = {};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return !ModuleManager::get().exitRequested;
}

// Thread: shows the ClickGUI window with the startup screens, lets the user pick the game,
// runs auth, then drives the overlay render loop.
static DWORD WINAPI renderThread(LPVOID) {
    LoadingScreen& ls = LoadingScreen::get();

    // FUN_1401991f0: the ClickGUI window exists from launch; the startup screens
    // (FUN_1401945b0) are drawn inside it under the header while DAT_1404ce548 is set.
    TestLoader::stage("gui window");
    if (!GUI::get().initWindow()) return 1;

    // Phase 1: game selection. FUN_1400aaa50 runs once first (TTD trace 2026-12-03, one call
    // at 0x1400aaa87): with exactly one Minecraft the VM stores its PID straight into
    // DAT_1404fd404 (0x1405aeacb) and sets stage 2 -- the picker FUN_140194190 is never drawn.
    // Otherwise the picker (stage -97) waits until an entry was clicked (DAT_1404fd404 != 0,
    // 0x1400aa55a). UNSURE: the VM's handling of 0 / -1 is not in the trace (single candidate);
    // both go to the picker here, whose empty state is the "no Minecraft" screen.
    // UNSURE: the writer of stage -97 / -96 is virtualized; -97 is used here.
    GameFinder& gf = GameFinder::get();
    TestLoader::stage("picker");
    // TTD 2026-12-03: stage 1 is the first stage write, before the window-ready wait and the scan.
    ls.setStage(1);
    const int autoPid = GameFinder::autoPick();
    if (autoPid > 0 && gf.select(static_cast<DWORD>(autoPid))) {
        // stage 2 follows below (auth)
    } else {
    ls.setStage(LoadingScreen::kPicker);
    for (;;) {
        if (!startupFrame()) { GUI::get().shutdown(); return 0; }
        const DWORD pid = ls.selectedPid();
        if (pid == 0) continue;
        if (gf.select(pid)) break;
        // UNSURE: the attach after the selection is virtualized; on failure the recon
        // clears the selection and stays on the picker.
        ls.selectPid(0);
    }
    }

    // TTD: stage 2 follows the PID store (bridge connect FUN_1400aa960 runs under it).
    ls.setStage(2);

    // Phase 2: auth. NOT RECONSTRUCTED: the original's login screen (stage -98, form
    // FUN_140192d30 in the "login" child) and its network auth; the auth stand-in passes
    // straight on, so stage -98 is never shown.
    Auth& auth = Auth::get();
    auth.init();
    TestLoader::stage("auth");
    // TTD: stages 3..5 run the (undecoded) auth/login exchange. UNSURE: where 4 falls inside it.
    ls.setStage(3);
    auth.startAuthFlow();
    while (auth.shouldBlock()) {
        if (!startupFrame()) { GUI::get().shutdown(); return 0; }
    }

    // Check if auth failed
    if (!auth.isAuthenticated()) {
        MessageBoxW(nullptr,
            L"Unable to authenticate.\n"
            L"Try joining a server before launching Vape.",
            L"VAPE LITE", MB_ICONERROR);
        ExitProcess(1);
    }

    // Phase 2.5: check for updates (stand-in; the update screen FUN_140193cc0 is out of scope)
    {
    TestLoader::stage("update check");
        UpdateChecker& uc = UpdateChecker::get();
        if (uc.check()) {
            ls.setStage(LoadingScreen::kUpdate);

            // The binary waits here for user to click "Update" or skip.
            // We auto-skip for the reconstruction; real binary shows a button UI.
            // If a manual update-download path is needed, startDownload() is available.
            while (uc.getStatus() == UpdateChecker::Status::Downloading) {
                if (!startupFrame()) { GUI::get().shutdown(); return 0; }
            }
            // After download: restart would be handled here (original relaunches new exe)
        }
    }

    // Phase 3: loading stages (FUN_1401945b0 dots). TTD 2026-12-03: 1..11 are each written once,
    // in order. 5 = registry singleton FUN_14019b560, 6 = bridge FUN_14017e130/FUN_14017e3a0,
    // 7 = registration FUN_1400b85c0, 8 = payload verdict 200 (FUN_140153080, MainSession),
    // 9 = profile load + per-setting sync, 10 = bridge/finalisation, 11 = done, then the flag
    // DAT_1404ce548 is cleared. The recon's own steps are mapped onto these numbers in its order
    // (it loads the config before the session and syncs it in pushInitialState).
    ls.setStage(5);
    startupFrame();
    TestLoader::stage("renderer init");
    if (!Renderer::get().init(gf.getHwnd())) {
        TestLoader::stage("renderer init FAILED");
        ls.setError("Renderer init failed");   // recon stand-in message
        Timer t;
        while (!t.elapsed(2000) && startupFrame()) {}
        GUI::get().shutdown();
        return 1;
    }
    HWND overlay = Renderer::get().getOverlayHwnd();

    // Init modules and load saved config
    TestLoader::stage("modules");
    ls.setStage(6);
    ModuleManager::get().init();
    ls.setStage(7);
    TestLoader::stage("gui");
    GUI::get().init(overlay, gf.getHwnd());
    // FUN_1400278d0: overlay-mode feeds. Their connection (FUN_140026f50, port+1) and the
    // settings API server (FUN_14019b5f0, port+2) are opened by MainSession::start below.
    OverlayFeeds::init();
    TestLoader::stage("config");
    // Config::loadAccount: the account document's otherdata.global_options (FUN_140158850 ->
    // FUN_140032530, "enabled_states"), loaded once like the original's login-time load.
    // (Before Profiles::init, whose first-run Config::save would otherwise overwrite it.)
    Config::get().loadAccount(); Profiles::get().init(); Config::get().load();
    // RECON: the original opens the payload's connection in virtualized code. MainSession
    // listens on the payload's ports (2000 main, 2001 overlay/push, 2002 settings API) and
    // runs the startup handshake + name mapping on its own thread (core/MainSession.h).
    TestLoader::stage("session");
    MainSession::start(2000);
    if (TestLoader::enabled()) {
        const DWORD pid = gf.getPid();
        // RECON: the injection failing has no counterpart in the original (its loader is
        // protected code); shown as a loading error so the startup screen does not wait forever.
        std::thread([pid] {
            if (!TestLoader::loadPayload(pid))
                LoadingScreen::get().setError("Failed to load payload (see testloader.log)");
        }).detach();
    }
    // TTD 2026-12-03: the VM clears DAT_1404ce548 right after stage 11, which comes after the
    // payload verdict (8). So the startup screen stays up until the payload's session is up.
    // A verdict error (201/202) stays on "Error while loading" as in the original.
    // RECON: with --no-payload there is no payload to wait for.
    if (TestLoader::enabled()) {
        while (!MainSession::established() && !ls.hasError()) {
            if (!startupFrame()) { GUI::get().shutdown(); return 0; }
        }
    }
    // Input hooks. The original starts them between stages 10 and 11 (TTD 2026-12-03:
    // FUN_1400bb630, FUN_14019b400, FUN_14019b470, then setStage(11)), so here they are started
    // inside the success branch below. UNSURE: whether the VM starts them on an error path
    // (only the success path was traced); the recon does not.
    //  * FUN_1400bb630: SetUnhandledExceptionFilter(FUN_1400bb610), then CreateThread
    //    (FUN_1400bb560): DAT_1404fd418 = FUN_1400b97f0(registry, "Macros") once,
    //    SetPriorityClass(0x100), WH_MOUSE_LL -> FUN_1400bb340 (hMod 0), "Error: %x \n" on
    //    failure, then the loop FUN_1400bb4e0.
    //  * FUN_14019b400 (hook holder DAT_1404fcf58) / FUN_14019b470: CreateThread(FUN_14019b4d0):
    //    WH_KEYBOARD_LL -> FUN_1400aa0b0 with GetModuleHandleW(0), HHOOK at DAT_1404fcf58+8,
    //    then GetMessage/Translate/Dispatch while > 0.
    // The handlers run on the hook threads. Neither hook tests focus, the foreground window,
    // the GUI or chat: binds are only blocked by +0x34c (binding in progress) and, for key
    // toggles, by the payload's reply 0 to message 101 (Module::processToggles).
    static Module* s_macrosEntry = nullptr;             // DAT_1404fd418
    static HHOOK s_kbHook = nullptr;                    // DAT_1404fcf58+8
    static std::atomic<DWORD> s_kbThread{ 0 }, s_msThread{ 0 };
    std::thread kbThread, msThread;
    auto startHooks = [&kbThread, &msThread] {
        // FUN_1400bb630
        SetUnhandledExceptionFilter(unhandledFilter);
        msThread = std::thread([] {
            // FUN_1400bb560
            auto& mm = ModuleManager::get();
            if (!s_macrosEntry) s_macrosEntry = mm.registryByName("Macros");
            SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS);   // 0x100
            HHOOK h = SetWindowsHookExW(WH_MOUSE_LL,
                // FUN_1400bb340
                [](int nCode, WPARAM wp, LPARAM lp) -> LRESULT {
                    if (nCode == 0 && s_macrosEntry) {
                        auto& mm = ModuleManager::get();
                        const MSLLHOOKSTRUCT* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lp);
                        const int x = (int)ms->mouseData;   // +8; XBUTTON1 0x10000, XBUTTON2 0x20000
                        if (wp == WM_LBUTTONDOWN) mm.onMouse(-100, true);
                        if (wp == WM_RBUTTONDOWN) mm.onMouse(-99, true);
                        if (wp == WM_MBUTTONDOWN) {
                            mm.onMouse(-98, true);
                            // FUN_14000c720(registry) = registry+0x18, the Options entry (its
                            // +0x500 is read as "Temp Disable" by the teardown FUN_14019bc80);
                            // +0x4f8 is "Middleclick friends" (FUN_14017a470). FUN_14002d5d0.
                            if (mm.optMiddleclick && mm.optMiddleclick->value)   // RECON guard: null
                                Sync::middleClickFriend();
                        }
                        if (wp == WM_XBUTTONDOWN) {
                            if (x == 0x20000) mm.onMouse(0x20000, true);
                            if (x == 0x10000) mm.onMouse(0x10000, true);
                        }
                        if (wp == WM_LBUTTONUP) mm.onMouse(-100, false);
                        if (wp == WM_RBUTTONUP) mm.onMouse(-99, false);
                        if (wp == WM_MBUTTONUP) mm.onMouse(-98, false);
                        if (wp == WM_XBUTTONUP) {
                            if (x == 0x20000) mm.onMouse(0x20000, false);
                            if (x == 0x10000) mm.onMouse(0x10000, false);
                        }
                    }
                    return CallNextHookEx(nullptr, nCode, wp, lp);
                },
                nullptr, 0);
            if (!h) printf("Error: %x \n", GetLastError());
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);   // RECON: create the queue before publishing the id
            s_msThread = GetCurrentThreadId();
            // FUN_1400bb4e0: continues on -1; leaves on WM_QUIT (0x12) or DAT_1404fceee.
            while (GetMessageW(&m, nullptr, 0, 0) != 0) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
                if (m.message == WM_QUIT || s_mouseStop) break;
            }
            if (h) UnhookWindowsHookEx(h);   // RECON guard: h
        });
        // FUN_14019b400 / FUN_14019b470
        kbThread = std::thread([] {
            // FUN_14019b4d0
            s_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL,
                // FUN_1400aa0b0: WM_KEYDOWN (0x100) / WM_KEYUP (0x101) only; vkCode is the
                // first dword of KBDLLHOOKSTRUCT.
                [](int nCode, WPARAM wp, LPARAM lp) -> LRESULT {
                    if (nCode >= 0) {
                        const KBDLLHOOKSTRUCT* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lp);
                        const int vk = static_cast<int>(kb->vkCode);
                        if (wp == WM_KEYDOWN)    ModuleManager::get().onKeyboard(vk, true);
                        else if (wp == WM_KEYUP) ModuleManager::get().onKeyboard(vk, false);
                    }
                    return CallNextHookEx(s_kbHook, nCode, wp, lp);
                },
                GetModuleHandleW(nullptr), 0);
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);   // RECON: create the queue before publishing the id
            s_kbThread = GetCurrentThreadId();
            while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
            if (s_kbHook) UnhookWindowsHookEx(s_kbHook);   // RECON: the original's thread is terminated
        });
    };

    if (!ls.hasError()) {
        ls.setStage(9);  startupFrame();
        ls.setStage(10); startupFrame();
        startHooks();
        ls.setStage(11); startupFrame();
        // DAT_1404ce548 cleared: the window switches from FUN_1401945b0 to the pages (FUN_140198090).
        ls.finish();
    }

    // FUN_1400aa490: the main thread's watcher, entered right after the flag clear (TTD trace
    // 2026-12-03). Run on its own thread here because the recon's main thread drives the
    // overlay render loop; the loop below ends when the watcher returns.
    //  * error flag DAT_1404fceec set: Sleep(50) until the exit flag DAT_1404fcdcf is set.
    //  * else, until the exit flag is set: Sleep(50); GetExitCodeProcess(game handle
    //    DAT_1404fcf80); when it is not STILL_ACTIVE (0x103) and FUN_1400aa430(DAT_1404fd404)
    //    is false, FUN_1400ab550 sets the exit flag.
    //  * then Sleep(1000) (0x1400aa51a) and the virtualized exit tail (0x1400aa525, not
    //    recoverable; the recon leaves the main loop and shuts down).
    static std::atomic<bool> s_watcherDone{false};
    std::thread([&ls, &gf] {
        ModuleManager& mm = ModuleManager::get();
        // FUN_1400aa430: OpenProcess(SYNCHRONIZE), WaitForSingleObject(h, 0) == WAIT_TIMEOUT.
        auto running = [](DWORD pid) {
            HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
            const DWORD r = WaitForSingleObject(h, 0);
            CloseHandle(h);
            return r == WAIT_TIMEOUT;
        };
        if (ls.hasError()) {
            for (;;) { Sleep(50); if (mm.exitRequested) break; }
        } else {
            while (!mm.exitRequested) {
                Sleep(50);
                DWORD code = 0;
                GetExitCodeProcess(gf.getProcess(), &code);
                if (code != STILL_ACTIVE && !running(gf.getPid())) {
                    mm.exitRequested = true;                  // FUN_1400ab550
                    break;
                }
            }
        }
        Sleep(1000);
        s_watcherDone = true;
    }).detach();


    // Phase 4: main render loop (~200 fps frame cap, 100ms update)
    Timer frameTick;
    Timer updateTick;
    bool running = true;

    while (running && IsWindow(overlay)) {
        if (!auth.isAuthenticated()) break;
        if (s_watcherDone) break;   // FUN_1400aa490 returned (exit flag DAT_1404fcdcf + 1000 ms)
        if (ModuleManager::get().exitRequested) {
            // FUN_140027430 checks the exit flag (FUN_1400ab560) every frame: it stops drawing,
            // Sleep(100), and destroys the overlay window. The ClickGUI loop is virtualized;
            // measured live (2026-12-05): the original's GUI window is gone ~15 ms after the X
            // click, and the payload unload + teardown then run with no window shown (process
            // exit ~9 s later). RECON: both windows are hidden here (they are destroyed later in
            // GUI/Renderer::shutdown, which still need the GL contexts), then wait for the
            // watcher without rendering.
            ShowWindow(GUI::get().getWindow(), SW_HIDE);
            Sleep(100);
            ShowWindow(overlay, SW_HIDE);
            while (!s_watcherDone) Sleep(50);
            break;
        }

        if (!frameTick.elapsed(5)) {
            Sleep(1);
            continue;
        }
        frameTick.reset();

        if (updateTick.elapsed(100)) {
            updateTick.reset();
            // FUN_140027120: if the game window went away, look it up again (recon: for the
            // PID chosen in the picker, DAT_1404fd404, not the first candidate).
            if (!IsWindow(gf.getHwnd())) {
                if (gf.select(gf.getPid())) Renderer::get().setTarget(gf.getHwnd());
                Renderer::get().setFeedsOn(false);   // FUN_140027120 returns 0 on this path
            } else {
                Renderer::get().updateGeometry();
            }
        }

        // Overlay pass (visuals + Text GUI), then the separate ClickGUI window.
        Renderer::get().beginFrame();
        ModuleManager::get().onRender();
        GUI::get().renderOverlay();
        Renderer::get().endFrame();
        GUI::get().renderWindow();

        // Pump this thread's messages (WM_QUIT and the windows it owns). The input hooks run on
        // their own threads (see startHooks).
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    // FUN_14019bc80 (teardown): FUN_1400bb670 sets DAT_1404fceee (the mouse loop leaves after
    // its next message), then FUN_14019b4b0 TerminateThread()s the keyboard thread.
    // RECON: both threads are sent WM_QUIT and joined instead (only if they were started).
    s_mouseStop = true;
    if (msThread.joinable()) {
        while (!s_msThread) Sleep(1);
        PostThreadMessageW(s_msThread, WM_QUIT, 0, 0);
        msThread.join();
    }
    if (kbThread.joinable()) {
        while (!s_kbThread) Sleep(1);
        PostThreadMessageW(s_kbThread, WM_QUIT, 0, 0);
        kbThread.join();
    }

    // No save here: the original's profile save FUN_1401665b0 is reached only from a profile
    // click (FUN_140162320), profile creation (FUN_1401660f0) and FUN_140165780 (Sync settings
    // / public toggle). (Changed 2026-12-05 at the user's request to match: the recon used to
    // save on exit, keeping changes the original drops.)
    Sleep(100);
    MainSession::stop();        // 100: unloads the payload
    GUI::get().shutdown();      // needs the overlay GL context still alive
    Renderer::get().shutdown();
    Sleep(100);
    return 0;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    // FUN_1400ab8e0: srand((unsigned)time(0)) first (FUN_1400ac0d0(0) -> FUN_1402f01c4).
    srand(static_cast<unsigned>(time(nullptr)));
    // The original then always AllocConsole()s and reopens stdout/stderr on CONOUT$.
    // UNSURE: no console is seen with the original, so its virtualized startup presumably
    // hides/frees it; the recon opens the console only in Debug builds.
#ifdef _DEBUG
    AllocConsole();
    FILE* dummy = nullptr;
    freopen_s(&dummy, "CONOUT$", "w", stdout);
    freopen_s(&dummy, "CONOUT$", "w", stderr);
#endif

    // "-del" (self-delete after an update): for EVERY argument containing "-del"
    // (FUN_1400ac0a0 = wcsstr), sprintf("%S", arg) (DAT_14043677c), then substr(4) -- the
    // path follows "-del" inside the same argument -- and DeleteFileA on it.
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char modulePath[0x105] = {};
    GetModuleFileNameA(nullptr, modulePath, 0x105);   // read, unused (0x1400ab9a0)
    for (int i = 0; i < argc; ++i) {
        if (wcsstr(argv[i], L"-del") && !wcsstr(argv[i], L"--load-payload") && !wcsstr(argv[i], L"--no-payload")) {   // RECON: test flags excluded
            char buf[0x104] = {};
            sprintf_s(buf, "%S", argv[i]);
            std::string path(buf);
            path = path.size() > 4 ? path.substr(4) : std::string();
            DeleteFileA(path.c_str());
        }
    }
    // RECON: the original always loads its payload (own reflective loader in virtualized code,
    // not rebuilt). The recon loads payload_recon.dll (next to the exe) into the game with
    // LoadLibraryW by default (core/TestLoader.h); --no-payload turns that off. --load-payload
    // is still accepted (no-op).
    TestLoader::setEnabled(true);
    for (int i = 1; i < argc; ++i)
        if (wcscmp(argv[i], L"--no-payload") == 0) TestLoader::setEnabled(false);
    if (argv) LocalFree(argv);

    // Acquire SeDebugPrivilege for cross-process memory access
    acquireDebugPrivilege();

    // Launch render/main thread
    HANDLE hThread = CreateThread(nullptr, 0, renderThread, nullptr, 0, nullptr);
    if (hThread) {
        WaitForSingleObject(hThread, INFINITE);
        CloseHandle(hThread);
    }
    return 0;
}
