// See Raytrace.h. Accessor ids are app+0x40 indices/slots (generated/ApiTable.inc).
#include "Raytrace.h"
#include "../Api.h"
#include "ClickerBase.h"   // keyCodeOf = FUN_18013b290
#include <windows.h>
#include <cmath>

namespace payload {

namespace {

struct V3 { double x = 0, y = 0, z = 0; };

// Accessor indices (app+0x40 / 8)
constexpr int kMc = 0, kKeyBinding = 9, kEntity = 2, kLiving = 3, kWorld = 10, kController = 12,
              kMop = 13, kVec = 14, kRenderer = 15, kAabb = 16, kBlockPos = 18, kMopType = 19,
              kSettings = 22;

// FUN_1800ef370(env, [acc 0 +8]+0x60, acc 0 +0xd0) at 0x1800f55ff / 0x1800f3cdb / 0x1800f298e /
// 0x1800f66af / 0x1800f7ce3: the static getter through the accessor table.
jobject mcInstance(JNIEnv* env) {
    return env->CallStaticObjectMethod(g_api.accClass(kMc), g_api.m(kMc, 0xd0));
}
jobject getObj(JNIEnv* env, jobject o, int acc, int slot) {
    return o ? env->GetObjectField(o, g_api.f(acc, slot)) : nullptr;
}
double getD(JNIEnv* env, jobject o, int acc, int slot) {
    return env->GetDoubleField(o, g_api.f(acc, slot));
}
// Vec3 read z, y, x by INLINE GetDoubleField +0x20/+0x18/+0x10 (0x1800f44df.., 0x1800f4b20..,
// 0x1800f6d23.., 0x1800f84da.., and inside FUN_18016bbc0). Not a mirror of one original function;
// FUN_1800f5530 calls the wrappers FUN_18016bda0 / bd70 / bd40 instead (vecZ / vecY / vecX below).
V3 vecZYX(JNIEnv* env, jobject v) {
    V3 r;
    r.z = getD(env, v, kVec, 0x20);
    r.y = getD(env, v, kVec, 0x18);
    r.x = getD(env, v, kVec, 0x10);
    return r;
}
// FUN_18016bbc0 builds through the Vec3 ctor row: NewObject([acc 14 +8]+0x60, acc 14 +0x40)
// (0x18016bcae / 0x18016bcb2 / 0x18016bcba).
jobject newVec(JNIEnv* env, const V3& p) {
    return env->NewObject(g_api.accClass(kVec), g_api.m(kVec, 0x40), p.x, p.y, p.z);
}
// FUN_18016bbc0: v.addVector(dx, dy, dz). Reads v.z, v.y, v.x from the Java object
// (0x18016bc1e / 0x18016bc46 / 0x18016bc6e), then NewObject(d + v) (0x18016bcba).
jobject addVector(JNIEnv* env, jobject v, double dx, double dy, double dz) {
    const V3 p = vecZYX(env, v);
    return newVec(env, {dx + p.x, dy + p.y, dz + p.z});
}
// FUN_18016ba50(a, b): reads b.x, a.x, b.y, a.y, b.z, a.z from the Java objects
// (0x18016ba8e..0x18016bb5a). The sum is built in double ((dy^2 + dx^2) + dz^2), then narrowed
// and rooted in FLOAT: cvtsd2ss / sqrtss / cvtps2pd at 0x18016bb81..0x18016bb91.
double distObj(JNIEnv* env, jobject a, jobject b) {
    double dx = getD(env, b, kVec, 0x10);
    dx -= getD(env, a, kVec, 0x10);
    double dy = getD(env, b, kVec, 0x18);
    dy -= getD(env, a, kVec, 0x18);
    double dz = getD(env, b, kVec, 0x20);
    dz -= getD(env, a, kVec, 0x20);
    const double s = (dy * dy + dx * dx) + dz * dz;
    return static_cast<double>(std::sqrt(static_cast<float>(s)));
}
struct Box { double x0, y0, z0, x1, y1, z1; };
Box box(JNIEnv* env, jobject bb) {
    auto d = [&](int s) { return env->GetDoubleField(bb, g_api.f(kAabb, s)); };
    Box b;
    b.x0 = d(0x10); b.y0 = d(0x18); b.z0 = d(0x20);
    b.x1 = d(0x28); b.y1 = d(0x30); b.z1 = d(0x38);
    return b;
}
// The AABB ctor row: NewObject([acc 16 +8]+0x60, acc 16 +0xa0) (0x180168930 / 0x180168938,
// 0x180168b55 / 0x180168b5e).
jobject newBox(JNIEnv* env, const Box& b) {
    return env->NewObject(g_api.accClass(kAabb), g_api.m(kAabb, 0xa0), b.x0, b.y0, b.z0, b.x1, b.y1, b.z1);
}
// FUN_1801687e0: `0 > d` -> min += d, else `d > 0` -> max += d (comisd/jbe pairs at
// 0x1801688e7..0x18016892c); a zero or NaN component adds nothing.
Box addCoord(Box b, const V3& d) {
    if (d.x < 0) b.x0 += d.x; else if (d.x > 0) b.x1 += d.x;
    if (d.y < 0) b.y0 += d.y; else if (d.y > 0) b.y1 += d.y;
    if (d.z < 0) b.z0 += d.z; else if (d.z > 0) b.z1 += d.z;
    return b;
}
// FUN_180168a40(x, y, z): min - (x, y, z), max + (x, y, z) (0x180168add..0x180168b59).
Box grow(const Box& b, double x, double y, double z) {
    return {b.x0 - x, b.y0 - y, b.z0 - z, b.x1 + x, b.y1 + y, b.z1 + z};
}
// FUN_1801687e0(bb, dx, dy, dz): when acc 16 +0x40 is bound (test r8 at 0x18016883f) the Java
// method is called instead, CallObjectMethodV(bb, +0x40, dx, dy, dz) (0x1801689ad); otherwise
// the six fields are read and a new AABB is built (0x18016896d).
jobject addCoordObj(JNIEnv* env, jobject bb, double dx, double dy, double dz) {
    if (const jmethodID m = g_api.m(kAabb, 0x40)) return env->CallObjectMethod(bb, m, dx, dy, dz);
    return newBox(env, addCoord(box(env, bb), {dx, dy, dz}));
}
// FUN_180168a40(bb, x, y, z): acc 16 +0x48 bound (0x180168aa2) -> CallObjectMethodV(bb, +0x48,
// x, y, z) (0x180168bd2); otherwise fields + new AABB (0x180168b95).
jobject growObj(JNIEnv* env, jobject bb, double x, double y, double z) {
    if (const jmethodID m = g_api.m(kAabb, 0x48)) return env->CallObjectMethod(bb, m, x, y, z);
    return newBox(env, grow(box(env, bb), x, y, z));
}
// FUN_180168c60(bb, a, b): DAT_1802d6f50 >= 0x1a -> null (0x180168c67..0x180168c7c); else
// bb.calculateIntercept(a, b) through acc 16 +0x50 (0x180168cc2).
jobject calcIntercept(JNIEnv* env, jobject bb, jobject a, jobject b) {
    if (g_api.version() >= 0x1a) return nullptr;   // DAT_1802d6f50
    return env->CallObjectMethod(bb, g_api.m(kAabb, 0x50), a, b);
}
// FUN_180168d30(bb, v): DAT_1802d6f50 >= 0x1a -> false (0x180168d3a / 0x180168d49); else six
// strict compares, each pair read v-field first, then the box field, short-circuiting
// (0x180168d79..0x180168f62).
bool insideObj(JNIEnv* env, jobject bb, jobject v) {
    if (g_api.version() >= 0x1a) return false;     // DAT_1802d6f50
    auto lo = [&](int vs, int bs) { const double a = getD(env, v, kVec, vs); return a > getD(env, bb, kAabb, bs); };
    auto hi = [&](int vs, int bs) { const double a = getD(env, v, kVec, vs); return getD(env, bb, kAabb, bs) > a; };
    return lo(0x10, 0x10) && hi(0x10, 0x28) && lo(0x18, 0x18) && hi(0x18, 0x30) &&
           lo(0x20, 0x20) && hi(0x20, 0x38);
}
// FUN_18013f2b0 (both block picks of FUN_1800f5530, 0x1800f5856 / 0x1800f5903): DAT_1802d6f50
// < 0x1a -> acc 3 +0x20 (d, (double)1.0f); else acc 3 +0x28 (d, (double)1.0f, 0).
// FUN_1800f3c50 / FUN_1800f6640 / FUN_1800f7c10 carry inline copies of it, translated in place.
jobject pick(JNIEnv* env, jobject view, double d) {
    if (g_api.version() < 0x1a) return env->CallObjectMethod(view, g_api.m(kLiving, 0x20), d, 1.0f);
    return env->CallObjectMethod(view, g_api.m(kLiving, 0x28), d, 1.0f, JNI_FALSE);
}
// FUN_18013f430: getLook(pt). On version 0xf an instance of class-table +0x58 (the client
// player) is called NON-virtually through class-table +0x40 (IsInstanceOf at 0x18013f474,
// CallNonvirtualObjectMethodV via FUN_1801409a0 at 0x18013f4b0); everything else virtually.
jobject getLook(JNIEnv* env, jobject e, float pt) {
    // version: DAT_1802d6f50 (0x18013f43c)
    if (g_api.version() == 0xf && env->IsInstanceOf(e, g_api.cls(0x58)))
        return env->CallNonvirtualObjectMethod(e, g_api.cls(0x40), g_api.m(kLiving, 0x38),
                                               static_cast<double>(pt));
    return env->CallObjectMethod(e, g_api.m(kLiving, 0x38), static_cast<double>(pt));
}
// FUN_180143da0(world, view, area): world.getEntitiesWithinAABBExcludingEntity through acc 10
// +0x28; DAT_1802d6f50 >= 0x1a passes a third, null argument (0x180143da9 / 0x180143de1).
// Called by FUN_1800f5530 (0x1800f5a8a); FUN_1800f7c10 has an inline copy (0x1800f85fe).
jobject getEntities(JNIEnv* env, jobject world, jobject view, jobject area) {
    return g_api.version() < 0x1a
        ? env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area)
        : env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area, static_cast<jobject>(nullptr));
}
// FUN_18013bd70 (0x1800f5d85 / 0x1800f90b1): canRiderInteract. False without a call when
// DAT_1802d6f01 (vanilla, ctx+0x54) is set (0x18013bd74) or the entity is null (0x18013bd93);
// else acc 2 +0xf8 through FUN_1800edb80 (0x18013bdaa).
bool canRiderInteract(JNIEnv* env, jobject e) {
    if (g_api.vanilla() || !e) return false;
    return env->CallBooleanMethod(e, g_api.m(kEntity, 0xf8)) != JNI_FALSE;
}

