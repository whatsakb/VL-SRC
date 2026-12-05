// Payload-side Scaffold -- reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0xe  (VERIFIED, PAYLOAD_UNDERSTANDING.md §14.2: idx multiset 0,1,2,3)
//   ctor        FUN_1800e29f0      vtable 0x1801dacd8
//   slot 1      FUN_1800e3d00  onEnableJni    -- roll the sneak delay
//   slot 6      FUN_1800e2c70  onLivingUpdate -- edge test + sneak key
//   slot 11     FUN_1800e38b0  onClientTick2  -- restore the user's own sneak state
//   slot 25     FUN_1800e2c30  scalar deleting destructor (nothing module-specific)
//   condition   FUN_1800e3d70  whitelist + look check
//
// Mechanism: this Scaffold does not place blocks. It holds the SNEAK key while the player is
// at a block edge (a horizontally shrunken copy of the bounding box, moved down one block and
// by the motion, collides with nothing), so the player's own right-click bridges safely
// ("sneak bridging"). Sneak is held for at least the rolled Sneak Delay after the edge.
#include "ItemFilters.h"
#include "Scaffold.h"
#include "../Api.h"
#include "../Helpers.h"
#include <chrono>

namespace payload {

namespace {

int64_t nowMs() {   // _Xtime_get_ticks() / 10000
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// FUN_18013b130(key, state) + FUN_18013b1f0(key). Legacy (<= 0x19): KeyBinding statics
// setKeyBindState(int, boolean) (accessor 9 +0x28) / onTick(int) (+0x30) with the keyCode
// (FUN_18013b290). Modern: the statics +0x38 / +0x40 take the KeyBinding's input key
// (accessor 9 +0x10).
void setKey(JNIEnv* env, jobject key, bool down) {
    // Each of FUN_18013b130 / FUN_18013b1f0 reads the key field itself, so it is read twice
    // (0x18013b130 and 0x18013b1f0 each do their own GetObjectField / FUN_18013b290).
    jclass kb = g_api.accClass(9);
    if (g_api.version() > 0x19) {
        jobject input = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x38), input, down ? JNI_TRUE : JNI_FALSE);
        if (input) env->DeleteLocalRef(input);
        input = env->GetObjectField(key, g_api.f(9, 0x10));
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x40), input);
        if (input) env->DeleteLocalRef(input);
    } else {
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x28), env->GetIntField(key, g_game.fKeyCode),
                                  down ? JNI_TRUE : JNI_FALSE);
        env->CallStaticVoidMethod(kb, g_api.m(9, 0x30), env->GetIntField(key, g_game.fKeyCode));
    }
}

// FUN_1800fa7f0 -- the shared held-item whitelist matcher, see ItemFilters.h.
bool heldItemAllowed(JNIEnv* env, jobject player, const Setting& whitelist) {
    return itemfilter::heldWhitelisted(env, player, whitelist);
}

// The edge test of FUN_1800e2c70:
//   box = player.boundingBox                    accessor 2 +0x10 (0xd: then AABB.copy +0x88)
//   box = FUN_180168a40(box, -0.2, 0, -0.2)     AABB +0x48 expand(x,y,z) when bound, else the
//                                               AABB ctor +0xa0 on (min - d, max + d)
//   box = offset(box, motionX, -1.0, motionZ)   < 0xe: AABB +0x98 getOffsetBoundingBox when
//                                               bound, else FUN_180169ba0 (+0x90 offset, or
//                                               the ctor +0xa0 on min + d / max + d)
//   FUN_180143f80(world, player, box):
//     < 0x1a  world.getCollidingBoundingBoxes(player, box) (World +0x50) .size() == 0
//     else    world +0x50 (stream) .iterator() (accessor 81 +0x10) .hasNext() == false
// List.size is accessor 47 +0x20.
//
// AABB fallback of FUN_180168a40 / FUN_180169ba0 when the method id is unbound: read the six
// double fields (accessor 16 +0x10..+0x38 = minX,minY,minZ,maxX,maxY,maxZ) and build a new
// AABB through the ctor +0xa0 (FUN_18000aca0 = NewObjectV on accessor 16's class).
jobject newBox(JNIEnv* env, jobject box, double lx, double ly, double lz,
               double hx, double hy, double hz) {
    const double minX = env->GetDoubleField(box, g_api.f(16, 0x10));
    const double minY = env->GetDoubleField(box, g_api.f(16, 0x18));
    const double minZ = env->GetDoubleField(box, g_api.f(16, 0x20));
    const double maxX = env->GetDoubleField(box, g_api.f(16, 0x28));
    const double maxY = env->GetDoubleField(box, g_api.f(16, 0x30));
    const double maxZ = env->GetDoubleField(box, g_api.f(16, 0x38));
    return env->NewObject(g_api.accClass(16), g_api.m(16, 0xa0),
                          minX + lx, minY + ly, minZ + lz, maxX + hx, maxY + hy, maxZ + hz);
}

