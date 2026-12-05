// Payload entry: raw entry point 0x18015da40 (DllMain, /ENTRY) -> thread FUN_18015d9d0 ->
// FUN_180009b20. PAYLOAD_UNDERSTANDING.md §31.
//
// FUN_180009b20(port), in order:
//   1. port != 0 -> DAT_1801f0330 (base port; file default 2000).
//   2. FUN_1801368d0: JNI_GetCreatedJavaVMs (resolved from jvm.dll by name) + attach.
//   3. FUN_180024bb0: version map, launcher modes + class loader (Api::init here).
//   4. main Connection on port (DAT_1802d6f08). ctx+0x20 is always 0, so FUN_180025630 (the
//      version check, Mapping.h) always runs: 400 + verdict; on failure the session ends.
//   5. send 300, recv -> conn+0x18 (the XOR key); send 500; send FUN_180025c80 (version name).
//   6. app FUN_180171580 ("variant B" -- the only reachable app): class table, then the
//      accessor table twice around 200 (request pass / receive pass, the exe supplies runtime
//      names: Mapping.h), registry FUN_1800285b0, events FUN_180100390..., detours; then
//      FUN_180009800 (send 21 + XOR'd username). Vanilla support lives INSIDE this app as
//      launcher modes (ctx+0x54); its event delivery is the profiler-subclass mechanism of
//      FUN_180171d40 (VanillaEvents.cpp), started below after the registry. The ctx+0x20 branch -- app FUN_180153f40
//      ("variant A"), 203, "0"/"1" -- is dead code (nothing writes ctx+0x20; Mapping.h).
//   7. Clear any pending Java exception; app vtable[0]() (start).
//   8. CreateThread FUN_18000a210: own Connection on port+1, push loop FUN_18015d620 until 100.
//   9. Outbound Connection on port+2 (DAT_1802e1c48): used by the in-game GUI and modules to
//      report changes to the exe (FUN_18016e640 & co).
//  10. send 100 on the main connection; then the session loop: recv id, dispatch, until 100.
//  11. app + 0x31 = 0. If the SwapBuffers hook is installed (DAT_1802d6fec): set
//      DAT_1802d6f97, wait for the render thread to acknowledge (DAT_1802d6f94), then remove
//      that hook. app vtable[1](1) = FUN_180171e70: [0x1a: glfw unhook], events vtable[1]
//      unless vanilla, Sleep(1000), [vanilla teardown], ..., registry dtor FUN_180028ee0
//      (disable every enabled module, Sleep(1000)). FUN_180103880 (remove hooks); clear
//      exceptions; DetachCurrentThread; Sleep(1000); close the port+2 socket; thread
//      FUN_18000a130 -> thread FUN_18000a190: send "101" on the main connection and close it.
//      Meanwhile FUN_18015d9d0 reaches FreeLibraryAndExitThread.
#include "Trace.h"
#include "Api.h"
#include "Bridge.h"
#include "Events.h"
#include "VanillaEvents.h"
#include "Hooks.h"
#include "ImGuiHost.h"
#include "Mapping.h"
#include "Helpers.h"
#include "PayloadModule.h"
#include "modules/AimAssist.h"
#include "modules/AutoClicker.h"
#include "modules/Blink.h"
#include "modules/ChestSteal.h"
#include "modules/ESP.h"
#include "modules/Fullbright.h"
#include "modules/GuiSettings.h"
#include "modules/Hitboxes.h"
#include "modules/InGameGui.h"
#include "modules/JumpReset.h"
#include "modules/Nametags.h"
#include "modules/Reach.h"
#include "modules/Refill.h"
#include "modules/RightClicker.h"
#include "modules/Scaffold.h"
#include "modules/Search.h"
#include "modules/Sprint.h"
#include "modules/StorageESP.h"
#include "modules/Throwpot.h"
#include "modules/Tracers.h"
#include "modules/Velocity.h"
#include "modules/WTap.h"
#include <jvmti.h>
#include <windows.h>
#include <cstdlib>
#include <time.h>

extern "C" BOOL WINAPI _CRT_INIT(HINSTANCE, DWORD, LPVOID);   // vcruntime dllmain_crt_dispatch

