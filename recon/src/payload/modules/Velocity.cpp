// Payload-side Velocity (knockback reduction) — reconstructed from LiteDLL.dll.
//
// Provenance
//   module id      4  (verified: 8/8 settings match the exe reconstruction on idx AND default)
//   ctor           FUN_1800eaeb0   (obj 0x488 bytes, vtable PTR__guard_check_icall_1801db1d0)
//   hook           FUN_1800eb330 -> vtable slot 6 = onLivingUpdate
//   dispatcher     FUN_180158e10 (LivingEvent$LivingUpdateEvent), pre-filtered to the LOCAL
//                  player via GetObjectField(event, entityLiving) + IsSameObject(player, …)
//   See PAYLOAD_UNDERSTANDING.md sections 12, 14, 17.
//
// Settings (payload holds these in globals, not module fields):
//   DAT_1802d72c8  bool idx 0  false  Kite mode
//   DAT_1802d72b0  bool idx 1  false  Only while targeting
//   DAT_1802d72a8  int  idx 0  90     Horizontal
//   DAT_1802d72c0  int  idx 1  100    Vertical
//   DAT_1802d72b8  int  idx 2  90     Chance
//   DAT_1802d7298  int  idx 3  120    Kite horizontal   (child of Kite mode, +0x218)
//   DAT_1802d7290  int  idx 4  120    Kite vertical     (child of Kite mode, +0x218)
//   DAT_1802d72a0  int  idx 5  1      Tick delay

#include "Velocity.h"
#include "../Api.h"
#include "../Helpers.h"
#include <cstdlib>
#include <cstring>

