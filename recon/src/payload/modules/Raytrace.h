#pragma once
// The payload's re-implementation of EntityRenderer.getMouseOver, used by Reach and Hitboxes.
// Legacy (<= 0x19) and modern (> 0x19) paths.
//
//   FUN_1800f5530(env, reach, expand) -> int   APPLY: rewrites mc.objectMouseOver,
//       EntityRenderer.pointedEntity and mc.pointedEntity, returns the hit entity's id (0 =
//       none). Version > 0x19 goes to FUN_1800f3c50: 1.14 getMouseOver over a copy of
//       ProjectileHelper.rayTraceEntities (FUN_1800f2900); "too far" is d2 > reach^2
//       (vanilla 9) -> createMiss. The id is returned only for living / item-frame hits on
//       this path (the legacy FUN_1800f5530 takes the id at 0x1800f6194, before the instance
//       test, which only gates setPointedEntity at 0x1800f61e7 / 0x1800f6218).
//   FUN_1800f7c10(env, reach, expand) -> Entity   QUERY: the same entity search, writes
//       nothing, returns the entity only if it is living or an item frame and nearer than the
//       block hit. Version > 0x19 goes to FUN_1800f6640 (same search, block pick kept local).
//
// Both are vanilla 1.8.9 getMouseOver with three changes: the entity reach is a parameter
// (vanilla 3.0), every candidate's collision border gets `expand` added (Hitboxes), and the
// "too far" cut-off compares against `reach` instead of 3.0.
#include "../Jni.h"

namespace payload {

int     mouseOver(JNIEnv* env, double reach, float expand);           // FUN_1800f5530
jobject pointedEntityQuery(JNIEnv* env, double reach, float expand);  // FUN_1800f7c10 (global ref or null; caller owns it)

// FUN_1800fb7a0: true while the use-item key is held; mouseOver then does nothing.
// KeyBinding.keyCode == -100 -> GetKeyState(VK_LBUTTON), any other -> GetKeyState(VK_RBUTTON)
// (the original tests bit 8 of the SHORT, which is set while the button is down).
bool useItemHeld(JNIEnv* env);

} // namespace payload
