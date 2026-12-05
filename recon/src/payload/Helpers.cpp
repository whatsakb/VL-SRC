// Shared payload helpers. See Helpers.h for the per-function provenance.
#include "Helpers.h"
#include <windows.h>
#include "RenderState.h"
#include "Api.h"
#include "modules/Raytrace.h"
#include "PayloadModule.h"
#include "modules/EntityClassify.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>

namespace payload {

GameRegistry g_game;
JavaVM*      g_vm = nullptr;
std::vector<std::string> g_friends;

const unsigned int kLwjglToVk[256] = {
    0x00, 0x1b, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x30, 0xbd, 0x92, 0x08, 0x09,
    0x51, 0x57, 0x45, 0x52, 0x54, 0x59, 0x55, 0x49, 0x4f, 0x50, 0xdb, 0xdd, 0x0d, 0xa2, 0x41, 0x53,
    0x44, 0x46, 0x47, 0x48, 0x4a, 0x4b, 0x4c, 0xba, 0xde, 0xc0, 0xa0, 0xdc, 0x5a, 0x58, 0x43, 0x56,
    0x42, 0x4e, 0x4d, 0xbc, 0xbe, 0xbf, 0xa1, 0x6a, 0xa4, 0x20, 0x14, 0x70, 0x71, 0x72, 0x73, 0x74,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x90, 0x91, 0x67, 0x68, 0x69, 0x6d, 0x64, 0x65, 0x66, 0x6b, 0x61,
    0x62, 0x63, 0x60, 0x6e, 0x00, 0x00, 0x00, 0x7a, 0x7b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x7c, 0x7d, 0x7e, 0x7f, 0x80, 0x81, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x15, 0x82, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1c, 0x00, 0x1d, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x92, 0x00, 0x00,
    0x00, 0x00, 0xba, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0d, 0xa3, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xbc, 0x00, 0x00, 0x00, 0x00, 0xa5, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x13, 0x00, 0x24, 0x26, 0x21, 0x00, 0x25, 0x00, 0x27, 0x00, 0x23,
    0x28, 0x22, 0x2d, 0x2e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static constexpr double kPi = 3.141592653589793;

int randInt(int lo, int hi) {
    // FUN_180015e50: a fresh mt19937 per call (standard init, 0x6c078965, FUN_180017310 is the
    // MSVC mersenne_twister step), seeded from FUN_18018e154 (std::random_device -> rand_s);
    // does not touch the CRT rand() stream. The range reduction is MSVC's uniform_int_
    // distribution (_Rng_from_urng_v2, Lemire's multiply-shift with rejection), written out
    // here so the mapping does not depend on the STL the recon is built with (older STLs use
    // a different algorithm), and so hi < lo wraps exactly as the original does instead of
    // being undefined (0x180015eb8..0x180015f29):
    //   range = (hi ^ 0x80000000) - (lo ^ 0x80000000)   (u32)
    //   range == 0xffffffff -> one raw draw
    //   else n = range + 1; x = draw * n (u64); if (u32)x < n: t = (0 - n) % n,
    //        redraw while (u32)x < t; result = x >> 32
    //   return (result + (lo ^ 0x80000000)) ^ 0x80000000
    std::random_device rd;
    std::mt19937 mt(rd());
    const uint32_t ulo = static_cast<uint32_t>(lo) ^ 0x80000000u;
    const uint32_t range = (static_cast<uint32_t>(hi) ^ 0x80000000u) - ulo;
    uint32_t r;
    if (range == 0xffffffffu) {
        r = static_cast<uint32_t>(mt());
    } else {
        const uint32_t n = range + 1;
        uint64_t x = static_cast<uint64_t>(static_cast<uint32_t>(mt())) * n;
        if (static_cast<uint32_t>(x) < n) {
            const uint32_t t = (0u - n) % n;
            while (static_cast<uint32_t>(x) < t)
                x = static_cast<uint64_t>(static_cast<uint32_t>(mt())) * n;
        }
        r = static_cast<uint32_t>(x >> 32);
    }
    return static_cast<int>((r + ulo) ^ 0x80000000u);
}

// --- JNI call wrappers (FUN_1800edbb0 / FUN_1800edb80 / FUN_18000acd0) ------------------
float callFloatMethod(const JniRef& e, jmethodID m) {
    return e.isNull() ? 0.0f : e.env()->CallFloatMethod(e.get(), m);
}
bool callBoolMethod(const JniRef& e, jmethodID m) {
    return !e.isNull() && e.env()->CallBooleanMethod(e.get(), m);
}
bool callBoolMethod(const JniRef& e, jmethodID m, jobject arg) {
    return !e.isNull() && e.env()->CallBooleanMethod(e.get(), m, arg);
}
jobject callObjectMethod(const JniRef& e, jmethodID m) {
    return e.isNull() ? nullptr : e.env()->CallObjectMethod(e.get(), m);
}

// --- motion (FUN_18013cdd0 / cf40 / d0c0 get, FUN_18013d240 / d3b0 / d520 set) -----------
// version >= 0x1a (0x18013cdd6 `cmp [ver], 0x1a; jl`): the motion Vec3 (Entity acc 2 +0xe0,
// GetObjectField) and its x / y / z double (acc 14 +0x10 / +0x18 / +0x20) -- the setters
// write INTO that vector with SetDoubleField. Below 0x1a: the legacy fields acc 2 +0x78 /
// +0x80 / +0x88; a null entity reads 0 / skips the write (0x18013cf0a, 0x18013d376).
// RECON: the original does not null-check the entity / vector on the >= 0x1a path.
static double motionGet(const JniRef& e, jfieldID legacy, int vecOff) {
    if (e.isNull()) return 0.0;
    JNIEnv* env = e.env();
    if (g_api.version() >= 0x1a) {
        jobject vec = env->GetObjectField(e.get(), g_api.f(2, 0xe0));
        const double r = vec ? env->GetDoubleField(vec, g_api.f(14, vecOff)) : 0.0;
        if (vec) env->DeleteLocalRef(vec);   // RECON: the original leaks this local
        return r;
    }
    return env->GetDoubleField(e.get(), legacy);
}
static void motionSet(const JniRef& e, jfieldID legacy, int vecOff, double v) {
    if (e.isNull()) return;
    JNIEnv* env = e.env();
    if (g_api.version() >= 0x1a) {
        jobject vec = env->GetObjectField(e.get(), g_api.f(2, 0xe0));
        if (vec) { env->SetDoubleField(vec, g_api.f(14, vecOff), v); env->DeleteLocalRef(vec); }   // RECON: the original leaks this local
        return;
    }
    env->SetDoubleField(e.get(), legacy, v);
}
double getMotionX(const JniRef& e) { return motionGet(e, g_game.fMotionX, 0x10); }
double getMotionY(const JniRef& e) { return motionGet(e, g_game.fMotionY, 0x18); }
double getMotionZ(const JniRef& e) { return motionGet(e, g_game.fMotionZ, 0x20); }
void setMotionX(const JniRef& e, double v) { motionSet(e, g_game.fMotionX, 0x10, v); }
void setMotionY(const JniRef& e, double v) { motionSet(e, g_game.fMotionY, 0x18, v); }
void setMotionZ(const JniRef& e, double v) { motionSet(e, g_game.fMotionZ, 0x20, v); }

// --- settings --------------------------------------------------------------------------
// FUN_1801645e0(obj, idx, lo, hi, flag): two inner Int settings at idx and idx+500. With
// flag == 0 the bounds are multiplied by 1000 first; otherwise they are stored as given.
void makeRange(Setting* s, int idx, int lo, int hi, bool floatFlag) {
    static std::vector<std::unique_ptr<Setting>> inner;   // the original heap-allocates them
    if (!floatFlag) { lo *= 1000; hi *= 1000; }
    auto mk = [&](int i, int val) {
        inner.push_back(std::make_unique<Setting>());
        Setting* p = inner.back().get();
        p->type = Setting::Int; p->idx = i; p->iValue = val;
        p->rangeInner = true;                                  // vtable 0x1801de968
        // +0x234 = (float)v / 1000.0f: SINGLE precision here (cvtdq2ps; divss 1000.0f,
        // 0x1801646e2..0x180164719), unlike slot 5 FUN_180164960 which divides in double.
        p->fDisp = static_cast<float>(val) / 1000.0f;
        return p;
    };
    s->type = Setting::Range; s->idx = idx; s->floatFlag = floatFlag;   // +0x228
    s->rangeLo = mk(idx, lo);
    s->rangeHi = mk(idx + 500, hi);
}

// --- positions (FUN_18013c630 / FUN_18013c8c0 interpolated; FUN_18013c030 / FUN_18013c4c0) --
// lastTickPos: a null entity reads 0 (0x18013c817). yaw (acc 2 +0x38): null -> 0.
static double lastX(JNIEnv* env, jobject e) { return e ? env->GetDoubleField(e, g_game.fLastTickPosX) : 0.0; }
static double lastZ(JNIEnv* env, jobject e) { return e ? env->GetDoubleField(e, g_game.fLastTickPosZ) : 0.0; }
// FUN_18013c030 / FUN_18013c4c0: version >= 0x23 (0x18013c045 `cmp [ver], 0x23; jl`) reads
// the position Vec3 (acc 2 +0x178, CallObjectMethod) and its x / z (acc 14 +0x10 / +0x20);
// below, the legacy fields acc 2 +0x20 / +0x30, a null entity reading 0 (0x18013c141).
// RECON: the >= 0x23 path is null-checked; the original calls through unchecked.
static double posComp(JNIEnv* env, jobject e, jfieldID legacy, int vecOff) {
    if (!e) return 0.0;
    if (g_api.version() >= 0x23) {
        jobject v = env->CallObjectMethod(e, g_api.m(2, 0x178));
        const double r = v ? env->GetDoubleField(v, g_api.f(14, vecOff)) : 0.0;
        if (v) env->DeleteLocalRef(v);   // RECON: the original leaks this local
        return r;
    }
    return env->GetDoubleField(e, legacy);
}
static double posX (JNIEnv* env, jobject e) { return posComp(env, e, g_game.fPosX, 0x10); }
static double posZ (JNIEnv* env, jobject e) { return posComp(env, e, g_game.fPosZ, 0x20); }
static float  yawOf(JNIEnv* env, jobject e) { return e ? env->GetFloatField(e, g_game.fRotationYaw) : 0.f; }

// --- friends ---------------------------------------------------------------------------
// FUN_180102ff0: the entity's name into a zeroed 0x100 char buffer --
//   version >= 0x1a (0x180103029): Entity acc 2 +0x118 (the name text component, null entity
//     -> null) then acc 31 +0x10 on it (its string); GetStringUTFLength + GetStringUTFChars,
//     memcpy, NUL;
//   below: FUN_18013bdc0, Entity acc 2 +0x100 getName (null entity -> null), same copy --
// then FUN_180102ec0: NewStringUTF(buffer) -> StringUtils.stripControlCodes (acc 1 +0x10) ->
// GetStringUTFChars -> CRT tolower in place -> strcmp against each friend.
// RECON: the original copies unbounded into the 0x100 buffer and calls through null name /
// string objects; here a missing name is the empty string.
static std::string utfString(JNIEnv* env, jobject s) {
    if (!s) return std::string();
    const char* utf = env->GetStringUTFChars(static_cast<jstring>(s), nullptr);
    std::string r(utf ? utf : "");
    if (utf) env->ReleaseStringUTFChars(static_cast<jstring>(s), utf);
    return r;
}
bool isFriend(JNIEnv* env, jobject entity) {
    std::string buf;
    if (g_api.version() >= 0x1a) {
        JniRef text(env, entity ? env->CallObjectMethod(entity, g_game.mEntityNameText) : nullptr);
        JniRef str(env, text.isNull() ? nullptr : env->CallObjectMethod(text.get(), g_game.mTextToString));
        buf = utfString(env, str.get());
    } else {
        JniRef name(env, entity ? env->CallObjectMethod(entity, g_game.mGetName) : nullptr);
        buf = utfString(env, name.get());
    }
    // the buffer is a C string: NewStringUTF stops at the first NUL
    jstring in = env->NewStringUTF(buf.c_str());
    JniRef clean(env, env->CallStaticObjectMethod(g_game.cStringUtils,
                                                  g_game.mStripControlCodes, in));
    if (in) env->DeleteLocalRef(in);   // RECON: the original leaks this local
    if (clean.isNull()) return false;   // RECON: null guard
    std::string n = utfString(env, clean.get());
    n = n.c_str();                                           // strcmp semantics
    std::transform(n.begin(), n.end(), n.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const std::string& f : g_friends)
        if (std::strcmp(n.c_str(), f.c_str()) == 0) return true;
    return false;
}

// --- angles ----------------------------------------------------------------------------
// Both FUN_1800fd950 and FUN_1800fd9c0 first call FUN_18015fab0 (RenderState::refreshCamera).
// Positions are render-interpolated (FUN_18013c630 / FUN_18013c8c0):
// (pos - lastTickPos) * partialTicks + lastTickPos, partialTicks = mc.timer (acc 0 +0x88 ->
// acc 50 +0x10).
static float partialTicks(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return 0.f;   // RECON: null guard
    JniRef timer(env, env->GetObjectField(mc.get(), g_api.f(0, 0x88)));
    return timer.isNull() ? 0.f : env->GetFloatField(timer.get(), g_api.f(50, 0x10));   // RECON: null guard
}
// Each call reads partialTicks itself (0x18013c683..0x18013c771), then lastTickPos twice (the
// value added and the value subtracted, 0x18013c83a / 0x18013c867), then pos: (pos - l2) * pt + l1.
static double interpX(JNIEnv* env, jobject e) {
    const float pt = partialTicks(env);
    const double l1 = lastX(env, e), l2 = lastX(env, e);
    return (posX(env, e) - l2) * static_cast<double>(pt) + l1;
}
static double interpZ(JNIEnv* env, jobject e) {
    const float pt = partialTicks(env);
    const double l1 = lastZ(env, e), l2 = lastZ(env, e);
    return (posZ(env, e) - l2) * static_cast<double>(pt) + l1;
}

double yawDelta(JNIEnv* env, jobject from, double x, double z) {
    RenderState::instance().refreshCamera(env);                    // FUN_18015fab0
    const double ix = interpX(env, from);                          // 0x1800fda06
    const double iz = interpZ(env, from);                          // 0x1800fda12
    const double dx = x - ix;
    const double dz = z - iz;
    double yaw = 0.0;
    // Branch structure from 0x1800fda25..0x1800fdab7 (atan, not atan2): dz > 0 needs
    // dx > 0 || dx < 0 (comisd ja / jbe), so a NaN dx falls through to yaw 0.
    if (dz > 0.0 && (dx > 0.0 || dx < 0.0)) {
        yaw = -std::atan(dx / dz) * 180.0 / kPi;
    } else if (dz < 0.0) {
        if (dx > 0.0)      yaw = std::atan(dz / dx) * 180.0 / kPi - 90.0;
        else if (dx < 0.0) yaw = std::atan(dz / dx) * 180.0 / kPi + 90.0;
    }
    double d = std::fmod(std::fabs(yaw - yawOf(env, from)), 360.0);
    if (d > 180.0) d = 360.0 - d;
    return d;
}

double angleTo(JNIEnv* env, jobject from, jobject to) {
    RenderState::instance().refreshCamera(env);                    // FUN_18015fab0
    const double z = interpZ(env, to);                             // Z first, 0x1800fd98a
    const double x = interpX(env, to);                             // 0x1800fd995
    return yawDelta(env, from, x, z);
}

double lookOffset(const JniRef& a, const JniRef& b) {
    JNIEnv* env = a.env();
    const float dist = a.isNull() ? 0.0f : distanceToEntity(env, a.get(), b.get());
    // yaw + 90 is a FLOAT add (addss 90.0f, 0x1800fd772), then widened: / 180 * pi. Yaw is read
    // twice (GetFloatField at 0x1800fd76b for cos, 0x1800fd7be for sin); with a null entity
    // the second read is skipped and the value is 0 (xorps xmm6 at 0x1800fd701), as here.
    const float yaw1 = a.isNull() ? 0.0f : yawOf(env, a.get());
    const double cosTerm = std::cos(static_cast<double>(yaw1 + 90.0f) / 180.0 * kPi) * dist;
    const float yaw2 = a.isNull() ? 0.0f : yawOf(env, a.get());
    const double px = posX(env, a.get()) + cosTerm;
    const double pz = posZ(env, a.get()) + std::sin(static_cast<double>(yaw2 + 90.0f) / 180.0 * kPi) * dist;
    // b is read Z first, then X (0x1800fd814 / 0x1800fd81f); sum is (dx^2 + 0.0) + dz^2.
    const double bz = posZ(env, b.get());
    const double bx = posX(env, b.get());
    const double dx = px - bx, dz = pz - bz;
    return std::sqrt((dx * dx + 0.0) + dz * dz);
}

float distanceToEntity(JNIEnv* env, jobject a, jobject b) {
    return env->CallFloatMethod(a, g_game.mGetDistanceToEntity, b);
}

// FUN_1800f7c10(out, env, reach, expand = 0); the player argument is unused (the query reads
// the local player itself). Legacy versions only, see modules/Raytrace.cpp.
jobject pointedEntity(JNIEnv* env, jobject, double reach) { return pointedEntityQuery(env, reach, 0.f); }

// --- colour (FUN_1800f0a90) and the visual taxonomy (FUN_1800e90f0 / FUN_1800217d0) -------
Hsva readColor(const Setting& c) { return {c.h, c.s, c.v, c.a}; }

void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    const float chroma = v * s;
    const float sector = static_cast<float>(std::fmod(h / 60.0, 6.0));
    const float x = static_cast<float>((1.0 - std::fabs(std::fmod(sector, 2.0) - 1.0)) * chroma);
    const float m = v - chroma;
    float rr = 0, gg = 0, bb = 0;
    if      (!(sector < 0) && !(sector >= 1)) { rr = chroma; gg = x; }   // NaN lands here as in FUN_1800f0a90 (V3_review.md)
    else if (sector >= 1 && sector < 2) { rr = x; gg = chroma; }    // FUN_1800f0a90: sector < 0
    else if (sector >= 2 && sector < 3) { gg = chroma; bb = x; }    // falls through to (m,m,m)
    else if (sector >= 3 && sector < 4) { gg = x; bb = chroma; }
    else if (sector >= 4 && sector < 5) { rr = x; bb = chroma; }
    else if (sector >= 5 && sector < 6) { rr = chroma; bb = x; }
    r = rr + m; g = gg + m; b = bb + m;
}

EntityKind classifyEntity(JNIEnv* env, const JniRef& e, const JniRef& player,
                          bool invisibles, bool players, bool mobs, bool animals) {
    if (env->IsSameObject(e.get(), player.get())) return EntityKind::Skip;
    // getFlag(5) only for a non-null entity (0x1800e9233)
    if (!invisibles && e.get() && env->CallBooleanMethod(e.get(), g_game.mGetFlag, 5))
        return EntityKind::Skip;
    auto is = [&](int off) { return env->IsInstanceOf(e.get(), g_game.cls(off)) == JNI_TRUE; };
    // FUN_1800e90f0 / FUN_1800217d0: the Players match does NOT return. It takes the player
    // colour and sets the result flag, then the mob / animal tests still run and, when they
    // match, overwrite the colour (0x1800e9256..0x1800e9476; ESP 0x180021987..0x180021c63).
    // mob = Mob|Slime|Dragon|Ghast; animal = Animal|Creature, accepted only when the entity
    // is not a mob (EntityMob extends EntityCreature in 1.8.9).
    const bool isPlayer = players && is(kOtherPlayer);
    const bool mob = is(kMob) || is(kSlime) || is(kDragon) || is(kGhast);
    const bool animal = is(kAnimal) || is(kCreature);
    if (mobs && mob) return EntityKind::Mob;
    if (animals && !mob && animal) return EntityKind::Animal;
    return isPlayer ? EntityKind::Player : EntityKind::Skip;
}

// FUN_1800e90f0 (Tracers): the player is fetched afresh from mc inside the classifier
// (GetObjectField acc 0 +0x18, 0x1800e913e) and used for the IsSameObject at 0x1800e91a5.
EntityKind classifyEntityMc(JNIEnv* env, const JniRef& e, jobject mc,
                            bool invisibles, bool players, bool mobs, bool animals) {
    JniRef player(env, env->GetObjectField(mc, g_api.f(0, 0x18)));   // local ref kept, as the holder does
    return classifyEntity(env, e, player, invisibles, players, mobs, animals);
}

// RECON (unload safety) -- see Helpers.h.
namespace {
SRWLOCK g_threadLock = SRWLOCK_INIT;
std::vector<HANDLE> g_threads;          // duplicated handles, closed once waited on
}

void* trackedThread(unsigned long (__stdcall* fn)(void*), void* arg) {
    HANDLE h = CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(fn), arg, 0, nullptr);
    if (!h) return nullptr;
    HANDLE dup = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, SYNCHRONIZE, FALSE, 0)) {
        AcquireSRWLockExclusive(&g_threadLock);
        // Drop handles of threads that have already finished.
        for (size_t i = 0; i < g_threads.size();) {
            if (WaitForSingleObject(g_threads[i], 0) == WAIT_OBJECT_0) {
                CloseHandle(g_threads[i]);
                g_threads[i] = g_threads.back();
                g_threads.pop_back();
            } else ++i;
        }
        g_threads.push_back(dup);
        ReleaseSRWLockExclusive(&g_threadLock);
    }
    return h;
}

bool waitTrackedThreads(unsigned long timeoutMs) {
    const ULONGLONG end = GetTickCount64() + timeoutMs;
    for (;;) {
        AcquireSRWLockExclusive(&g_threadLock);
        bool alive = false;
        for (size_t i = 0; i < g_threads.size();) {
            if (WaitForSingleObject(g_threads[i], 0) == WAIT_OBJECT_0) {
                CloseHandle(g_threads[i]);
                g_threads[i] = g_threads.back();
                g_threads.pop_back();
            } else { alive = true; ++i; }
        }
        ReleaseSRWLockExclusive(&g_threadLock);
        if (!alive) return true;
        if (GetTickCount64() >= end) return false;
        Sleep(10);
    }
}

} // namespace payload