// --- one-call wrappers of the original (R3_wrappers.md) ---------------------------------------
// Each returns, in the original, a fresh 0x20 global-ref holder (vtable 0x1801d4e70); here the
// frame-local jobject (holders are not modelled, see R_raytrace_review.md). The null tests are the
// wrappers' own: only FUN_18013bbe0 / FUN_18013bc90 / FUN_18013bd40 / FUN_18013cb50 test the
// object; every other one hands it to JNI untested.

// FUN_18013bbe0: holder ref null -> null; else GetObjectField(e, acc 2 +0x10) (boundingBox).
jobject boundingBox(JNIEnv* env, jobject e) {
    return e ? env->GetObjectField(e, g_api.f(kEntity, 0x10)) : nullptr;
}
// FUN_18013bc90: holder ref null -> null; else GetObjectField(e, acc 2 +0x18) (ridingEntity).
jobject ridingEntity(JNIEnv* env, jobject e) {
    return e ? env->GetObjectField(e, g_api.f(kEntity, 0x18)) : nullptr;
}
// FUN_18013bd40: holder ref null -> 0.0f (xorps xmm0 at 0x18013bd58); else tail call to
// FUN_1800edbb0 = CallFloatMethodV(e, acc 2 +0xf0) (getCollisionBorderSize).
float collisionBorder(JNIEnv* env, jobject e) {
    if (!e) return 0.0f;
    return env->CallFloatMethod(e, g_api.m(kEntity, 0xf0));
}
// FUN_18013cb50: holder ref null -> 0 (0x18013cb5c); else GetIntField(e, acc 2 +0x48)
// (vtable +0x320, entityId).
int entityId(JNIEnv* env, jobject e) {
    if (!e) return 0;
    return env->GetIntField(e, g_api.f(kEntity, 0x48));
}
// FUN_18016af90: GetObjectField(mop, acc 13 +0x10) (hitVec). No null test.
jobject hitVec(JNIEnv* env, jobject mop) {
    return env->GetObjectField(mop, g_api.f(kMop, 0x10));
}
// FUN_180172430(a, b): IsSameObject(a.ref, b.ref) (vtable +0xc0) != 0.
bool isSameObject(JNIEnv* env, jobject a, jobject b) {
    return env->IsSameObject(a, b) != JNI_FALSE;
}
// FUN_180135bf0(record, env, obj): IsInstanceOf(obj, record+0x60) (vtable +0x100); the record is
// [app+0x38]+off (0x1800f61df / 0x1800f61e3), i.e. g_api.cls(off). No null test.
bool isInstanceOf(JNIEnv* env, jobject obj, int clsOff) {
    return env->IsInstanceOf(obj, g_api.cls(clsOff)) != JNI_FALSE;
}
// FUN_18013f380(view, pt): CallObjectMethodV(view, acc 3 +0x30, (double)pt) through FUN_18000acd0
// (cvtss2sd at 0x18013f396) (getPositionEyes). No null test.
jobject eyePosition(JNIEnv* env, jobject view, float pt) {
    return env->CallObjectMethod(view, g_api.m(kLiving, 0x30), static_cast<double>(pt));
}
// FUN_18016bda0 / FUN_18016bd70 / FUN_18016bd40: GetDoubleField(v, acc 14 +0x20 / +0x18 / +0x10)
// (vtable +0x338, tail jumps). No null test.
double vecZ(JNIEnv* env, jobject v) { return env->GetDoubleField(v, g_api.f(kVec, 0x20)); }
double vecY(JNIEnv* env, jobject v) { return env->GetDoubleField(v, g_api.f(kVec, 0x18)); }
double vecX(JNIEnv* env, jobject v) { return env->GetDoubleField(v, g_api.f(kVec, 0x10)); }
// FUN_180139570: GetObjectField(mc, acc 0 +0x48) (entityRenderer). No null test.
jobject entityRenderer(JNIEnv* env, jobject mc) {
    return env->GetObjectField(mc, g_api.f(kMc, 0x48));
}
// FUN_1801394d0: GetObjectField(mc, acc 0 +0x40) (objectMouseOver). No null test.
jobject objectMouseOver(JNIEnv* env, jobject mc) {
    return env->GetObjectField(mc, g_api.f(kMc, 0x40));
}
// FUN_1801394a0(mc, v): SetObjectField(mc, acc 0 +0x40, v) (objectMouseOver). No null test.
void setObjectMouseOver(JNIEnv* env, jobject mc, jobject v) {
    env->SetObjectField(mc, g_api.f(kMc, 0x40), v);
}
// FUN_180139470(mc, v): SetObjectField(mc, acc 0 +0x38, v) (mc.pointedEntity). No null test.
void setPointedEntity(JNIEnv* env, jobject mc, jobject v) {
    env->SetObjectField(mc, g_api.f(kMc, 0x38), v);
}
// FUN_1800ee0a0(renderer, v): DAT_1802d6f50 > 0x22 -> a fresh Minecraft (FUN_1800ef370, acc 0
// +0xd0) takes SetObjectField(mc, acc 15 +0x10, v) and the renderer goes unused; else
// SetObjectField(renderer, acc 15 +0x10, v) (jmp at 0x1800ee205). No null test. The > 0x22
// branch is dead on FUN_1800f5530's legacy path (variant B: both version globals equal).
void setRendererPointedEntity(JNIEnv* env, jobject renderer, jobject v) {
    if (0x22 < g_api.version()) {                  // DAT_1802d6f50
        jobject mc = mcInstance(env);
        env->SetObjectField(mc, g_api.f(kRenderer, 0x10), v);
        return;
    }
    env->SetObjectField(renderer, g_api.f(kRenderer, 0x10), v);
}
// FUN_1800ede90(renderer): DAT_1802d6f50 > 0x22 -> GetObjectField(fresh Minecraft, acc 15 +0x10);
// else GetObjectField(renderer, acc 15 +0x10). No null test. The > 0x22 branch is dead on the
// legacy path, as above.
jobject rendererPointedEntity(JNIEnv* env, jobject renderer) {
    if (0x22 < g_api.version()) {                  // DAT_1802d6f50
        jobject mc = mcInstance(env);
        return env->GetObjectField(mc, g_api.f(kRenderer, 0x10));
    }
    return env->GetObjectField(renderer, g_api.f(kRenderer, 0x10));
}
// FUN_180169d50(v): NewObjectV([acc 18 +8]+0x60, acc 18 +0x10, v) through FUN_18000aca0
// (new BlockPos(Vec3)).
jobject newBlockPos(JNIEnv* env, jobject v) {
    return env->NewObject(g_api.accClass(kBlockPos), g_api.m(kBlockPos, 0x10), v);
}
// FUN_18016b3d0: GetStaticObjectField([acc 19 +8]+0x60, acc 19 +0x10) (vtable +0x488,
// MovingObjectType.MISS).
jobject mopTypeMiss(JNIEnv* env) {
    return env->GetStaticObjectField(g_api.accClass(kMopType), g_api.f(kMopType, 0x10));
}
// FUN_18016ae20(type, vec, facing, pos): NewObjectV([acc 13 +8]+0x60, acc 13 +0x20, type, vec,
// facing, pos) through FUN_18000aca0.
jobject newMop4(JNIEnv* env, jobject type, jobject vec, jobject facing, jobject pos) {
    return env->NewObject(g_api.accClass(kMop), g_api.m(kMop, 0x20), type, vec, facing, pos);
}
// FUN_18016aef0(entity, vec): NewObjectV([acc 13 +8]+0x60, acc 13 +0x28, entity, vec) through
// FUN_18000aca0.
jobject newMopEntity(JNIEnv* env, jobject entity, jobject vec) {
    return env->NewObject(g_api.accClass(kMop), g_api.m(kMop, 0x28), entity, vec);
}

