#pragma once
// The in-game GUI host: the gdi32!SwapBuffers detour that owns the Dear ImGui context and
// draws feature -8's windows every frame. PAYLOAD_UNDERSTANDING.md §35.
//
// Original (LiteDLL.dll):
//   FUN_18016df30   SwapBuffers detour (trampoline DAT_1802e1c70, hook handle DAT_1802e1c68)
//   FUN_18016e8a0   first-frame init: context, "Window" ini handler, key map, fonts, style,
//                   settings sync (FUN_18016e640)
//   FUN_180133a20   per-frame platform/renderer "NewFrame" (hand-rolled Win32 + OpenGL2)
//   FUN_180133500   OpenGL2 RenderDrawData
//   FUN_18016e7c0   font cache by pixel size (std::map DAT_1802e81f8; sizes 10..35 preloaded)
// The ImGui build is statically linked and is a 1.6x release: ImGuiIO has the fixed
// InputCharacters[16+1] array right after KeysDown[512] (io+0x326), 21 KeyMap entries, and
// style colours at ctx+0x15c0 (ImGuiStyle at ctx+0x1528, ImGuiIO at ctx+0x8).
//
// The recon compiles the ImGui side only with VAPE_HAVE_IMGUI (set IMGUI_DIR for
// build_payload.bat: a Dear ImGui checkout with imgui*.cpp and backends/imgui_impl_opengl2.*).
// Without it installGuiHook() returns false and the protocol half (InGameGuiWindow.cpp) is
// still built but never runs.
#include "Jni.h"
#include <string>

namespace payload {

// FUN_1801035c0(SwapBuffers, FUN_18016df30, &DAT_1802e1c70), once: guard DAT_1802d6fec.
// Called from feature -8's slot 10 / slot 3 (InGameGui.cpp). Returns whether it is installed.
bool installGuiHook();
bool guiHookInstalled();                  // DAT_1802d6fec

// FUN_180009b20 tail, after the session loop: when the hook is installed, set DAT_1802d6f97,
// spin (Sleep(1)) until the render thread has destroyed the context (DAT_1802d6f94), then
// remove the detour (FUN_1801037f0(DAT_1802e1c68)). For Entry.cpp.
void guiShutdownAndWait();

// FUN_18015b280 (bridge 110): ImGui::SaveIniSettingsToMemory, or "" while there is no
// context.
std::string guiSaveIni();

// Raw input for the next frame, written by the LWJGL feed (FUN_18016dc50, game thread) and
// consumed by the frame (FUN_180133a20, render thread). The original writes io directly.
void guiKeyEvent(int lwjglKey, bool down);   // io.KeysDown[key] (+ Ctrl/Shift/Alt rollup)
void guiCharEvent(unsigned short ch);        // io.InputCharacters (16 max)
void guiMouseButton(int button, bool down);  // DAT_1802e8374[b] (+ latch DAT_1802f6040[b])

// Read by the windows (render thread), from per-LWJGL-key down durations the host keeps the
// way ImGui 1.6x keeps io.KeysDownDuration (ctx+0x480, indexed by the LWJGL codes the feed
// writes): pressed this frame (duration == 0), and the first key 0..511 for which
// IsKeyPressed(key, repeat=true) holds (0 = none) -- the Macros bind capture.
bool guiKeyPressedNow(int lwjglKey);
int  guiFirstKeyPressed();

// DAT_1802e1c40: the render thread's JNIEnv, set at the top of each detour call. Setting
// commits run on the render thread and are passed this env (unused by the senders).
JNIEnv* guiEnv();

} // namespace payload

#ifdef VAPE_HAVE_IMGUI
struct ImFont;
namespace payload {
ImFont* guiFontMedium();   // DAT_1802e1c88, 16 px
ImFont* guiFontLarge();    // DAT_1802e1c80, 20 px
ImFont* guiFontSmall();    // DAT_1802e1c78, 12 px
// FUN_18016e7c0(size): ceil(size) -> cached font; a miss adds one and flags an atlas
// rebuild (DAT_1802d6f57, consumed by the Nametags overlay FUN_1800ce390).
ImFont* guiFontForSize(float size);
} // namespace payload
#endif