// FUN_180168a40: AABB +0x48 expand(x,y,z) when bound, else new AABB(min - d, max + d).
jobject expandBox(JNIEnv* env, jobject box, double x, double y, double z) {
    if (g_api.m(16, 0x48)) return env->CallObjectMethod(box, g_api.m(16, 0x48), x, y, z);
    return newBox(env, box, -x, -y, -z, x, y, z);
}

// FUN_180169ba0: AABB +0x90 offset(x,y,z) when bound, else new AABB(min + d, max + d).
jobject offsetBox(JNIEnv* env, jobject box, double x, double y, double z) {
    if (g_api.m(16, 0x90)) return env->CallObjectMethod(box, g_api.m(16, 0x90), x, y, z);
    return newBox(env, box, x, y, z, x, y, z);
}

bool atEdge(JNIEnv* env, jobject mc, const JniRef& player) {
    const int v = g_api.version();
    jobject box = env->GetObjectField(player.get(), g_game.fBoundingBox);
    if (!box) return false;   // RECON guard: the original calls methods on a null box
    auto swap = [&](jobject n) { env->DeleteLocalRef(box); box = n; return box != nullptr; };
    if (v == 0xd && !swap(env->CallObjectMethod(box, g_api.m(16, 0x88)))) return false;
    if (!swap(expandBox(env, box, -0.2, 0.0, -0.2))) return false;
    // 0x1800e3306: motionZ (FUN_18013d0c0) is read before motionX (FUN_18013cdd0).
    const double mz = getMotionZ(player);
    const double mx = getMotionX(player);
    // 0x1800e3319: version > 0xd -> FUN_180169ba0; else AABB +0x98 when bound, else FUN_180169ba0.
    jobject moved = (v <= 0xd && g_api.m(16, 0x98))
                        ? env->CallObjectMethod(box, g_api.m(16, 0x98), mx, -1.0, mz)
                        : offsetBox(env, box, mx, -1.0, mz);
    if (!swap(moved)) return false;

    jobject world = env->GetObjectField(mc, g_game.fWorld);
    bool edge = false;
    if (world) {   // RECON guard: FUN_180143f80 calls world +0x50 unguarded
        jobject coll = env->CallObjectMethod(world, g_api.m(10, 0x50), player.get(), box);
        if (coll) {
            if (v < 0x1a) {
                edge = env->CallIntMethod(coll, g_api.m(47, 0x20)) == 0;     // List.size
            } else {
                jobject it = env->CallObjectMethod(coll, g_api.m(81, 0x10));
                edge = it && !env->CallBooleanMethod(it, g_api.m(73, 0x10));
                if (it) env->DeleteLocalRef(it);
            }
            env->DeleteLocalRef(coll);
        }
        env->DeleteLocalRef(world);
    }
    env->DeleteLocalRef(box);
    // No ExceptionCheck / ExceptionClear in FUN_1800e2c70 / FUN_180143f80 / FUN_180168a40 /
    // FUN_180169ba0: a pending exception is left for the caller.
    return edge;
}

} // namespace

Scaffold::Scaffold() : PayloadModule(0xe) {
    m_lastSneak = nowMs();                                   // param_1[0x55]

    makeRange(&m_sneakDelay, 0, 100, 200, false);            // FUN_1801645e0(obj,0,100,200,0)
    m_whitelist.type = Setting::Whitelist; m_whitelist.idx = 1;   // FUN_1800ff260(obj,1)
    m_lookCheck.type = Setting::Bool; m_lookCheck.idx = 2; m_lookCheck.bValue = false;
    m_degrees.type   = Setting::Int;  m_degrees.idx   = 3; m_degrees.iValue   = 45;  // FUN_1800174b0(obj,3,0x2d)
    m_degrees.parent = &m_lookCheck;                         // +0x218, and pushed to the bool's child list

    // Registration order of FUN_1800e29f0: range, whitelist, bool, int.
    addSetting(&m_sneakDelay);
    addSetting(&m_whitelist);
    addSetting(&m_lookCheck);
    addSetting(&m_degrees);
}

// lo / hi come from the inner settings' float +0x234 (= stored int / 1000), truncated
// (cvttss2si [half + 0x234], 0x1800e3d1b / 0x1800e36bc).
// delay = lo when hi - lo < 1, else lo + 1 + FUN_180015e50(0, hi - lo).
int Scaffold::rollDelay() const {
    const int lo = static_cast<int>(m_sneakDelay.rangeLo->fDisp);
    const int hi = static_cast<int>(m_sneakDelay.rangeHi->fDisp);
    return hi - lo < 1 ? lo : lo + 1 + randInt(0, hi - lo);
}