// --- version > 0x19 (FUN_1800f3c50 / FUN_1800f6640 / FUN_1800f2900) ---------------------------
// 1.14-style GameRenderer.getMouseOver on top of a copy of ProjectileHelper.rayTraceEntities.

double sqDist(JNIEnv* env, jobject a, jobject b) {          // acc 14 +0x28 squareDistanceTo
    return env->CallDoubleMethod(a, g_api.m(kVec, 0x28), b);
}

// FUN_1800f2900(view, start, end, area, maxDistSq, expand) -> EntityRayTraceResult or null.
// Vanilla 1.14 rayTraceEntities with `expand` added to each candidate's border. The predicate
// is passed as null and tested inline (!isSpectator && canBeCollidedWith). Like 1.14 there is
// no canRiderInteract test. Audited against FUN_1800f2900 (slots, grow(border + expand),
// rayTrace/contains/orElse/isPresent/get, sqDist, lowest-riding compare, result ctor acc 75).
// The world is NOT a parameter: FUN_1800f2900 fetches Minecraft (0x1800f298e) and reads
// mc.world (0x1800f2a08) itself.
jobject rayTraceEntities(JNIEnv* env, jobject view, jobject start, jobject end,
                         jobject area, double d0, double expandBy) {
    jobject world = getObj(env, mcInstance(env), kMc, 0x20);
    jobject list = g_api.version() < 0x1a
        ? env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area)
        : env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area, static_cast<jobject>(nullptr));
    if (!list) return nullptr;   // RECON: iterator() is called on it untested
    jobject it = env->CallObjectMethod(list, g_api.m(72, 0x10));          // iterator()
    jobject hit = nullptr, at = nullptr;
    while (it && env->CallBooleanMethod(it, g_api.m(73, 0x10))) {        // hasNext (RECON: it guard)
        jobject e = env->CallObjectMethod(it, g_api.m(73, 0x18));        // next
        // RECON: the original calls isSpectator BEFORE the null test (0x1800f2d15, then
        // 0x1800f2d31); a null candidate is skipped here first.
        if (!e || env->CallBooleanMethod(e, g_api.m(kEntity, 0x160)) ||   // isSpectator
            !env->CallBooleanMethod(e, g_api.m(kEntity, 0xe8)))           // canBeCollidedWith
            continue;
        const float border = env->CallFloatMethod(e, g_api.m(kEntity, 0xf0));
        jobject bb = env->CallObjectMethod(getObj(env, e, kEntity, 0x10), g_api.m(kAabb, 0x70),
                                           static_cast<double>(border) + expandBy);   // grow(D)
        if (!bb) continue;   // RECON: no null test in the original
        jobject opt = env->CallObjectMethod(bb, g_api.m(kAabb, 0x78), start, end);   // rayTrace
        if (env->CallBooleanMethod(bb, g_api.m(kAabb, 0x80), start)) {             // contains
            // Unconditional in FUN_1800f2900: vanilla's `d0 >= 0` test is absent (the only
            // float compares are d1 < d0 at 0x1800f330d and the two d0 == 0.0).
            hit = e;
            at = env->CallObjectMethod(opt, g_api.m(74, 0x10), start);              // orElse
            d0 = 0.0;
        } else if (opt && env->CallBooleanMethod(opt, g_api.m(74, 0x18))) {         // isPresent (RECON: opt guard)
            jobject v = env->CallObjectMethod(opt, g_api.m(74, 0x20));              // get
            const double d1 = sqDist(env, start, v);
            if (d1 < d0 || d0 == 0.0) {
                // getLowestRidingEntity (acc 2 +0x158) of the candidate AND of the view entity,
                // both fetched here per candidate as in FUN_1800f2900.
                jobject lowest = env->CallObjectMethod(e, g_api.m(kEntity, 0x158));
                jobject lowestView = env->CallObjectMethod(view, g_api.m(kEntity, 0x158));
                if (env->IsSameObject(lowest, lowestView)) {
                    if (d0 == 0.0) { hit = e; at = v; }
                } else {
                    hit = e; at = v; d0 = d1;
                }
            }
        }
    }
    if (!hit) return nullptr;
    return env->NewObject(g_api.accClass(75), g_api.m(75, 0x10), hit, at);   // EntityRayTraceResult
}