namespace payload {

// Sentinel stored in m_lastHealth to mean "no baseline yet": 0xc479c000 = -999.0f
// (0x1800eb6a8 store; ctor FUN_1800eaeb0 +0x278). The compare at 0x1800eb6ee is ucomiss
// against .rdata 0x1801df20c, also -999.0f -- the same value, so the sentinel test fires.
// CORRECTED V2 review: was -999.5f (misdecoded bits).
static constexpr float kNoHealth = -999.0f;
static constexpr float kNoHealthCompare = -999.0f;

// FUN_18013cdd0 / FUN_18013cf40 / FUN_18013d0c0 (get) and FUN_18013d240 / FUN_18013d3b0 /
// FUN_18013d520 (set): motion X / Y / Z. < 0x1a the double fields acc 2 +0x78 / +0x80 / +0x88;
// otherwise the motion Vec3 (acc 2 +0xe0) and its x / y / z (acc 14 +0x10 / +0x18 / +0x20),
// written in place with SetDoubleField. The shared get/setMotion* only have the legacy path.
static double motionGet(JNIEnv* env, jobject e, int axis) {
    if (g_api.version() >= 0x1a) {
        jobject v = env->GetObjectField(e, g_api.f(2, 0xe0));
        // RECON guard: the original reads the field of a null vector unguarded (0x18013cdd0).
        const double r = v ? env->GetDoubleField(v, g_api.f(14, 0x10 + 8 * axis)) : 0.0;
        if (v) env->DeleteLocalRef(v);
        return r;
    }
    return env->GetDoubleField(e, g_api.f(2, 0x78 + 8 * axis));
}
static void motionSet(JNIEnv* env, jobject e, int axis, double d) {
    if (g_api.version() >= 0x1a) {
        jobject v = env->GetObjectField(e, g_api.f(2, 0xe0));
        // RECON guard: the original writes into a null vector unguarded (0x18013d240).
        if (v) { env->SetDoubleField(v, g_api.f(14, 0x10 + 8 * axis), d); env->DeleteLocalRef(v); }
        return;
    }
    env->SetDoubleField(e, g_api.f(2, 0x78 + 8 * axis), d);
}

Velocity::Velocity() : PayloadModule(4) {
    m_kiteMode.type = Setting::Bool;  m_kiteMode.idx = 0;  m_kiteMode.bValue = false;
    m_onlyWhileTargeting.type = Setting::Bool; m_onlyWhileTargeting.idx = 1;
    m_onlyWhileTargeting.bValue = false;

    m_horizontal.idx = 0;  m_horizontal.iValue = 90;
    m_vertical.idx   = 1;  m_vertical.iValue   = 100;
    m_chance.idx     = 2;  m_chance.iValue     = 90;
    m_kiteHorizontal.idx = 3; m_kiteHorizontal.iValue = 120;
    m_kiteVertical.idx   = 4; m_kiteVertical.iValue   = 120;
    m_tickDelay.idx      = 5; m_tickDelay.iValue      = 1;

    // ctor writes *(kiteH + 0x218) = kiteMode and *(kiteV + 0x218) = kiteMode
    m_kiteHorizontal.parent = &m_kiteMode;
    m_kiteVertical.parent   = &m_kiteMode;

    // registration order as emitted by FUN_1800eaeb0
    addSetting(&m_onlyWhileTargeting);
    addSetting(&m_horizontal);
    addSetting(&m_vertical);
    addSetting(&m_chance);
    addSetting(&m_kiteHorizontal);
    addSetting(&m_kiteVertical);
    addSetting(&m_kiteMode);
    addSetting(&m_tickDelay);
}

void Velocity::onLivingUpdate(JNIEnv* env) {
    // Minecraft instance via CallStaticObjectMethodV (FUN_1800ef370)
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    JniRef world (env, env->GetObjectField(mc.get(), g_game.fWorld));   // registry +0x20
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));  // registry +0x18
    if (world.isNull() || player.isNull()) return;

    // Reset the knockback baseline when the world or player identity changes. The original
    // reads toString() into a 0x100 buffer and tests FUN_18018f5d8(new, cached) == 0, which
    // is strstr: it resets only when the cached string is NOT a substring of the new one.
    // The cache starts empty and strstr(x, "") is non-null, so the cache is never filled and
    // this reset never fires -- reproduced as found.
    char worldId[0x100] = {};
    readIdentity(world, worldId);
    if (std::strstr(worldId, m_worldId) == nullptr) {
        strcpy_s(m_worldId, sizeof(m_worldId), worldId);
        m_lastHealth = kNoHealth;
        return;
    }
    char playerId[0x100] = {};
    readIdentity(player, playerId);
    if (std::strstr(playerId, m_playerId) == nullptr) {
        strcpy_s(m_playerId, sizeof(m_playerId), playerId);
        m_lastHealth = kNoHealth;
        return;
    }

    const int tickDelay = m_tickDelay.iValue;

    // Damage detection: health must have DROPPED since the last tick.
    // EntityLivingBase accessor +0x40 = getHealth() -- a method call (CallFloatMethodV),
    // not a field read.
    const float health = callFloatMethod(player, g_game.mGetHealth);
    const float last   = m_lastHealth;
    if (last == kNoHealthCompare || last < health) {
        m_lastHealth = health;      // first sample, or the player healed
        m_counter = -1;
        m_armed   = false;
        return;
    }
    m_lastHealth = health;

    // Entity accessor +0x90 = hurtResistantTime; 20 is its maximum, i.e. damage landed
    // on this very tick.
    const int hurtResistantTime =
        env->GetIntField(player.get(), g_game.fHurtResistantTime);

    // seta of comiss(last, health) at 0x1800eb722: hit = last > health || hurt == 20.
    const bool hit = (last > health) || hurtResistantTime == 20;
    // ucomisd against 0.0 per axis, short-circuited in order X, Y, Z (0x1800eb756..eb784).
    const bool moving = hit && (motionGet(env, player.get(), 0) != 0.0 ||
                                motionGet(env, player.get(), 1) != 0.0 ||
                                motionGet(env, player.get(), 2) != 0.0);

    // 0x1800eb6xx: (no new damage && hurtResistantTime != 20) || all three motions == 0
    if (!hit || !moving) {
        if (!m_armed) return;
    } else if (!m_armed) {
        m_counter = tickDelay;      // arm the delay
        m_armed   = true;
        if (!m_armed) return;
    }

    if (m_counter >= 1) {
        --m_counter;                // original: *(int*)(self+0x27c) = iVar3 - 1
        return;
    }
    if (m_counter != 0) return;

    m_armed   = false;
    m_counter = -1;

    const Facing f = facing(env, world, player);

    // Gate, exactly as at 0x1800eb6xx:
    //   (!beingFaced || facingTarget || KiteMode || !OnlyWhileTargeting)
    //   && rand() % 100 >= 100 - Chance
    // CORRECTED 2026-12-02: the earlier reading collapsed the two facing tests into one
    // "targeting" flag and had the normal branch without its random jitter.
    const bool gate = !f.beingFaced || f.facingTarget || m_kiteMode.bValue ||
                      !m_onlyWhileTargeting.bValue;
    if (!gate) return;
    if (std::rand() % 100 < 100 - m_chance.iValue) return;   // Chance roll

    // Kite only when someone is aiming at us, we are NOT aiming at anyone, and Kite mode is on.
    if (!(f.beingFaced && !f.facingTarget && m_kiteMode.bValue)) {
        // Normal: scale knockback DOWN, with 0..5 points of random jitter on each axis.
        // Read order (0x1800ebe84..0x1800ebed8): Horizontal, roll, Vertical, roll.
        // h = minsd(100, roll + h0): 100 only when the sum is above 100.
        const int h0 = m_horizontal.iValue;
        const int hr = randInt(0, 5);
        const int v0 = m_vertical.iValue;
        double h = static_cast<double>(hr) + static_cast<double>(h0);
        if (h > 100.0) h = 100.0;
        double v = static_cast<double>(randInt(0, 5)) + static_cast<double>(v0);
        if (v >= 90.0) v = 100.0;                 // vertical 85+ can round up to "untouched"
        if (h < 100.0) {   // get X, get Z, then set X, set Z (0x1800ebf1b..ebf49)
            const double nx = motionGet(env, player.get(), 0) * (h / 100.0);
            const double nz = motionGet(env, player.get(), 2) * (h / 100.0);
            motionSet(env, player.get(), 0, nx);
            motionSet(env, player.get(), 2, nz);
        }
        if (v < 90.0) motionSet(env, player.get(), 1, motionGet(env, player.get(), 1) * (v / 100.0));
        if (h0 <= 1) { motionSet(env, player.get(), 0, 0.0); motionSet(env, player.get(), 2, 0.0); }
        if (v0 <= 1) motionSet(env, player.get(), 1, 0.0);
    } else {
        // Kite mode: scale knockback UP. Faithful to the binary, INTEGER division:
        //   (double)(kiteHorizontal / 100), (double)(kiteVertical / 100)
        // which truncates the 100..300 range to multipliers of 1, 2 or 3 -- the default 120
        // is a no-op. Looks like a genuine bug in the original; flagged, not fixed.
        const double fh = static_cast<double>(m_kiteHorizontal.iValue / 100);
        const double fv = static_cast<double>(m_kiteVertical.iValue / 100);
        motionSet(env, player.get(), 0, motionGet(env, player.get(), 0) * fh);
        motionSet(env, player.get(), 1, motionGet(env, player.get(), 1) * fv);
        motionSet(env, player.get(), 2, motionGet(env, player.get(), 2) * fh);
    }
}