// slot 1 -- FUN_1800e3d00
void Scaffold::onEnableJni(JNIEnv*) { m_delay = rollDelay(); }

// FUN_1800e3d70: false when the whitelist is enabled and the held item fails it, or when
// Look check is on and Degrees < 90 - rotationPitch (accessor 2 +0x40, float field).
bool Scaffold::canScaffold(JNIEnv* env, jobject mc) {
    JniRef player(env, env->GetObjectField(mc, g_game.fPlayer));
    if (m_whitelist.wlEnabled && !heldItemAllowed(env, player.get(), m_whitelist)) return false;
    if (m_lookCheck.bValue) {
        const float pitch = player.isNull() ? 0.0f
                                            : env->GetFloatField(player.get(), g_api.f(2, 0x40));
        if (static_cast<float>(m_degrees.iValue) < 90.0f - pitch) return false;
    }
    return true;
}

// slot 6 -- FUN_1800e2c70
void Scaffold::onLivingUpdate(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull() || !canScaffold(env, mc.get())) return;   // RECON guard: mc null
    JniRef screen(env, env->GetObjectField(mc.get(), g_game.fCurrentScreen));
    if (!screen.isNull()) return;                                          // a GUI is open

    JniRef player  (env, env->GetObjectField(mc.get(), g_game.fPlayer));
    if (player.isNull()) return;   // RECON guard
    JniRef input   (env, env->GetObjectField(player.get(), g_api.f(5, 0x10)));    // movementInput
    JniRef settings(env, env->GetObjectField(mc.get(), g_game.fGameSettings));
    if (settings.isNull()) return;   // RECON guard
    JniRef sneak   (env, env->GetObjectField(settings.get(), g_api.f(22, 0x60))); // keyBindSneak
    if (sneak.isNull()) return;   // RECON guard

    // +0x278 = keyBindSneak.pressed (accessor 9 +0x20): the user's own sneak.
    m_userSneak = env->GetBooleanField(sneak.get(), g_api.f(9, 0x20)) != JNI_FALSE;

    // Edge test, only while not moving forward (MovementInput accessor 21 +0x10 <= 0):
    //   box  = player.boundingBox (accessor 2 +0x10; on 0xd copied through AABB +0x88)
    //   box  = FUN_180168a40(box, -0.2, 0, -0.2)                 (shrink horizontally)
    //   box  = box.offset(motionX, -1.0, motionZ)                (FUN_180169ba0 / AABB +0x98)
    //   edge = FUN_180143f80(world, player, box)   -- no collision box there
    bool edge = false;
    const float forward = input.isNull() ? 0.0f   // RECON guard: null movementInput
                                         : env->GetFloatField(input.get(), g_api.f(21, 0x10));
    if (forward <= 0.0f) edge = atEdge(env, mc.get(), player);

    bool holding = false;
    if (!edge) {
        if (nowMs() - m_lastSneak < m_delay && m_delay > 30) {
            holding = true;                                    // still inside the hold window
        } else {
            if (!m_userSneak) setKey(env, sneak.get(), false); // LAB_1800e3730
            return;
        }
    }
    // LAB_1800e3656: at an edge, or inside the hold window
    if (!env->GetBooleanField(player.get(), g_game.fOnGround)) {          // accessor 2 +0xb0
        if (!m_userSneak) setKey(env, sneak.get(), false);
        return;
    }
    // accessor 2 +0x138 (boolean method, FUN_1800edb80): when false the delay is re-rolled.
    if (!env->CallBooleanMethod(player.get(), g_api.m(2, 0x138))) m_delay = rollDelay();
    setKey(env, sneak.get(), true);
    if (!holding) m_lastSneak = nowMs();
}

// slot 11 -- FUN_1800e38b0 (ClientTick END): when scaffolding applies and no GUI is open,
// put keyBindSneak back to the user's own state sampled in slot 6.
void Scaffold::onClientTick2(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull() || !canScaffold(env, mc.get())) return;
    JniRef screen(env, env->GetObjectField(mc.get(), g_game.fCurrentScreen));
    if (!screen.isNull()) return;
    JniRef settings(env, env->GetObjectField(mc.get(), g_game.fGameSettings));
    if (settings.isNull()) return;   // RECON guard
    JniRef sneak(env, env->GetObjectField(settings.get(), g_api.f(22, 0x60)));
    if (!sneak.isNull()) /* RECON guard */ setKey(env, sneak.get(), m_userSneak);
}

} // namespace payload