// FUN_1800f3c50: PushLocalFrame(100) first (0x1800f3cb5), PopLocalFrame(NULL) last (0x1800f54fa).
int mouseOverModern(JNIEnv* env, double reach, float expandBy) {
    env->PushLocalFrame(100);
    const int ret = [&]() -> int {
    int id = 0;
    jobject mc = mcInstance(env);
    jobject view = getObj(env, mc, kMc, 0x28);
    jobject world = view ? getObj(env, mc, kMc, 0x20) : nullptr;
    jobject controller = world ? getObj(env, mc, kMc, 0x30) : nullptr;
    if (!controller) return 0;   // RECON: only view and world are null-tested (0x1800f3da3 / 0x1800f3e26)
    env->SetObjectField(mc, g_api.f(kMc, 0x38), nullptr);                       // pointedEntity (0x1800f3f18)
    const double blockReach = env->CallFloatMethod(controller, g_api.m(kController, 0x18));   // 0x1800f3f3a
    // Inline copy of FUN_18013f2b0 (cmp DAT_1802d6f50 at 0x1800f3f3f; 0x1800f3f89 / 0x1800f3fe5).
    jobject blockPick = g_api.version() < 0x1a
        ? env->CallObjectMethod(view, g_api.m(kLiving, 0x20), blockReach, 1.0)
        : env->CallObjectMethod(view, g_api.m(kLiving, 0x28), blockReach, 1.0, JNI_FALSE);
    env->SetObjectField(mc, g_api.f(kMc, 0x40), blockPick);                     // objectMouseOver (0x1800f405d)
    jobject eyes = env->CallObjectMethod(view, g_api.m(kLiving, 0x30), 1.0f);   // 0x1800f4088
    // `blockReach` is the value the first getBlockReachDistance returned: the "> 3" flag uses it
    // (comisd xmm6 at 0x1800f4109); d1 = reach * reach (0x1800f4110).
    const bool flag = 3.0 < blockReach;
    double dist = reach;
    double d1 = reach * reach;
    // mc.objectMouseOver is read only AFTER the eye-position call (0x1800f4088, then 0x1800f4131).
    jobject blockMop = getObj(env, mc, kMc, 0x40);                              // 0x1800f4131
    // The controller is asked AGAIN only when the block pick hit something (0x1800f4224, behind
    // the null test at 0x1800f41fd), and that second value feeds the far pick distance.
    if (blockMop) {
        const double blockReach2 = env->CallFloatMethod(controller, g_api.m(kController, 0x18));
        dist = blockReach2 + (reach - 3.0);                                     // 0x1800f4243 / 0x1800f425b
        // Inline copy of FUN_18013f2b0 (cmp at 0x1800f4229; 0x1800f427e / 0x1800f4290).
        jobject farMop = g_api.version() < 0x1a
            ? env->CallObjectMethod(view, g_api.m(kLiving, 0x20), dist, 1.0)
            : env->CallObjectMethod(view, g_api.m(kLiving, 0x28), dist, 1.0, JNI_FALSE);
        jobject hv = getObj(env, farMop, kMop, 0x10);              // hitVec (0x1800f4307)
        if (hv) d1 = sqDist(env, hv, eyes);   // RECON: hv null guard (called untested at 0x1800f4384)
    }
    jobject look = getLook(env, view, 1.0f);   // FUN_18013f430 (0x1800f4452)
    if (!look || !eyes) return 0;              // RECON: neither is null-tested in the original
    // look read z, y, x (0x1800f44df / 0x1800f450c / 0x1800f4539), then FUN_18016bbc0 reads the
    // eyes object itself and builds the end vector (0x1800f4563).
    const V3 l = vecZYX(env, look);
    jobject end = addVector(env, eyes, l.x * dist, l.y * dist, l.z * dist);
    jobject scaled = env->CallObjectMethod(look, g_api.m(kVec, 0x38), dist);                // scale (0x1800f45ee)
    jobject area = env->CallObjectMethod(getObj(env, view, kEntity, 0x10), g_api.m(kAabb, 0x60), scaled);   // 0x1800f4675 / 0x1800f46e7
    area = area ? env->CallObjectMethod(area, g_api.m(kAabb, 0x68), 1.0, 1.0, 1.0) : nullptr;  // grow 0x1800f4780 (RECON: guard)
    if (!area) return 0;   // RECON: area is passed on untested
    jobject entityResult = rayTraceEntities(env, view, eyes, end, area, d1, expandBy);   // 0x1800f4939
    if (!entityResult) return 0;                                                // 0x1800f49ac
    jobject entity = env->CallObjectMethod(entityResult, g_api.m(75, 0x18));    // getEntity (0x1800f49cc)
    // entityResult.hitVec, read once (0x1800f4a45)
    jobject hitVec = getObj(env, entityResult, kMop, 0x10);
    const double d2 = sqDist(env, eyes, hitVec);                                // 0x1800f4ada
    // comisd d2, reach^2 / jbe (0x1800f4aef): an unordered (NaN) d2 takes the hit branch.
    if (!flag || !(d2 > reach * reach)) {
        if (d2 < d1 || !getObj(env, mc, kMc, 0x40)) {
            env->SetObjectField(mc, g_api.f(kMc, 0x40), entityResult);
            // class table +0x48 / +0xe0, the second only when the first fails (0x1800f5028 /
            // jne 0x1800f5031, 0x1800f5057).
            if (env->IsInstanceOf(entity, g_api.cls(0x48)) || env->IsInstanceOf(entity, g_api.cls(0xe0))) {
                env->SetObjectField(mc, g_api.f(kMc, 0x38), entity);
                // A null entity passes IsInstanceOf; GetIntField is skipped then, id 0
                // (0x1800f5095 / 0x1800f509a).
                id = entity ? env->GetIntField(entity, g_api.f(kEntity, 0x48)) : 0;
            }
        }
    } else {
        // createMiss(hitVec, Direction.getFacingFromVector(look), new BlockPos(hitVec)), with the
        // hitVec read once for sqDist (0x1800f4a45) reused here (0x1800f4c2f / 0x1800f4cc1), and
        // the look read z, y, x (0x1800f4b20 / 0x1800f4b4b / 0x1800f4b76).
        const V3 lm = vecZYX(env, look);
        jobject facing = env->CallStaticObjectMethod(g_api.accClass(76), g_api.m(76, 0x10), lm.x, lm.y, lm.z);
        jobject pos = env->NewObject(g_api.accClass(kBlockPos), g_api.m(kBlockPos, 0x10), hitVec);
        env->SetObjectField(mc, g_api.f(kMc, 0x40),
                            env->CallStaticObjectMethod(g_api.accClass(77), g_api.m(77, 0x10), hitVec, facing, pos));
    }
    return id;
    }();
    env->PopLocalFrame(nullptr);
    return ret;
}

