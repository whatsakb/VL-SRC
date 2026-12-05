// Payload-side Sprint -- module id 0xb, client-tick hook FUN_1800e5590 (148 lines).
//
//   mc = Minecraft.getMinecraft(); player = mc.thePlayer (acc 0 +0x18)
//   if player != null:
//     key = mc.gameSettings (acc 0 +0x50) .keyBindSprint (acc 22 +0x48)
//     if !DAT_18a2f89fc:                                  (static toggle, starts 0)
//       if !player.getFlag(3) (acc 2 +0x120, sprinting):
//         setKeyBindState(key, true) (FUN_18013b130); onTick(key) (FUN_18013b1f0)
//         DAT_18a2f89fc = 1
//     else:
//       setKeyBindState(key, false); DAT_18a2f89fc = 0
//
// So the key is pressed on one tick and released on the next; while the player already
// sprints the press half is skipped. Both key helpers switch at version > 0x19 (modern
// passes the InputMappings.Input field, acc 9 +0x10, to acc 9 +0x38 / +0x40; legacy the int
// keyCode to +0x28 / +0x30).
#include "Sprint.h"
#include "ClickerBase.h"   // setKeyBindState = FUN_18013b130
#include "../Api.h"

namespace payload {

namespace {

bool g_pressed = false;   // DAT_18a2f89fc

} // namespace

void Sprint::onClientTick(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard
    JniRef player(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));
    if (player.isNull()) return;
    JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
    JniRef key(env, gs.isNull() ? nullptr : env->GetObjectField(gs.get(), g_api.f(22, 0x48)));
    if (key.isNull()) return;   // RECON guard (the original would throw)
    if (!g_pressed) {
        if (!env->CallBooleanMethod(player.get(), g_api.m(2, 0x120), 3)) {
            setKeyBindState(env, key.get(), true);
            keyBindOnTick(env, key.get());
            g_pressed = true;
        }
    } else {
        setKeyBindState(env, key.get(), false);
        g_pressed = false;
    }
}

} // namespace payload
