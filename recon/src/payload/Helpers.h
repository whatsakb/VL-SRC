#pragma once
// Cross-module payload helpers -- the functions every hook leans on. Each is a translation
// of one LiteDLL.dll function (address given); see PAYLOAD_UNDERSTANDING.md §28.
#include "Jni.h"
#include <string>
#include <vector>

namespace payload {

extern JavaVM* g_vm;                       // DAT_1802d6f10[0]

// DAT_1802d7340: LWJGL 2 keycode -> Windows VK, filled by FUN_1801369a0 (113 entries,
// rebuilt by emulating that function's stores). Used for versions < 0x24.
extern const unsigned int kLwjglToVk[256];

// FUN_180015e50(lo, hi): uniform int in [lo, hi]. The original builds a FRESH mt19937 on
// every call, seeded from std::random_device (FUN_18018e154 -> rand_s), and reduces with
// MSVC's uniform_int_distribution algorithm (Lemire multiply-shift + rejection).
int randInt(int lo, int hi);

// RECON (unload safety, no original counterpart): the original is mapped by its own reflective
// loader and is never unmapped, so its worker threads can outlive their work safely. The recon
// is LoadLibrary'd and freed (FreeLibraryAndExitThread) -- a payload thread still running or
// sleeping in the DLL at that point crashes the game when it resumes. Every payload worker
// thread is created through trackedThread() (same as CreateThread; the caller owns the returned
// handle); before freeing, mainThread waits for all of them and stays mapped if any is left.
void* trackedThread(unsigned long (__stdcall* fn)(void*), void* arg);
bool waitTrackedThreads(unsigned long timeoutMs);   // true = every tracked thread has exited

// The friends list consulted by FUN_180102ff0 (vector at DAT_1802e1c30+0x10): lowercase,
// control-code-stripped names, filled from the exe's message 104 (core/Friends.h).
extern std::vector<std::string> g_friends;
// FUN_180102ff0 -> FUN_180102ec0: entity name (getName below 0x1a; the name component's
// string from 0x1a) -> StringUtils.stripControlCodes -> lowercase -> exact match against
// g_friends.
bool isFriend(JNIEnv* env, jobject entity);

// FUN_1800fd9c0(env, from, x, z): |yaw needed to face (x, z) from `from`'s render-
// interpolated position minus from.rotationYaw|, wrapped to [0, 180].
double yawDelta(JNIEnv* env, jobject from, double x, double z);
// FUN_1800fd950(env, from, to): yawDelta toward `to`'s render-interpolated position.
double angleTo(JNIEnv* env, jobject from, jobject to);

// FUN_1800fd6e0(a, b): NOT a plain distance. It extends a point from a's position along a's
// yaw, as far as a is from b, and returns the horizontal distance from that point to b --
// i.e. how far b is from where a is looking. Tracers' "Highlight if focusing" uses it as
// (entity, player) < 5: the entity is LOOKING AT YOU.
double lookOffset(const JniRef& a, const JniRef& b);

// Entity +0x108 getDistanceToEntity, via CallFloatMethodV (FUN_1800edbb0).
float distanceToEntity(JNIEnv* env, jobject a, jobject b);

// FUN_1800f7c10 (1104 lines): the entity under the crosshair within `reach`; forwards to
// modules/Raytrace.cpp pointedEntityQuery(env, reach, 0). Returns a GLOBAL ref (or null);
// callers take it over with JniRef::adopt.
jobject pointedEntity(JNIEnv* env, jobject player, double reach);

} // namespace payload