// FUN_1800f6640(out, env, reach, expand): the same search as FUN_1800f3c50; nothing is written
// and the block pick stays local. PushLocalFrame(100) first (0x1800f6689). Every exit pops with
// NULL: the miss paths at 0x1800f77d4 then `*out = 0` (0x1800f77dd); the hit path at 0x1800f781a,
// AFTER which a new holder takes NewGlobalRef of the entity holder's global ref (0x1800f7871) and
// is returned. The return value is therefore a GLOBAL ref (or null); the caller deletes it.
jobject pointedEntityModern(JNIEnv* env, double reach, float expandBy) {
    env->PushLocalFrame(100);
    jobject entity = nullptr;
    const bool found = [&]() -> bool {
    jobject mc = mcInstance(env);
    jobject view = getObj(env, mc, kMc, 0x28);
    jobject world = view ? getObj(env, mc, kMc, 0x20) : nullptr;
    jobject controller = world ? getObj(env, mc, kMc, 0x30) : nullptr;
    // RECON: only view and world are null-tested (0x1800f6783 / 0x1800f6808)
    if (!controller) return false;
    const double blockReach = env->CallFloatMethod(controller, g_api.m(kController, 0x18));   // 0x1800f68c4
    // Inline copy of FUN_18013f2b0 (cmp DAT_1802d6f50 at 0x1800f68c9; 0x1800f6917 / 0x1800f6929).
    jobject blockMop = g_api.version() < 0x1a
        ? env->CallObjectMethod(view, g_api.m(kLiving, 0x20), blockReach, 1.0)
        : env->CallObjectMethod(view, g_api.m(kLiving, 0x28), blockReach, 1.0, JNI_FALSE);
    jobject eyes = env->CallObjectMethod(view, g_api.m(kLiving, 0x30), 1.0f);   // 0x1800f69a1
    // The "> 3" flag uses the first getBlockReachDistance (comisd xmm6 at 0x1800f6a0a);
    // d1 = reach * reach (0x1800f6a15).
    const bool flag = 3.0 < blockReach;
    double dist = reach;
    double d1 = reach * reach;
    // The local pick is tested after the eye-position call (0x1800f6a1d); the controller is
    // asked AGAIN only when it hit something (0x1800f6a47), and that value feeds the far pick.
    if (blockMop) {
        const double blockReach2 = env->CallFloatMethod(controller, g_api.m(kController, 0x18));
        dist = blockReach2 + (reach - 3.0);                                     // 0x1800f6a66 / 0x1800f6a7e
        // Inline copy of FUN_18013f2b0 (cmp at 0x1800f6a4c; 0x1800f6aa1 / 0x1800f6ab3).
        jobject farMop = g_api.version() < 0x1a
            ? env->CallObjectMethod(view, g_api.m(kLiving, 0x20), dist, 1.0)
            : env->CallObjectMethod(view, g_api.m(kLiving, 0x28), dist, 1.0, JNI_FALSE);
        jobject hv = getObj(env, farMop, kMop, 0x10);              // hitVec (0x1800f6b27)
        if (hv) d1 = sqDist(env, hv, eyes);   // RECON: hv null guard (called untested at 0x1800f6bbd)
    }
    jobject look = getLook(env, view, 1.0f);   // FUN_18013f430 (0x1800f6c8b)
    if (!look || !eyes) return false;          // RECON: neither is null-tested in the original
    // look read z, y, x (0x1800f6d23 / 0x1800f6d4e / 0x1800f6d79), then FUN_18016bbc0 reads the
    // eyes object itself and builds the end vector (0x1800f6da3).
    const V3 l = vecZYX(env, look);
    jobject end = addVector(env, eyes, l.x * dist, l.y * dist, l.z * dist);
    jobject scaled = env->CallObjectMethod(look, g_api.m(kVec, 0x38), dist);                // scale (0x1800f6e4e)
    jobject area = env->CallObjectMethod(getObj(env, view, kEntity, 0x10), g_api.m(kAabb, 0x60), scaled);   // 0x1800f6ee7 / 0x1800f6f6d
    area = area ? env->CallObjectMethod(area, g_api.m(kAabb, 0x68), 1.0, 1.0, 1.0) : nullptr;  // grow 0x1800f701a (RECON: guard)
    if (!area) return false;   // RECON: area is passed on untested
    jobject entityResult = rayTraceEntities(env, view, eyes, end, area, d1, expandBy);   // 0x1800f71ec
    if (!entityResult) return false;                                            // 0x1800f727a
    // The original already holds the entity as a global ref (its holder, 0x1800f72e6).
    entity = env->CallObjectMethod(entityResult, g_api.m(75, 0x18));            // getEntity (0x1800f729a)
    // entityResult.hitVec, read once (0x1800f731c)
    jobject hitVec = getObj(env, entityResult, kMop, 0x10);
    const double d2 = sqDist(env, eyes, hitVec);                                // 0x1800f73a1
    // comisd d2, reach^2 / ja fail (0x1800f73b2): a NaN d2 does not fail here.
    if (flag && d2 > reach * reach) return false;
    // comisd d1, d2 / ja (0x1800f73b9), else the local pick's null test (0x1800f73c6).
    if (!(d2 < d1 || !blockMop)) return false;
    // class table +0x48 / +0xe0 (0x1800f73ef / jne 0x1800f73f7, 0x1800f7423).
    return env->IsInstanceOf(entity, g_api.cls(0x48)) || env->IsInstanceOf(entity, g_api.cls(0xe0));
    }();
    if (found) {
        // `ent` stands in for the entity holder and is dropped after the returned ref is taken
        // (0x1800f78f3).
        JniRef ent(env, entity);
        env->PopLocalFrame(nullptr);                 // 0x1800f781a
        // NewGlobalRef only for a non-null object (test rdx at 0x1800f7866).
        return ent.get() ? env->NewGlobalRef(ent.get()) : nullptr;   // 0x1800f7871
    }
    env->PopLocalFrame(nullptr);                     // 0x1800f77d4
    return nullptr;
}


} // namespace

bool useItemHeld(JNIEnv* env) {
    jobject mc = mcInstance(env);
    jobject key = getObj(env, getObj(env, mc, kMc, 0x50), kSettings, 0x58);   // keyBindUseItem
    if (!key) return false;   // RECON: FUN_1800fb7a0 passes it to FUN_18013b290 untested
    // FUN_18013b290: legacy int keyCode; modern goes through InputMappings (accessor 70)
    const int code = keyCodeOf(env, key);
    return (GetKeyState(code == -100 ? VK_LBUTTON : VK_RBUTTON) & 0x100) != 0;
}

