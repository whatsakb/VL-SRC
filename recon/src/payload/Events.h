#pragma once
// Forge event delivery for the payload (variant B). PAYLOAD_UNDERSTANDING.md §30.
//
// Original chain:
//   FUN_180171580 (variant B app) -> FUN_180100390: resolves the bus classes per version
//     (cpw/mods/fml/common/eventhandler on 1.7.10, net/minecraftforge/fml/common/eventhandler
//     up to 1.12, net/minecraftforge/eventbus after), ListenerList.register/unregister/
//     getListeners, EventPriority.HIGHEST and the event classes and fields used below.
//   FUN_1801024c0 -> FUN_180101bf0 -> FUN_180101700: defines a listener class from an
//     embedded classfile:
//       modern (>= 0x1a): DAT_1801f0560 (0xe8 B) "a implements IEventListener" with
//         `native invoke(Event)`, bound with RegisterNatives to FUN_180101670;
//       legacy (< 0x1a): DAT_1801f0390 (0x1c6 B), renamed to a random 5-14 char name, whose
//         invoke() stores the event in a field and calls the LWJGL native
//         Display.getAvailableDisplayModes(). The payload inline-hooks lwjgl64.dll's
//         Java_org_lwjgl_opengl_WindowsDisplay_getAvailableDisplayModes (module found by a
//         CRC32 name hash) with FUN_180101b50, which reads the field and dispatches. This
//         avoids a native method on its own class.
//   FUN_180101d90: NewObject(listener); for each event FUN_180102060 does
//     new Event().getListenerList().register(busId, HIGHEST, listener) and maps the event
//     class to a callback; FUN_180101670 (invoke) looks the event's class up and calls it.
//
// NOT IN RECON: FUN_180171580 builds this object (FUN_180100390) only while
// DAT_1802d6f50 < 0x23. From 0x23 on it instead creates an 8-byte object with vtable
// 0x1801de748 (start = FUN_180159f30: EventBus via JVMTI capabilities/events, slot 1 =
// FUN_18015a1b0). The recon runs installEvents() on every version; for >= 0x23 that is the
// recon's own approximation, not the original's mechanism.
//
// RECON CHOICE: both versions use the modern mechanism (a native invoke bound with
// RegisterNatives, legacy names patched into the same template's constant pool, the
// template's fixed class name "a"). The legacy LWJGL detour and the random class name are
// documented and deliberately not rebuilt (anti-detection, out of scope).
#include "Jni.h"

namespace payload {

// Defines the listener, registers it for every event. Requires g_api/g_game bound.
bool installEvents(JNIEnv* env);

// FUN_1801023b0: unregister the listener and release it (teardown, before FreeLibrary).
void removeEvents(JNIEnv* env);

} // namespace payload