void Velocity::readIdentity(const JniRef& obj, char out[0x100]) {
    JNIEnv* env = obj.env();
    JniRef str(env, env->CallObjectMethod(obj.get(), g_game.mToString));
    if (str.isNull()) return;   // RECON guard: no null check in the original (0x1800eb542)
    jsize n = env->GetStringUTFLength(static_cast<jstring>(str.get()));
    if (n > 0xff) n = 0xff;     // RECON guard: unclamped in the original (0x1800eb562), overflows buf
    // The original passes the UTF length as the CHAR count (identical for ASCII names).
    env->GetStringUTFRegion(static_cast<jstring>(str.get()), 0, n, out);
    out[n] = 0;
}

Velocity::Facing Velocity::facing(JNIEnv* env, const JniRef& world, const JniRef& player) {
    Facing f;
    forEachEntity(env, world, [&](const JniRef& e) {
        if (!env->IsInstanceOf(e.get(), g_game.cls(0x48))) return;   // EntityLivingBase
        if (env->IsSameObject(e.get(), player.get())) return;
        if (distanceToEntity(env, e.get(), player.get()) >= 6.0f) return;
        if (angleTo(env, player.get(), e.get()) < 50.0) f.facingTarget = true;
        if (angleTo(env, e.get(), player.get()) < 60.0) f.beingFaced   = true;
    });
    return f;
}

} // namespace payload