// FUN_1800f5530(env, reach, expand).
int mouseOver(JNIEnv* env, double reach, float expandBy) {
    if (useItemHeld(env)) return 0;
    // `cmp DAT_1802d72d0, 0x1a; jl` (0x1800f558f): FUN_1800f3c50 is called directly and pushes
    // its own frame; FUN_1800f5530 pushes only on the legacy path (0x1800f55d9).
    // DAT_1802d72d0 = Api::version72d0 (stored at 0x18017192e, Entry.cpp, before any hook/event).
    if (g_api.version72d0() >= 0x1a) {             // FUN_1800f3c50
        // No ExceptionCheck/ExceptionClear anywhere in FUN_1800f3c50 / FUN_1800f5530 /
        // FUN_1800f6640 / FUN_1800f7c10: a pending exception is left for the caller.
        return mouseOverModern(env, reach, expandBy);
    }
    env->PushLocalFrame(100);
    int id = 0;
    jobject mc = mcInstance(env);
    jobject view = getObj(env, mc, kMc, 0x28);    // renderViewEntity
    jobject world = getObj(env, mc, kMc, 0x20);
    (void)getObj(env, mc, kMc, 0x30);   // read and unused (0x1800f575f)
    if (view && world) {
        setPointedEntity(env, mc, nullptr);                // FUN_180139470 (0x1800f5831), null holder
        setObjectMouseOver(env, mc, pick(env, view, 4.5)); // FUN_18013f2b0 0x1800f5856, FUN_1801394a0 0x1800f5877
        // The eye position stays a Java object (FUN_18013f380 at 0x1800f5887); its fields are
        // read only inside FUN_18016ba50 / FUN_18016bbc0 / FUN_180168d30.
        jobject eyes = eyePosition(env, view, 1.0f);
        // FUN_1800f5530 narrows the reach to float (fVar24 = (float)param_2) for the "> 3" flag,
        // the far block pick and the look-vector scaling; the double is kept as d1's start and
        // for the miss compare.
        const double rf = static_cast<float>(reach);
        const bool flag = rf > 3.0;
        double d1 = reach;
        if (objectMouseOver(env, mc)) {   // FUN_1801394d0 (0x1800f58ce), ref test 0x1800f58e4
            // The far block pick distance: (float)reach - 3.0f in FLOAT, then widened and + 4.5
            // (subss / cvtps2pd / addsd at 0x1800f58f0).
            jobject farMop = pick(env, view, static_cast<double>(static_cast<float>(reach) - 3.0f) + 4.5);   // FUN_18013f2b0 0x1800f5903
            // FUN_18016af90 (0x1800f5910) on the far pick untested. RECON guard: a null pick gives
            // a null hitVec here instead of GetObjectField(NULL).
            jobject farHv = farMop ? hitVec(env, farMop) : nullptr;
            d1 = distObj(env, farHv, eyes);   // FUN_18016ba50(hitVec, eyes) 0x1800f591b
        }
        // minsd 6.0, d (0x1800f5948): 6.0 < d ? 6.0 : d -- a NaN d passes through.
        const double d1c = 6.0 < d1 ? 6.0 : d1;
        jobject look = getLook(env, view, 1.0f);                           // FUN_18013f430
        // T6: look read z, y, x and the end vector built from it (0x1800f5971..0x1800f59ae)
        // BEFORE the renderer is read and nulled (0x1800f59e6 / 0x1800f59f2); then the view's
        // bounding box (0x1800f5a0b), the look read AGAIN z, y, x (0x1800f5a18..0x1800f5a3c),
        // addCoord, grow and the entity list.
        // FUN_18016bda0 / FUN_18016bd70 / FUN_18016bd40 (0x1800f5971 / 0x1800f5981 / 0x1800f5991).
        V3 l1;
        l1.z = vecZ(env, look);
        l1.y = vecY(env, look);
        l1.x = vecX(env, look);
        jobject end = addVector(env, eyes, l1.x * rf, l1.y * rf, l1.z * rf);
        // FUN_180139570 (0x1800f59e6), then FUN_1800ee0a0 with a null holder (0x1800f59f2).
        setRendererPointedEntity(env, entityRenderer(env, mc), nullptr);
        jobject viewBox = boundingBox(env, view);                          // FUN_18013bbe0 (0x1800f5a0b)
        // FUN_18016bda0 / bd70 / bd40 again (0x1800f5a18 / 0x1800f5a2a / 0x1800f5a3c).
        V3 l2;
        l2.z = vecZ(env, look);
        l2.y = vecY(env, look);
        l2.x = vecX(env, look);
        // The legacy search area: FUN_1801687e0 on the view's box, then FUN_180168a40(1.0, 1.0,
        // 1.0) on that result (0x1800f5a59 / 0x1800f5a76).
        jobject swept = addCoordObj(env, viewBox, l2.x * rf, l2.y * rf, l2.z * rf);
        jobject area = growObj(env, swept, 1.0, 1.0, 1.0);
        // `eyes` / `end` are the Java Vec3 objects held here (the original passes the eye-position
        // object itself to calculateIntercept / isVecInside / dist, 0x1800f5c03..0x1800f5d38).
        // `hit` is kept as the Java hitVec / eyes object, never copied. There is no local pointed
        // entity: every pointed-entity write re-reads mc.entityRenderer (FUN_180139570 at
        // 0x1800f5c51 / 0x1800f5dbc / 0x1800f5e00) before the setter (FUN_1800ee0a0).
        jobject hit = nullptr;
        double d2 = d1c;
        jobject list = getEntities(env, world, view, area);             // FUN_180143da0 (0x1800f5a8a)
        // List.size / List.get from the accessor table (acc 47 +0x20 / acc 17 +0x20); size is
        // re-read after every iteration (0x1800f5ae1 / 0x1800f5eb2).
        const jmethodID size = g_api.m(47, 0x20);
        const jmethodID get = g_api.m(17, 0x20);
        if (list)   // RECON: the original calls List.size on it untested
        for (int i = 0; i < env->CallIntMethod(list, size); ++i) {
            jobject e = env->CallObjectMethod(list, get, i);                       // 0x1800f5b29
            if (!e || !env->CallBooleanMethod(e, g_api.m(kEntity, 0xe8))) continue;   // canBeCollidedWith (0x1800f5b8d)
            // FUN_18013bd40 (0x1800f5b9e), then border + expand in float (addss at 0x1800f5bae).
            const float border = collisionBorder(env, e) + expandBy;
            // FUN_18013bbe0 (0x1800f5bb3), FUN_180168a40(bb, border, border, border) (0x1800f5bcf),
            // then FUN_180168c60(bb, eyes, end) (0x1800f5c03).
            jobject bb = growObj(env, boundingBox(env, e), border, border, border);
            jobject mop = calcIntercept(env, bb, eyes, end);
            if (insideObj(env, bb, eyes)) {                                        // 0x1800f5c25
                if (d2 >= 0.0) {   // comisd ja / ucomisd jp,jne (0x1800f5c32..0x1800f5c44)
                    // The renderer field is set BEFORE the hit vector is read (FUN_180139570 /
                    // FUN_1800ee0a0 at 0x1800f5c51 / 0x1800f5c5d, then FUN_18016af90 at
                    // 0x1800f5ca7); a null mop gives the eyes object (0x1800f5c71 / 0x1800f5c87).
                    setRendererPointedEntity(env, entityRenderer(env, mc), e);
                    hit = mop ? hitVec(env, mop) : eyes;
                    d2 = 0.0;                                                      // 0x1800f5d12
                }
            } else if (mop) {                                                      // 0x1800f5d1b
                jobject at = hitVec(env, mop);                                     // FUN_18016af90 (0x1800f5d2d)
                const double d3 = distObj(env, eyes, at);   // FUN_18016ba50(eyes, hitVec) 0x1800f5d38
                if (d3 < d2 || d2 == 0.0) {                                        // 0x1800f5d49..0x1800f5d5a
                    jobject riding = ridingEntity(env, view);                      // FUN_18013bc90 (0x1800f5d6c)
                    // IsSameObject(e, riding) runs even when ridingEntity is null (FUN_180172430
                    // at 0x1800f5d78: rcx = entity holder, rdx = riding holder).
                    const bool mount = isSameObject(env, e, riding) && !canRiderInteract(env, e);
                    if (mount) {
                        if (d2 == 0.0) {                                           // 0x1800f5da4
                            setRendererPointedEntity(env, entityRenderer(env, mc), e);   // 0x1800f5dbc / 0x1800f5dc8
                            hit = hitVec(env, mop);   // FUN_18016af90 again after the setter (0x1800f5ddd)
                        }
                    } else {
                        setRendererPointedEntity(env, entityRenderer(env, mc), e);       // 0x1800f5e00 / 0x1800f5e0c
                        hit = hitVec(env, mop);       // FUN_18016af90 again after the setter (0x1800f5e22)
                        d2 = d3;                                                   // 0x1800f5e3d
                    }
                }
            }
        }
        // Renderer (inline GetObjectField at 0x1800f5ee0) and its pointedEntity (FUN_1800ede90 at
        // 0x1800f5f65) are read again after the search; the miss test uses that field (0x1800f6007).
        jobject renderer = getObj(env, mc, kMc, 0x48);
        jobject pointed = rendererPointedEntity(env, renderer);
        // FUN_18016ba50(eyes, hit) at 0x1800f6023.
        if (g_api.version() > 0xd && pointed && flag && distObj(env, eyes, hit) > reach) {
            // The renderer is read again from mc for the setter (FUN_180139570 at 0x1800f603a,
            // FUN_1800ee0a0 with a null holder at 0x1800f6046).
            setRendererPointedEntity(env, entityRenderer(env, mc), nullptr);
            // BlockPos(hitVec) first (FUN_180169d50 at 0x1800f605f), then MovingObjectType.MISS
            // (FUN_18016b3d0 at 0x1800f6088), then the MovingObjectPosition (FUN_18016ae20 at
            // 0x1800f60a8: type, hit, null holder from FUN_1801723c0 at 0x1800f6071, pos).
            // All take the hit object itself (r8/r9 = rdi at 0x1800f6054 / 0x1800f609b).
            jobject pos = newBlockPos(env, hit);
            jobject miss = mopTypeMiss(env);
            jobject m = newMop4(env, miss, hit, static_cast<jobject>(nullptr), pos);   // facing = null
            setObjectMouseOver(env, mc, m);                                // FUN_1801394a0 (0x1800f60e6)
            // re-read: FUN_180139570 (0x1800f60f2), then FUN_1800ede90 (0x1800f60fe)
            pointed = rendererPointedEntity(env, entityRenderer(env, mc));
        }
        // comisd d1c, d2 / ja (0x1800f612e), else FUN_1801394d0 (0x1800f6150) and its isNull.
        const bool closer = d2 < d1c || !objectMouseOver(env, mc);
        if (pointed && closer) {
            id = entityId(env, pointed);                                   // FUN_18013cb50 (0x1800f6194)
            // FUN_18016aef0(pointed, hit) with the hit object itself (r9 = rdi at 0x1800f6199).
            jobject m = newMopEntity(env, pointed, hit);                   // 0x1800f61aa
            setObjectMouseOver(env, mc, m);                                // FUN_1801394a0 (0x1800f61cc)
            // FUN_180135bf0 (IsInstanceOf) with class table +0x48, then +0xe0 only when the first
            // fails (0x1800f61e7 / jne 0x1800f61ee, 0x1800f6209).
            if (isInstanceOf(env, pointed, 0x48) || isInstanceOf(env, pointed, 0xe0))
                setPointedEntity(env, mc, pointed);                        // FUN_180139470 (0x1800f6218)
        }
    }
    env->PopLocalFrame(nullptr);
    return id;
}

