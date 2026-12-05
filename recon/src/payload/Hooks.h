#pragma once
// Function detours installed by the variant B app ctor (FUN_180171580, tail). §34.
//
// The original's engine FUN_1801035c0(target, detour, &original) is a statically linked
// MinHook (private HeapCreate heap, spin lock, thread suspend/resume around the patch; it
// creates AND enables the hook). The recon calls the real MinHook when built with
// VAPE_HAVE_MINHOOK (set MINHOOK_DIR for build_payload.bat); otherwise installHook() fails
// and the hooked features (Blink, the 0x1a mouse feed) stay inert.
//
// Installed hooks, in order:
//   version == 0x1a only: glfw.dll!glfwPollEvents -> FUN_180171d80 (original DAT_1802e1ca0)
//   ws2_32!WSASend -> FUN_18015a3c0 (DAT_1802e1bf8)   -- Blink, modules/Blink.cpp
//   ws2_32!WSARecv -> FUN_18015a700 (DAT_1802e1c00)   -- Blink
// Installed later by feature -8 (ImGuiHost.cpp, installGuiHook):
//   gdi32!SwapBuffers -> FUN_18016df30 (DAT_1802e1c70) -- the in-game GUI
#include "Jni.h"

namespace payload {

bool installHook(void* target, void* detour, void** original);
void removeHooks();                       // FUN_180103880 (teardown)
// RECON (unload safety): executable stub that runs pre(args) and then JUMPS to *slot; see
// Hooks.cpp. Never freed (must outlive the DLL).
void* makePassThunk(void* pre, void*** slotOut);
bool removeHook(void* target);            // FUN_1801037f0 (one hook, by target)
void installAppHooks(int version);        // the FUN_180171580 tail
// FUN_180171e50 (from the app dtor FUN_180171e70 when version == 0x1a): remove the
// glfwPollEvents hook (DAT_1802e1ca8) through FUN_1801037f0, before the events teardown.
void removePollHook();

} // namespace payload
