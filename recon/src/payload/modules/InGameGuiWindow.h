#pragma once
// Feature -8's window contents and the settings-API traffic behind them. §35.
//
// Protocol half (always built): the requests the GUI sends on the outbound channel
// (DAT_1802e1c48, port + 2). Request ids are the exe's settings API, PROTOCOL.md §2.
// Draw half (VAPE_HAVE_IMGUI only): FUN_18016eea0 and the windows it calls.
#include "../Jni.h"
#include <string>

namespace payload {

class Connection;
class PayloadModule;
class Setting;

// FUN_18016e640, run once on the GUI's first frame (from FUN_18016e8a0):
//   every registry module: FUN_180027850 (2 name, 3 description, each setting's sync,
//   25 -> +0x214 category); macros (8 per macro, FUN_18016e0e0); search blocks (12 per
//   block, FUN_18016e350); then 20 -> int length + raw bytes: the saved window layout.
// Returns that layout ("" for none or a single-space payload); the host loads it with
// ImGui::LoadIniSettingsFromMemory (FUN_18010d620).
std::string guiInitialSync(Connection& c);

// FUN_18016d240(id, on): "1", id, on -- setEnabled. Called with (id, !enabled) by a module
// button, (-8, 0) by ESC, and (0, 0) by the "Sync Settings" button.
void guiSendToggle(int id, int on);

// FUN_18016dc50(env), game thread (feature -8 slot 10, versions < 0x1a only), while the GUI
// is open (DAT_1802d6f95): drain org.lwjgl.input.Keyboard (accessor 39) and Mouse
// (accessor 36) event queues into the GUI's input. ESC (key 1) sends (-8, 0) and returns.
void guiFeedLwjglInput(JNIEnv* env);

// FUN_18016eea0 (VAPE_HAVE_IMGUI builds; a no-op otherwise).
void drawGuiWindows();

} // namespace payload