// FUN_1800f7c10(out, env, reach, expand). Returns a GLOBAL ref (or null), like the holder the
// original stores in *out; the caller must DeleteGlobalRef it.
jobject pointedEntityQuery(JNIEnv* env, double reach, float expandBy) {
    // `cmp DAT_1802d72d0, 0x1a; jl` (0x1800f7c4d): FUN_1800f6640 pushes and pops its own frame;
    // *out takes its holder as is (0x1800f7c7b..0x1800f7c81).
    if (g_api.version72d0() >= 0x1a) {             // FUN_1800f6640 (DAT_1802d72d0)
        return pointedEntityModern(env, reach, expandBy);
    }
    env->PushLocalFrame(100);                      // 0x1800f7cbd
    jobject result = nullptr;
    jobject mc = mcInstance(env);
    jobject view = getObj(env, mc, kMc, 0x28);
    jobject world = getObj(env, mc, kMc, 0x20);
    jobject controller = getObj(env, mc, kMc, 0x30);
    // RECON: controller guard -- FUN_1800f7c10 tests only view and world (0x1800f7eac /
    // 0x1800f7eb6) and calls getBlockReachDistance on the controller untested.
    if (view && world && controller) {
        const float blockReach = env->CallFloatMethod(controller, g_api.m(kController, 0x18));   // 0x1800f7f05
        // The block trace at blockReach is made and then discarded: an inline copy of
        // FUN_18013f2b0 (cmp DAT_1802d6f50 at 0x1800f7f0a; 0x1800f7f52 / 0x1800f7f6f).
        if (g_api.version() < 0x1a)
            env->CallObjectMethod(view, g_api.m(kLiving, 0x20), static_cast<double>(blockReach), 1.0);
        else
            env->CallObjectMethod(view, g_api.m(kLiving, 0x28), static_cast<double>(blockReach), 1.0, JNI_FALSE);
        jobject eyes = env->CallObjectMethod(view, g_api.m(kLiving, 0x30), 1.0f);   // 0x1800f7fed
        const float rf = static_cast<float>(reach);   // FUN_1800f7c10: fVar22 = (float)param_3
        const double rfd = rf;                        // cvtps2pd xmm9 (0x1800f842d / 0x1800f85ae)
        double d = reach;
        // The far pick depends ONLY on mc.objectMouseOver (acc 0 +0x40, read at 0x1800f8073)
        // being non-null (FUN_1800f7c10, the lVar11 test before LAB_1800f8144).
        if (getObj(env, mc, kMc, 0x40)) {
            // Far pick distance: (float)reach - 3.0f in FLOAT, then widened and + 4.5 (subss /
            // cvtps2pd / addsd at 0x1800f814f). Inline copy of FUN_18013f2b0 (cmp at
            // 0x1800f8144; 0x1800f8193 / 0x1800f81f4).
            const double farDist = static_cast<double>(rf - 3.0f) + 4.5;
            jobject farMop = g_api.version() < 0x1a
                ? env->CallObjectMethod(view, g_api.m(kLiving, 0x20), farDist, 1.0)
                : env->CallObjectMethod(view, g_api.m(kLiving, 0x28), farDist, 1.0, JNI_FALSE);
            d = distObj(env, getObj(env, farMop, kMop, 0x10), eyes);   // FUN_18016ba50(hitVec, eyes) 0x1800f82c8
        }
        // minsd 6.0, d (0x1800f8345): 6.0 < d ? 6.0 : d -- a NaN d passes through.
        const double dc = 6.0 < d ? 6.0 : d;
        jobject look = getLook(env, view, 1.0f);                           // FUN_18013f430 (0x1800f834d)
        // First look read y, x, z (0x1800f83d6 / 0x1800f83fe / 0x1800f8426), the end vector
        // (FUN_18016bbc0 at 0x1800f844e), the look read again z, y, x (0x1800f84da..0x1800f852a),
        // then the view's bounding box (0x1800f8560), addCoord, grow, the entity list.
        const double ly = getD(env, look, kVec, 0x18);
        const double lx = getD(env, look, kVec, 0x10);
        const double lz = getD(env, look, kVec, 0x20);
        jobject end = addVector(env, eyes, rfd * lx, rfd * ly, lz * rfd);
        const V3 l2 = vecZYX(env, look);
        jobject viewBox = getObj(env, view, kEntity, 0x10);
        // FUN_1801687e0 on the view's box, then FUN_180168a40(1.0, 1.0, 1.0) on that result
        // (0x1800f85de / 0x1800f85f9).
        jobject swept = addCoordObj(env, viewBox, rfd * l2.x, rfd * l2.y, rfd * l2.z);
        jobject area = growObj(env, swept, 1.0, 1.0, 1.0);
        // Inline copy of FUN_180143da0 (0x1800f85fe): DAT_1802d6f50 >= 0x1a passes a third, null
        // argument (0x1800f8653 / 0x1800f8671).
        jobject list = g_api.version() < 0x1a
            ? env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area)
            : env->CallObjectMethod(world, g_api.m(kWorld, 0x28), view, area, static_cast<jobject>(nullptr));
        // `eyes` / `end` are the Java Vec3 objects held here (the eye-position object itself goes
        // to calculateIntercept / isVecInside / dist, 0x1800f8a8a..0x1800f8f74). The pointed
        // entity is a LOCAL (no renderer writes in FUN_1800f7c10); `hit` is the Java hitVec /
        // eyes object, never copied.
        jobject pointed = nullptr, hit = nullptr;
        double d2 = dc;                                                    // movaps xmm7, xmm11 (0x1800f87c3)
        // List.size / List.get from the accessor table (acc 47 +0x20 / acc 17 +0x20); size is
        // re-read after every iteration (0x1800f87e9 / 0x1800f92a3).
        const jmethodID size = g_api.m(47, 0x20);
        const jmethodID get = g_api.m(17, 0x20);
        if (list)   // RECON: the original calls List.size on it untested
        for (int i = 0; i < env->CallIntMethod(list, size); ++i) {
            jobject e = env->CallObjectMethod(list, get, i);                       // 0x1800f8839
            // Entity.getFlag(5) on every non-null candidate, result discarded (FUN_1800edb80
            // acc 2 +0x120, r9d = 5, at 0x1800f88ac).
            if (e) env->CallBooleanMethod(e, g_api.m(kEntity, 0x120), 5);
            if (!e || !env->CallBooleanMethod(e, g_api.m(kEntity, 0xe8))) continue;   // canBeCollidedWith (0x1800f88d6)
            // FUN_1800edbb0 (0x1800f88ff), then expand + border in float (movaps xmm6, xmm12;
            // addss xmm6, xmm0 at 0x1800f8913).
            const float border = expandBy + env->CallFloatMethod(e, g_api.m(kEntity, 0xf0));
            // Inline bounding-box read (0x1800f8929), FUN_180168a40(bb, border, border, border)
            // (0x1800f89b0), then FUN_180168c60(bb, eyes, end) (0x1800f8a8a).
            jobject bb = growObj(env, getObj(env, e, kEntity, 0x10), border, border, border);
            jobject mop = calcIntercept(env, bb, eyes, end);
            if (insideObj(env, bb, eyes)) {                                        // 0x1800f8b04
                if (d2 >= 0.0) {   // comisd ja / ucomisd jp,jne (0x1800f8b11..0x1800f8b23)
                    // pointed holder assigned (0x1800f8b2e..0x1800f8b89) before the mop test
                    // (0x1800f8b99); a null mop gives the eyes object, else hitVec (0x1800f8c25).
                    pointed = e;
                    hit = mop ? getObj(env, mop, kMop, 0x10) : eyes;
                    d2 = 0.0;                                                      // 0x1800f8e6d
                }
            } else if (mop) {                                                      // 0x1800f8eed
                jobject at = getObj(env, mop, kMop, 0x10);                         // 0x1800f8f10
                const double d3 = distObj(env, eyes, at);   // FUN_18016ba50(eyes, hitVec) 0x1800f8f74
                if (d3 < d2 || d2 == 0.0) {                                        // 0x1800f8fcf..0x1800f8fe0
                    jobject riding = getObj(env, view, kEntity, 0x18);             // inline, 0x1800f9019
                    // IsSameObject runs even when ridingEntity is null (inline at 0x1800f90a3).
                    const bool mount = env->IsSameObject(e, riding) && !canRiderInteract(env, e);
                    if (mount) {
                        if (d2 == 0.0) {                                           // 0x1800f90d5
                            pointed = e;                                           // 0x1800f90f2 / 0x1800f90fe
                            hit = hitVec(env, mop);                                // FUN_18016af90 (0x1800f9115)
                        }
                    } else {
                        pointed = e;                                               // 0x1800f9163 / 0x1800f916f
                        hit = hitVec(env, mop);                                    // FUN_18016af90 (0x1800f9186)
                        d2 = d3;                                                   // 0x1800f91a4
                    }
                }
            }
        }
        (void)hit;   // not read after the loop in FUN_1800f7c10 (0x1800f92b7..0x1800f9367)
        // comisd dc, d2 / jbe (0x1800f92c2), the pointed holder's null test (0x1800f92e4), then
        // IsInstanceOf class table +0x48 / +0xe0 (0x1800f930c / jne 0x1800f9315, 0x1800f9338).
        // Hit: PopLocalFrame(NULL) (0x1800f9350), then *out = the pointed-entity holder
        // (0x1800f9367), whose global ref the original took when the entity was assigned in
        // the loop (FUN_1800fef80 / NewGlobalRef). The recon holds a local there, so the global
        // ref is taken here, before the pop.
        if (d2 < dc && pointed &&
            (env->IsInstanceOf(pointed, g_api.cls(0x48)) || env->IsInstanceOf(pointed, g_api.cls(0xe0))))
            result = env->NewGlobalRef(pointed);
    }
    env->PopLocalFrame(nullptr);                   // 0x1800f9350 / 0x1800f986c
    return result;                                 // miss: *out = 0 (0x1800f9882)
}

} // namespace payload
