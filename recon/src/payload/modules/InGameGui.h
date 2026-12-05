#pragma once
// Feature -8: the in-game Vape GUI (the exe's "Enable In-Game GUI" bind). Inline ctor in
// FUN_1800285b0 (alloc 0x280), vtable 0x1801da118 (26 slots). Overrides:
//   slot 3  onDisableJni  FUN_180022c70  -- give the game its input back
//   slot 10 onClientTick  FUN_180022f70  -- take input on first tick after enabling
//   slot 25 dtor          FUN_180022c30
// Both hooks run only on variant B; slot 10 needs version < 0x1a, slot 3 version < 0x1b.
#include "../PayloadModule.h"

namespace payload {

class InGameGui : public PayloadModule {
public:
    InGameGui() : PayloadModule(-8) {}
    void onDisableJni(JNIEnv* env) override;   // slot 3,  FUN_180022c70
    void onClientTick(JNIEnv* env) override;   // slot 10, FUN_180022f70

    // ESC in the GUI -> FUN_18016d240(-8, 0) on the outbound channel (port + 2):
    // settings-API 1 setEnabled(-8, false). The LWJGL feed is guiFeedLwjglInput.
    static void requestClose();

private:
    bool m_grabbed = false;          // +0x278, set by slot 10, cleared by slot 3 (0x180022ec8)
    bool m_savedAllowInput = false;  // +0x279, GuiScreen.allowUserInput before we cleared it
};

} // namespace payload
