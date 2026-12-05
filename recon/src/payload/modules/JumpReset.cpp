// Payload-side JumpReset -- module id 0x15. Jumps on the tick knockback lands, so the
// jump's upward reset absorbs part of it.
//
// slot 10 (FUN_1800232e0, ClientTick START):
//   if player.motionY > 0 (FUN_18013cf40) && shouldJump && player.onGround (acc 2 +0xb0):
//       armed = true
//   if armed: keyBindJump (acc 22 +0x70): setKeyBindState(true) + onTick;
//             player.movementInput (acc 5 +0x10).jump (acc 21 +0x28) = true
// slot 11 (FUN_180023750, ClientTick END), if armed:
//   keyBindJump.pressTime (acc 9 +0x18) = 0; setKeyBindState(false);
//   movementInput.jump = false; armed = false
//
// shouldJump (FUN_180023bd0):
//   Only while targeting: over world.loadedEntityList, every EntityLivingBase (class +0x48)
//   other than the player within 6 blocks (getDistanceToEntity, acc 2 +0x108) sets
//     facing   |= yawDelta(player -> entity) < 50
//     targeted |= yawDelta(entity -> player) < 60
//   and the test fails unless both are set. Then the chance roll:
//     (int)(rand() / 327.67) >= 100 - Chance
#include "JumpReset.h"
#include "ModuleUtil.h"
#include "ClickerBase.h"   // setKeyBindState / keyBindOnTick
#include "../Api.h"
#include "../Helpers.h"
#include <cstdlib>

namespace payload {

JumpReset::JumpReset() : PayloadModule(0x15) {
    m_chance.type = Setting::Int;         m_chance.idx = 1;        m_chance.iValue = 30;
    m_onlyTargeting.type = Setting::Bool; m_onlyTargeting.idx = 2; m_onlyTargeting.bValue = false;
    addSetting(&m_chance);
    addSetting(&m_onlyTargeting);
}

// FUN_18013cf40: motionY. < 0x1a the double field acc 2 +0x80; otherwise the motion Vec3
// (acc 2 +0xe0) then its y (acc 14 +0x18) -- the shared getMotionY only has the legacy path.
static double motionY(JNIEnv* env, jobject e) {
    if (g_api.version() >= 0x1a) {
        jobject v = env->GetObjectField(e, g_api.f(2, 0xe0));
        const double y = v ? env->GetDoubleField(v, g_api.f(14, 0x18)) : 0.0;   // RECON guard
        if (v) env->DeleteLocalRef(v);
        return y;
    }
    return env->GetDoubleField(e, g_api.f(2, 0x80));
}

bool JumpReset::shouldJump(JNIEnv* env) {
    if (m_onlyTargeting.bValue) {
        JniRef mc(env, mu::minecraft(env));
        JniRef world(env, mu::field(env, mc.get(), g_api.f(0, 0x20)));
        JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
        if (world.isNull() || player.isNull()) return false;   // RECON guard
        bool facing = false, targeted = false;
        forEachEntity(env, world, [&](const JniRef& e) {
            if (!env->IsInstanceOf(e.get(), g_api.cls(0x48))) return;
            if (env->IsSameObject(e.get(), player.get())) return;
            // entity.getDistanceToEntity(player): rdx = entity, r9 = player (0x18002403a..0x180024047)
            if (distanceToEntity(env, e.get(), player.get()) >= 6.0f) return;
            if (angleTo(env, player.get(), e.get()) < 50.0) facing = true;
            if (angleTo(env, e.get(), player.get()) < 60.0) targeted = true;
        });
        if (!facing || !targeted) return false;
    }
    const int roll = static_cast<int>(static_cast<double>(std::rand()) / 327.67 + 0.0);
    return 100 - m_chance.iValue <= roll;
}

void JumpReset::onClientTick(JNIEnv* env) {
    JniRef mc(env, mu::minecraft(env));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    if (player.isNull()) return;   // RECON guard: not in the original (COVERAGE.md spot check)
    if (motionY(env, player.get()) > 0.0 && shouldJump(env) &&
        env->GetBooleanField(player.get(), g_api.f(2, 0xb0)))
        m_armed = true;
    if (!m_armed) return;
    JniRef gs(env, mu::field(env, mc.get(), g_api.f(0, 0x50)));
    JniRef jump(env, mu::field(env, gs.get(), g_api.f(22, 0x70)));
    if (jump.isNull()) return;   // RECON guard
    setKeyBindState(env, jump.get(), true);                       // FUN_18013b130
    keyBindOnTick(env, jump.get());                               // FUN_18013b1f0
    JniRef input(env, mu::field(env, player.get(), g_api.f(5, 0x10)));
    if (!input.isNull()) env->SetBooleanField(input.get(), g_api.f(21, 0x28), JNI_TRUE);   // RECON guard
}

void JumpReset::onClientTick2(JNIEnv* env) {
    if (!m_armed) return;
    // FUN_180023750: the original runs every step without null checks and always clears +0x288
    // (asm 0x180023ad6). The null guards stay (a null deref would crash the JVM); the flag is
    // cleared on every path.
    m_armed = false;
    JniRef mc(env, mu::minecraft(env));
    if (mc.isNull()) return;
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    if (player.isNull()) return;
    JniRef gs(env, mu::field(env, mc.get(), g_api.f(0, 0x50)));
    if (gs.isNull()) return;
    JniRef jump(env, mu::field(env, gs.get(), g_api.f(22, 0x70)));
    if (jump.isNull()) return;
    env->SetIntField(jump.get(), g_api.f(9, 0x18), 0);           // pressTime = 0
    setKeyBindState(env, jump.get(), false);
    JniRef input(env, mu::field(env, player.get(), g_api.f(5, 0x10)));
    if (input.isNull()) return;
    env->SetBooleanField(input.get(), g_api.f(21, 0x28), JNI_FALSE);
}

} // namespace payload