namespace payload {

jvmtiEnv* sharedJvmti(JavaVM* vm);   // Api.cpp: the ctx+0x18 cache

static int g_basePort = 2000;          // DAT_1801f0330
static HMODULE g_self = nullptr;       // DAT_1802e1c08
Connection* g_outbound = nullptr;      // DAT_1802e1c48 (port + 2)

// FUN_1800285b0 (variant B registry), in registration order (PAYLOAD_UNDERSTANDING.md §12.4).
static void buildRegistry() {
    g_modules.push_back(new InGameGui());     // #1  -8
    g_modules.push_back(new GuiSettings());   // #2  -4
    g_modules.push_back(new AutoClicker());   // #3  1
    g_modules.push_back(new AimAssist());     // #4  2
    g_modules.push_back(new Reach());         // #5  3
    g_modules.push_back(new Velocity());      // #6  4
    g_modules.push_back(new Throwpot());      // #7  5
    g_modules.push_back(new Refill());        // #8  6
    g_modules.push_back(new WTap());          // #9  7
    g_modules.push_back(new Search());        // #10 8
    g_modules.push_back(new Nametags());      // #11 0xa
    g_modules.push_back(new Sprint());        // #12 0xb
    g_modules.push_back(new Tracers());       // #13 0xc
    g_modules.push_back(new Fullbright());    // #14 0xd
    g_modules.push_back(new Scaffold());      // #15 0xe
    g_modules.push_back(new ESP());           // #16 0xf
    g_modules.push_back(new ChestSteal());    // #17 0x10
    g_modules.push_back(new Hitboxes());      // #18 0x11
    g_modules.push_back(new StorageESP());    // #19 0x12
    g_modules.push_back(new RightClicker());  // #20 0x13
    g_modules.push_back(new Blink());         // #21 0x14
    g_modules.push_back(new JumpReset());     // #22 0x15
    g_overlay[1000 - 1000] = &Search::overlayWords;
    g_overlay[1001 - 1000] = &nametagsOverlayWords;
    g_overlay[1004 - 1000] = &espOverlayWords;
#ifdef VAPE_TRACE
    for (PayloadModule* m : g_modules)
        for (Setting* st : m->settings()) {
            VTRACE("SETTING %d %d %d", m->id(), st->idx, static_cast<int>(st->type));
            if (st->rangeLo) VTRACE("SETTING %d %d %d", m->id(), st->rangeLo->idx, 1);
            if (st->rangeHi) VTRACE("SETTING %d %d %d", m->id(), st->rangeHi->idx, 1);
        }
#endif
}

static JavaVM* attachVm(JNIEnv** env) {
    using GetVms = jint(JNICALL*)(JavaVM**, jsize, jsize*);
    HMODULE jvm = GetModuleHandleA("jvm.dll");
    if (!jvm) return nullptr;
    auto get = reinterpret_cast<GetVms>(GetProcAddress(jvm, "JNI_GetCreatedJavaVMs"));
    JavaVM* vm = nullptr; jsize n = 0;
    if (!get || get(&vm, 1, &n) != JNI_OK || !vm) return nullptr;
    if (vm->AttachCurrentThread(reinterpret_cast<void**>(env), nullptr) != JNI_OK) return nullptr;
    g_vm = vm;                                    // FUN_1801368d0 caches it (DAT_18a2f8e98)
    return vm;
}

static volatile bool g_appRunning = false;        // app + 0x31

// App vtable[0] FUN_180171d00 -> thread FUN_180171c30: attach, then while the app runs:
// Sleep(1) and call slot 0 on every enabled module (re-checking the running flag each time).
// FUN_1801368d0's result is ignored (0x180171c4e): a failed attach still enters the loop
// (V6_review E1); slot 0 then gets the holder's +8 field, which no attach has written.
static DWORD WINAPI tickThread(LPVOID) {
    JNIEnv* env = nullptr;
    JavaVM* vm = attachVm(&env);
    while (g_appRunning) {
        Sleep(1);
        for (PayloadModule* m : g_modules)
            if (m->enabled() && g_appRunning) {
                if (!env) continue;   // RECON guard: the original passes an unset env
                m->onSlot0(env);
            }
    }
    if (vm) vm->DetachCurrentThread();   // FUN_180136940: detach only when attached
    return 0;
}

static DWORD WINAPI pushThread(LPVOID) {          // FUN_18000a210
    JNIEnv* env = nullptr;
    JavaVM* vm = attachVm(&env);
    if (!vm) return 0;   // RECON guard: FUN_180009740 returns null, 0x18000a243 reads [null+8]
    pushLoop(g_basePort + 1, env);
    vm->DetachCurrentThread();
    return 0;
}

// The +8 registry's dtor FUN_180028ee0 (reached from the app dtor FUN_180171e70): every
// enabled module gets slot 4 (onDisable, vtable+0x20), then slot 3 (onDisableJni, +0x18) when
// the main env is set, and its enabled byte (+8) cleared; then Sleep(1000). (The first id > 0
// module also calls the app's no-op slot 2 and sets DAT_1802d6f10+0x12 -- markModuleToggled.)
// The modules are then deleted (vtable+0xc8); the recon keeps the objects because the vanilla
// profiler natives (VanillaEvents.cpp) can still run inside the unload grace window.
static void disableAllModules(JNIEnv* env) {
    for (PayloadModule* m : g_modules) {
        if (!m->enabled()) continue;
        if (m->id() > 0) markModuleToggled();         // 0x180028f2a..0x180028f4b
        m->onDisable();
        if (env) m->onDisableJni(env);
        m->setEnabled(false);
    }
    Sleep(1000);                                  // 0x180028f7b
}

// FUN_180136980: `cmp [DAT_1802d6f10+0x12],0 ; je ; jmp [jvm!JVM_GC]` (import 0x1801af738).
// (The original reads that byte from the main holder already freed at 0x18000a094.)
static void jvmGcIfToggled() {
    if (!moduleToggled()) return;
    using Gc = void(JNICALL*)();
    HMODULE jvm = GetModuleHandleA("jvm.dll");
    if (Gc gc = jvm ? reinterpret_cast<Gc>(GetProcAddress(jvm, "JVM_GC")) : nullptr) gc();
}

// After the app is destroyed and FUN_180103880 ran (0x180009ffe..0x18000a12d), then the two
// exit threads. In the original FUN_18000a130 and FUN_18000a190 run on their own threads while
// the main thread reaches FreeLibraryAndExitThread; with a LoadLibrary'd recon those threads
// would run in an unmapped module, so their work is done inline here, in their order.
static void shutdownTail(JavaVM* vm, JNIEnv* env, Connection& main) {
    while (env->ExceptionCheck()) env->ExceptionClear();   // 0x18000a003 loop (slots 228/17)
    const bool hadJvmti = sharedJvmti(nullptr) != nullptr;   // 0x18000a053 DAT_1802d6f00 = ctx+0x18 != 0
    disposeSharedJvmti();                         // holder release: DisposeEnvironment first
    vm->DetachCurrentThread();                    // 0x18000a082 (vm slot 5)
    Sleep(1000);                                  // 0x18000a099
    // 0x18000a0a4: port+2 socket: shutdown(SD_SEND), closesocket, WSACleanup, free.
    delete g_outbound; g_outbound = nullptr;
    // FUN_18000a130: attach (own holder), [DAT_1802d6f00: GetEnv + ForceGarbageCollection],
    // FUN_180136980, holder release (DisposeEnvironment, detach), start a190.
    // FUN_18000a190: attach, FUN_180136980, FUN_180025340 (Api global-ref release), then
    // FUN_180164ed0(main, 1): send "101" and close; detach.
    JNIEnv* e2 = nullptr;
    if (JavaVM* vm2 = attachVm(&e2)) {
        // a130 0x18000a147: FUN_180009710 GetEnv(0x30010100) into the fresh holder (the cache
        // is empty after the dispose above), FUN_18000a460 = jvmti +0x358.
        if (hadJvmti)
            if (jvmtiEnv* ti = sharedJvmti(vm2)) ti->ForceGarbageCollection();
        jvmGcIfToggled();                         // a130 0x18000a157 FUN_180136980
        disposeSharedJvmti();                     // a130 0x18000a15f FUN_1800097b0 (+0x3f0)
        jvmGcIfToggled();                         // a190 0x18000a19e FUN_180136980
        g_api.release(e2);                        // FUN_180025340
        if (main.ok()) main.sendLine("101");      // FUN_180164ed0 0x180164ee7: "101" + "\n"
        vm2->DetachCurrentThread();
    }
}

static void run(int port) {                       // FUN_180009b20
    if (port) g_basePort = port;
    JNIEnv* env = nullptr;
    JavaVM* vm = attachVm(&env);
    if (!vm) return;   // RECON guard: DAT_1802d6f10 = null, FUN_180024bb0 then faults
    VTRACE("api.init");
    if (g_api.init(env)) {                        // FUN_180024bb0
        VTRACE("api.init ok vanilla=%d deobf=%d ver=%x", g_api.vanilla(), g_api.deobfVanilla(), g_api.version());
        Connection main(g_basePort);
        // FUN_180024bb0's flags: Forge: ctx+0 = 1, ctx+0x21 = 0, ctx+0x54 = 0; deobfuscated
        // vanilla: ctx+0 = ctx+0x21 = ctx+0x54 = 1; obfuscated vanilla: ctx+0x54 = 1 only.
        mapping::LauncherFlags flags;
        flags.requestMode = !g_api.vanilla() || g_api.deobfVanilla();
        flags.deobfClient = g_api.deobfVanilla();
        flags.vanilla = g_api.vanilla();
        flags.version = g_api.version();
        // RECON guard: main.ok(). The original never tests the connect (FUN_180164990, 0x180009bb7); on a
        // dead socket every reply reads "" and the accessor table binds no names, so it
        // faults later on a null method id.
        bool ok = main.ok() && mapping::checkVersion(main, flags, g_api.forgeClassFound(), g_api.version());  // FUN_180025630
        if (ok && flags.vanilla) g_api.setVersion(flags.version);   // ctx+0x50 = title version
        // FUN_180025630 (before the window-title probe): the class-missing path writes ctx+0x54 = 1
        // itself, which every accessor ctor copies to DAT_1802d6f01. (Fixed 2026-12-05: the
        // recon only set flags.vanilla, so g_api.vanilla() disagreed with the bound table.)
        if (flags.vanilla) g_api.setVanilla(true);
        VTRACE("checkVersion ok=%d ver=%x", ok, g_api.version());
        if (ok && handshake(main, g_api.versionName())) {
            VTRACE("handshake ok");
            srand(static_cast<unsigned>(_time64(nullptr)));   // FUN_180171580 0x1801715c4
            g_api.bindTables(env, main, flags);   // FUN_180171580 head
            VTRACE("bindTables done");
            // NOTE: recon guard, not in the original. When the core lookups failed (no
            // Minecraft class / getMinecraft -- e.g. a production client without name-mapping
            // files on the exe side), the original would call through null and the JVM
            // exits with a JNI fatal error. Stop the session cleanly instead.
            if (!g_api.cls(0x28) || !g_api.m(0, 0xd0)) {
                VTRACE("core lookups unresolved (Minecraft / getMinecraft): stopping");
            } else {
                bindGameRegistry();
                buildRegistry();
                // FUN_180171580 0x1801717b6..0x1801717d0: FUN_180029060(registry, -4) finds
                // GuiSettings and FUN_180027bc0(module, main env, 1) enables it: slot 2, slot 1
                // with the env, +8 := 1. Its id is <= 0, so DAT_1802d6f10+0x12 stays unset.
                for (PayloadModule* m : g_modules) {
                    if (m->id() != -4) continue;
                    m->onEnable();
                    if (env) m->onEnableJni(env);
                    m->setEnabled(true);
                    break;
                }
                g_api.setVersion72d0(g_api.version());   // 0x180171929 FUN_180025b30 -> 0x18017192e
                VTRACE("events start");
                if (flags.vanilla) startVanillaEvents();   // FUN_180171d40 thread (ctx+0x54)
                else { const bool evOk = installEvents(env); VTRACE("installEvents=%d", evOk); (void)evOk; }
                VTRACE("hooks");
                installAppHooks(g_api.version());     // FUN_180171580 tail
                VTRACE("reportUsername");
                reportUsername(main, env);
                VTRACE("reportUsername done");
                while (env->ExceptionCheck()) env->ExceptionClear();   // 0x180009e34 loop
                g_appRunning = true;                  // app vtable[0] (start)
                CloseHandle(static_cast<HANDLE>(trackedThread(tickThread, nullptr)));
                CloseHandle(static_cast<HANDLE>(trackedThread(pushThread, nullptr)));
                g_outbound = new Connection(g_basePort + 2);
                main.sendInt(100);
                VTRACE("session loop");
                initialSync(main, env);               // the session loop: until 100
                VTRACE("session loop end");
                g_appRunning = false;                 // FUN_180009b20: app + 0x31 = 0
                guiShutdownAndWait();                 // step 11 (0x180009fad..0x180009feb)
                // app vtable[1](1) = FUN_180171aa0 -> FUN_180171e70, in its order:
                if (g_api.version() == 0x1a) removePollHook();   // FUN_180171e50
                if (!flags.vanilla) removeEvents(env);   // +0x50 vtable[1] -> FUN_1801023b0
                VTRACE("events removed");
                Sleep(1000);                          // 0x180171ef6
                stopVanillaEvents(env);               // 0x180171f0a: when app+0x58 (vanilla only)
                disableAllModules(env);               // +8 registry dtor FUN_180028ee0
                removeHooks();                        // 0x180009ffe FUN_180103880
                shutdownTail(vm, env, main);
                return;
            }
        }
    }
    // Failure path (FUN_180025630 false, FUN_180024bb0 false, or the recon guard above):
    // LAB_180009ffe, in the original's order up to the Sleep.
    removeHooks();                                    // 0x180009ffe FUN_180103880
    while (env->ExceptionCheck()) env->ExceptionClear();   // 0x18000a003 loop
    disposeSharedJvmti();                             // 0x18000a076 holder +0x18 DisposeEnvironment
    vm->DetachCurrentThread();                        // 0x18000a082
    Sleep(1000);                                      // 0x18000a099
    // RECON guard: the original continues to the port+2 close (0x18000a0a4) with
    // DAT_1802e1c48 still null and faults on [null+8]; stop here.
}

// The CRT is initialised on this thread, not in the entry point: FUN_18015d9d0 calls the CRT
// dispatcher thunk FUN_18018ed2c (= dllmain_crt_dispatch, i.e. _CRT_INIT)
// with PROCESS_ATTACH, THREAD_ATTACH, runs, then THREAD_DETACH, PROCESS_DETACH.
static DWORD WINAPI mainThread(LPVOID param) {    // FUN_18015d9d0
    _CRT_INIT(g_self, DLL_PROCESS_ATTACH, nullptr);
    _CRT_INIT(g_self, DLL_THREAD_ATTACH, nullptr);
    run(static_cast<int>(reinterpret_cast<INT_PTR>(param)));   // FUN_18015d9c0
    // RECON (unload safety): the original image is never unmapped. Before the recon frees
    // itself, every payload worker thread must have left the DLL; if one is still running after
    // 5 s (e.g. the port+1 push loop spinning on a dead socket, or a macro mid-delay), stay
    // mapped with the CRT alive -- the original's end state -- instead of crashing the game.
    if (!waitTrackedThreads(5000)) ExitThread(0);
    _CRT_INIT(g_self, DLL_THREAD_DETACH, nullptr);
    _CRT_INIT(g_self, DLL_PROCESS_DETACH, nullptr);
    FreeLibraryAndExitThread(g_self, 0);
}

} // namespace payload

// The PE entry point 0x18015da40 is a raw DllMain (linked with /ENTRY, so the CRT is NOT
// initialised before it -- see mainThread). lpReserved carries the base port when called by
// the loader; a normal LoadLibrary passes nullptr (port stays 2000).
//
// The export ?tim@@YA_KPEAX@Z (0x18015daa0) is a separate function: a reflective loader. It
// locates its own image (scan back for MZ/PE), resolves loader APIs by walking the module
// tables, VirtualAllocs the image RWX (0x3000 / 0x40), maps sections, applies relocations and
// imports, and calls the entry point with (base, DLL_PROCESS_ATTACH, param). It loads the
// payload without LoadLibrary (no module-list entry) -- stealth loading, so it is documented
// here and deliberately NOT rebuilt (scope rule). Load the recon with LoadLibrary.
extern "C" BOOL WINAPI payloadEntry(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        // NOTE: the original stores the module handle (DAT_1802e1c08) after CreateThread, a race
        // with the thread that reads it; the recon stores it first.
        payload::g_self = inst;
        CloseHandle(CreateThread(nullptr, 0, payload::mainThread, reserved, 0, nullptr));
    }
    return TRUE;
}
