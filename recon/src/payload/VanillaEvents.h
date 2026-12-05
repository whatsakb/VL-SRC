#pragma once
// Vanilla-mode event delivery (ctx+0x54 / DAT_1802d6f01). Translated from vape_payload.dll.
//
// Original chain:
//   FUN_180171580 (variant B app ctor): when ctx+0x54 != 0, instead of the Forge bus
//   (FUN_180100390 / FUN_180100f40) it starts thread FUN_180171d40, which allocates a 0x20
//   state and calls FUN_1801566d0; the result is stored at app+0x58.
//   FUN_1801566d0 (hook setup) instruments the game profiler:
//     * JVMTI (version 0x30010100): AddCapabilities can_retransform_classes +
//       can_retransform_any_class (high dword 0x60), + can_suspend (0x100000) when
//       version > 0x22; suspends the "Client thread" / "Render thread" while patching;
//       SetEventCallbacks ClassFileLoadHook = FUN_180155e70, enables event 54.
//     * class-file rewriter FUN_1801576f0 (codec FUN_180012590 parse / FUN_1800129f0 write):
//       the profiler class's startSection / endSection methods become ACC_NATIVE with their
//       Code attribute stripped (FUN_1800149d0 / FUN_1800142b0).
//         version < 0x23: the rewritten bytes become a NEW subclass of the profiler (this =
//           random 5-letter name, super = the profiler, fields cleared, only native methods
//           kept), defined through `new URLClassLoader(new URL[0], profiler.getClassLoader())`
//           .defineClass; an instance replaces Minecraft.profiler (acc 0 +0x90) and
//           World.profiler (acc 10 +0x18); ctor "()V" below 0x1a, else
//           "(Ljava/util/function/IntSupplier;)V" fed the old profiler's acc 48 +0x30 field.
//         version >= 0x23: the bytes are kept in the hook state (+0x2714 len, +0x2718 data)
//           and returned from ClassFileLoadHook during RetransformClasses(profiler class).
//     * RegisterNatives: startSection -> FUN_180155f90, endSection -> FUN_180156140.
//     * resumes the thread, ForceGarbageCollection (JVMTI 0x358), DetachCurrentThread.
//   Natives (both: below 0x23 call the super method first via CallNonvirtualVoidMethodV,
//   FUN_18014d4c0, ids DAT_1802e1bd8 / DAT_1802e1be0; then slot 18 on every enabled module):
//     start "gameMode" -> slot 10;  start "chat" -> FUN_180028e20 (slot 20 bracketed by
//       glGetFloatv(GL_MODELVIEW_MATRIX) + glTranslated(0, -m[13], 0) / back)
//     end "hand" -> container renderAll FUN_180029090 (slot 7, then glColor4f(1,1,1,1));
//     end "level" -> slot 6; end "animateTick" -> slot 11;
//     end "gui" -> slot 14 when stack frame 2's method name == DAT_1802e1bf0 (re-entrancy
//       flag DAT_18a2f8eb6); end "gameRenderer" -> FUN_180029110 (slot 13) when stack
//       frame 1 matches (flag DAT_18a2f8eb5).
//
// DOCUMENTED ONLY (anti-detection, out of scope -- see VanillaEvents.cpp for addresses):
//   the random 5-letter class name (FUN_180165dd0) and the isolated URLClassLoader host;
//   FUN_180026150 / FUN_180024560 zero every JVMTI-returned signature before Deallocate.
#include "Jni.h"

namespace payload {

// FUN_180171d40 -> FUN_1801566d0. Runs on its own thread (it attaches and detaches).
// Requires g_api / g_game bound and the module registry built.
void startVanillaEvents();

// App dtor FUN_180171e70 0x180171f02..0x180171f8c, when app+0x58 is set: FUN_180157310
// (restore the profiler fields, drop the two global refs) then FUN_1801575e0 (free the hook
// states). env = the main env (DAT_1802d6f10 + 8). Natives, JVMTI capabilities and the
// retransformed class are NOT undone by the original (see VanillaEvents.cpp).
void stopVanillaEvents(JNIEnv* env);

} // namespace payload
