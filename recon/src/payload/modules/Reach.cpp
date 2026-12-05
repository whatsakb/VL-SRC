// Payload-side Reach -- reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   3   ctor FUN_1800db180 (obj 0x280), vtable 0x1801daa18, dtor (slot 25) FUN_1800db5e0
//   slot 3   FUN_1800df980  clear the misplace map (frees every node)
//   slot 5   FUN_1800dc220  `mov rcx, rdx; jmp FUN_1800db620` -> update(env)
//   slot 10  FUN_1800dde30  misplace: compute shifts, move the bounding boxes
//   slot 11  FUN_1800df350  misplace: put the bounding boxes back (+ FUN_1800dd340 on 0xd,
//                           relocateParticles)
//   slot 13  FUN_1800dc230  misplace: shift position / last-tick / cape fields for rendering
//   slot 14  FUN_1800dcc40  misplace: restore them
//   slot 18  FUN_1800df950  strcmp(section, "gameMode") == 0 -> FUN_1800db620
//
// Settings (ctor order; names from the exe ctor FUN_14017ca00 via the exe recon):
//   bool  idx 0  Only while sprinting   DAT_1802d7128
//   bool  idx 1  Combo mode             DAT_1802d7130
//   bool  idx 2  Misplace               DAT_1802d7118
//   bool  idx 3  Disadvantage mode      DAT_1802d7120   child of Misplace (+0x218, and pushed
//                                                       into Misplace's child vector +0x228)
//   bool  idx 4  Vertical check         DAT_1802d7110
//   range idx 0  Reach  FUN_1801645e0(obj, 0, 0x136, 0x140, 1) -> inner ints 310 / 320,
//                stored UNSCALED (float flag 1). The hooks read value / 1000.0, so before the
//                exe pushes its values (message 102) the reach would be 0.31..0.32 -- the
//                exe's synced values, not these defaults, are what is used in practice.
#include "Reach.h"
#include "Raytrace.h"
#include "../Api.h"
#include "../Helpers.h"
#include <chrono>
#include <cmath>
#include <cstring>

namespace payload {

double Reach::s_reach = 3.0;       // DAT_1801f0338 (file value 3.0)
Reach* Reach::s_instance = nullptr;

namespace {

constexpr int kMc = 0, kEntity = 2, kPlayer = 4, kWorld = 10;
constexpr double kPi = 3.141592653589793;

long long nowMs() {   // _Xtime_get_ticks() / 10000
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

jobject mcInstance(JNIEnv* env) {
    return env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
}

// FUN_18013c030 / FUN_18013c1a0 / FUN_18013c4c0: legacy reads posX/Y/Z, modern reads
// getPositionVec() (Entity +0x178). The split is `cmp DAT_1802d6f50, 0x23; jl` (0x18013c045,
// 0x18013c1b5, 0x18013c4d5), i.e. version < 0x23 reads the fields.
// A null entity reads 0 below 0x23 (`test r10, r10` at 0x18013c141 / 0x18013c2b1 /
// 0x18013c5d1). From 0x23 on the original calls getPositionVec() on it unguarded.
double pos(JNIEnv* env, jobject e, int axis) {
    if (g_api.version() < 0x23)
        return e ? env->GetDoubleField(e, g_api.f(kEntity, 0x20 + axis * 8)) : 0.0;
    if (!e) return 0.0;   // RECON guard: CallObjectMethod on a null receiver (0x23+)
    jobject v = env->CallObjectMethod(e, g_api.m(kEntity, 0x178));
    const double r = v ? env->GetDoubleField(v, g_api.f(14, 0x10 + axis * 8)) : 0.0;
    if (v) env->DeleteLocalRef(v);
    return r;
}
// FUN_18013c310: eye Y = boundingBox.minY (acc 2 +0x10 -> acc 16 +0x18) + getEyeHeight()
// (acc 2 +0x140); on 0xd an instance of class-table +0x58 (EntityPlayerSP) returns posY
// (FUN_18013c1a0) instead.
double eyeY(JNIEnv* env, jobject e) {
    jobject bb = env->GetObjectField(e, g_api.f(kEntity, 0x10));
    double r = bb ? env->GetDoubleField(bb, g_api.f(16, 0x18)) : 0.0;
    if (bb) env->DeleteLocalRef(bb);
    r += env->CallFloatMethod(e, g_api.m(kEntity, 0x140));
    if (g_api.version() == 0xd && env->IsInstanceOf(e, g_api.cls(0x58))) r = pos(env, e, 1);
    return r;
}
void setD(JNIEnv* env, jobject o, int acc, int slot, double v) { env->SetDoubleField(o, g_api.f(acc, slot), v); }
double getD(JNIEnv* env, jobject o, int acc, int slot) { return env->GetDoubleField(o, g_api.f(acc, slot)); }

void resetPosition(JNIEnv* env, jobject e) {   // Entity.setPosition(posX, posY, posZ)
    // Read order posZ, posY, posX (0x1800df030..0x1800df089, 0x1800dc987..0x1800dc9dc).
    const double z = pos(env, e, 2);
    const double y = pos(env, e, 1);
    const double x = pos(env, e, 0);
    env->CallVoidMethod(e, g_api.m(kEntity, 0x148), x, y, z);
}

// FUN_1800fd880(x1, z1, x2, z2): yaw from (x1,z1) towards (x2,z2), MC convention.
float yawTo(double x1, double z1, double x2, double z2) {
    const double dz = z2 - z1, dx = x2 - x1;
    double r = -std::atan(dx / dz) * 180.0 / kPi;
    if (dz < 0.0) {
        if (dx < 0.0) r = std::atan(dz / dx) * 180.0 / kPi + 90.0;
        else if (dx > 0.0) r = std::atan(dz / dx) * 180.0 / kPi - 90.0;
    }
    return static_cast<float>(r);
}

// FUN_180143e70 + Iterable.iterator: every entity in the world (legacy loadedEntityList,
// modern getAllEntities), filtered to EntityOtherPlayerMP (class table +0xe8).
template <class F> void forOtherPlayers(JNIEnv* env, jobject world, F f) {
    jobject coll = g_api.version() < 0x1a ? env->GetObjectField(world, g_game.fLoadedEntityList)
                                          : env->CallObjectMethod(world, g_game.mGetEntities);
    if (!coll) return;
    jobject it = env->CallObjectMethod(coll, g_game.mIterator);
    while (it && env->CallBooleanMethod(it, g_game.mHasNext)) {
        jobject e = env->CallObjectMethod(it, g_game.mNext);
        if (e && env->IsInstanceOf(e, g_api.cls(0xe8))) f(e);
        if (e) env->DeleteLocalRef(e);
    }
    if (it) env->DeleteLocalRef(it);
    env->DeleteLocalRef(coll);
}

} // namespace

Reach::Reach() : PayloadModule(3) {
    s_instance = this;
    m_comboClock = nowMs();   // *DAT_1802e2810 is set to now/10000 by the static init FUN_180001f00
    auto mkBool = [](Setting& s, int idx) { s.type = Setting::Bool; s.idx = idx; s.bValue = false; };
    mkBool(m_onlyWhileSprinting, 0);
    mkBool(m_comboMode, 1);
    mkBool(m_misplace, 2);
    mkBool(m_disadvantage, 3);
    mkBool(m_verticalCheck, 4);
    m_disadvantage.parent = &m_misplace;
    addSetting(&m_onlyWhileSprinting);
    addSetting(&m_comboMode);
    addSetting(&m_misplace);
    addSetting(&m_disadvantage);
    addSetting(&m_verticalCheck);
    makeRange(&m_reach, 0, 0x136, 0x140, true);
    addSetting(&m_reach);
}

void Reach::onProfilerSection(JNIEnv* env, const char* section) {
    if (std::strcmp(section, "gameMode") == 0) update(env);
}

void Reach::onMouseEvent(JNIEnv* env) { update(env); }

// FUN_1800db620
void Reach::update(JNIEnv* env) {
    const int lo = m_reach.loValue(), hi = m_reach.hiValue();
    const int low = lo < hi ? lo : hi - 1;
    double reach = randInt(low, hi) / 1000.0;

    JniRef mc(env, mcInstance(env));
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
    s_reach = reach;
    if (m_onlyWhileSprinting.bValue &&
        (player.isNull() || !env->CallBooleanMethod(player.get(), g_game.mGetFlag, 3)))
        return;

    if (!m_comboing || !m_comboMode.bValue) {
        m_comboReach = 3.0f;
    } else {
        if (m_lastTarget != 0) {
            JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
            JniRef target(env, env->CallObjectMethod(world.get(), g_api.m(kWorld, 0x30), m_lastTarget));
            if (!target.isNull()) {
                const jfieldID hurt = g_api.f(kEntity, 0x90);
                if (env->GetIntField(target.get(), hurt) > 0x12) m_hitLanded = true;
                if (m_comboReach < reach && m_hitLanded && env->GetIntField(target.get(), hurt) < 0x13) {
                    m_hitLanded = false;
                    m_comboReach = static_cast<float>(m_comboReach + 0.3);   // addsd 0.3 (0x1800dba44)
                    if (reach < m_comboReach) m_comboReach = static_cast<float>(reach);
                    m_comboClock = nowMs();
                }
            }
        }
        reach = m_comboReach;
    }

    // Misplace keeps the vanilla reach (it moves the targets instead).
    const double rayReach = m_misplace.bValue ? 3.0 : reach;

    if (m_verticalCheck.bValue) {
        jobject e = pointedEntityQuery(env, rayReach, 0.0f);
        if (e) {
            const bool tooFar = std::fabs(eyeY(env, player.get()) - eyeY(env, e)) > 0.2;
            env->DeleteGlobalRef(e);   // FUN_1800f7c10 returns a global ref (0x1800f9350)
            if (tooFar) return;
        }
    }

    const int id = mouseOver(env, rayReach, 0.0f);

    if (m_misplace.bValue && id != 0) {
        auto it = m_shift.find(id);
        if (it != m_shift.end()) {
            // Undo the misplace offset on the hit vector so the attack packet's position is
            // plausible: hitVec.x -= (sx - posX) when it is more than 0.4 off.
            JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
            JniRef target(env, env->CallObjectMethod(world.get(), g_api.m(kWorld, 0x30), id));
            JniRef mop(env, env->GetObjectField(mc.get(), g_api.f(kMc, 0x40)));
            JniRef hit(env, mop.isNull() ? nullptr : env->GetObjectField(mop.get(), g_api.f(13, 0x10)));
            // 0x1800dbc97..0x1800dbeec: target, mop and hit are not null-tested. Below 0x23 a null
            // target's posX/posZ read 0 (FUN_18013c030 / FUN_18013c4c0) and the hit vector is
            // still corrected; pos() returns 0 for it on 0x23+ as well (its RECON guard).
            if (!hit.isNull()) {   // RECON guard: Get/SetDoubleField on a null hit vector
                // Order hx, tx, hz, tz (0x1800dbea9..0x1800dbeec); each Set re-reads the hit
                // component (0x1800dbf2d, 0x1800dbfa1).
                const double hx = getD(env, hit.get(), 14, 0x10);
                const double tx = pos(env, target.get(), 0);
                const double hz = getD(env, hit.get(), 14, 0x20);
                const double tz = pos(env, target.get(), 2);
                if (hx - tx > 0.4 || hx - tx < -0.4)
                    setD(env, hit.get(), 14, 0x10, getD(env, hit.get(), 14, 0x10) - it->second.hitDx);
                if (hz - tz > 0.4 || hz - tz < -0.4)
                    setD(env, hit.get(), 14, 0x20, getD(env, hit.get(), 14, 0x20) - it->second.hitDz);
            }
        }
    }

    if (!m_comboMode.bValue) return;
    if (m_lastTarget == 0 || m_lastTarget != id) {
        if (nowMs() - m_comboClock > 99) {
            m_comboing = false;
            m_comboClock = nowMs();
        }
    } else {
        m_comboing = true;
        m_comboClock = nowMs();
    }
    m_lastTarget = id;
}

// Shared by slots 10 and 13: refresh the real fields of a record from the entity.
void Reach::capture(JNIEnv* env, jobject e, Shift& s) {
    s.x = pos(env, e, 0);
    s.z = pos(env, e, 2);
    s.lastX = getD(env, e, kEntity, 0x58);
    s.lastZ = getD(env, e, kEntity, 0x68);
    s.chaseX = getD(env, e, kPlayer, 0x18);       // EntityPlayer.chasingPosX
    s.chaseZ = getD(env, e, kPlayer, 0x28);       // chasingPosZ
    s.prevChaseX = getD(env, e, kPlayer, 0x30);   // prevChasingPosX
    s.prevChaseZ = getD(env, e, kPlayer, 0x40);   // prevChasingPosZ
}

// FUN_1800dde30
void Reach::onClientTick(JNIEnv* env) {
    if (!m_misplace.bValue) return;
    JniRef mc(env, mcInstance(env));
    JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
    // Pass 1 tests only the WORLD holder (0x1800de009 `call [rax]`, rcx = r14 = the holder later
    // passed to FUN_180143e70). A null player is not an exit: below 0x23 its posX/posZ read 0
    // (FUN_18013c030 / FUN_18013c4c0 null tests), so the shifts are computed from the origin.
    if (world.isNull()) return;
    if (player.isNull() && g_api.version() >= 0x23) return;   // RECON guard: the 0x23+ pos read
                                                              // calls getPositionVec() on null
    const double turn = m_disadvantage.bValue ? -90.0 : 90.0;

    // Pass 1: compute every OtherPlayerMP's shifted position.
    forOtherPlayers(env, world.get(), [&](jobject e) {
        const int id = env->GetIntField(e, g_api.f(kEntity, 0x48));
        const double base = m_reach.loValue() / 1000.0 - 3.0;
        // Player and entity positions re-read per entity: pz, px, ez, ex for hypot
        // (0x1800de3d9..0x1800de3ff), then ez, ex, pz, px for yawTo (0x1800de41d..0x1800de441).
        const double hpz = pos(env, player.get(), 2), hpx = pos(env, player.get(), 0);
        const double hez = pos(env, e, 2), hex = pos(env, e, 0);
        const double d = std::hypot(hpx - hex, hpz - hez);
        const double ez = pos(env, e, 2), ex = pos(env, e, 0);
        const double pz = pos(env, player.get(), 2), px = pos(env, player.get(), 0);
        const float yaw = yawTo(px, pz, ex, ez);
        double shift = base;
        if (d - base < 0.5) {
            const double v = ((d - base) - 0.5) + base;
            shift = 0.0 > v ? 0.0 : v;   // maxsd xmm9(0), xmm10 (0x1800de46f): NaN -> v
        }
        // 0x1800dde30: the turn (0x40568000 / 0xc0568000 high word) is added in float.
        const double a = static_cast<double>(yaw + static_cast<float>(turn)) / 180.0 * kPi;
        const double dx = std::cos(a) * shift, dz = std::sin(a) * shift;
        const bool existed = m_shift.count(id) != 0;
        Shift& s = m_shift[id];
        capture(env, e, s);
        s.sLastZ = s.lastZ - dz;
        s.sx = s.x - dx;
        s.sChaseZ = s.chaseZ - dz;
        s.sz = s.z - dz;
        s.sLastX = s.lastX - dx;
        s.sChaseX = s.chaseX - dx;
        if (existed) { s.sLastX = s.prevSx; s.sLastZ = s.prevSz; }
        s.hitDx = s.sx - pos(env, e, 0);
        s.hitDz = s.sz - pos(env, e, 2);
    });

    // Pass 2: rebuild each bounding box at the shifted position, keep posX/posZ real.
    // mc / world / player are fetched again (0x1800de958, 0x1800de9c6, 0x1800dea3a).
    JniRef mc2(env, mcInstance(env));
    JniRef world2(env, env->GetObjectField(mc2.get(), g_game.fWorld));
    JniRef player2(env, env->GetObjectField(mc2.get(), g_game.fPlayer));
    // 0x1800dea93 `call [rax]` tests the WORLD holder (rcx = r15, the +0x20 field fetched at
    // 0x1800de9c6), not the player. A null player only feeds the discarded distance below.
    if (world2.isNull()) return;
    if (player2.isNull() && g_api.version() >= 0x23) return;  // RECON guard: 0x23+ pos read
                                                              // calls getPositionVec() on null
    forOtherPlayers(env, world2.get(), [&](jobject e) {
        const int id = env->GetIntField(e, g_api.f(kEntity, 0x48));
        // Discarded distance: pz, px, ez, ex + hypot (0x1800dedff..0x1800dee34).
        {
            const double qz = pos(env, player2.get(), 2), qx = pos(env, player2.get(), 0);
            const double rz = pos(env, e, 2), rx = pos(env, e, 0);
            (void)std::hypot(qx - rx, qz - rz);
        }
        Shift& s = m_shift[id];
        capture(env, e, s);
        setD(env, e, kEntity, 0x20, s.sx);
        setD(env, e, kEntity, 0x30, s.sz);
        resetPosition(env, e);
        setD(env, e, kEntity, 0x20, s.x);
        setD(env, e, kEntity, 0x30, s.z);
    });
}

// FUN_1800df350
void Reach::onClientTick2(JNIEnv* env) {
    if (!m_misplace.bValue) return;
    env->PushLocalFrame(0x32);
    jobject mc = mcInstance(env);
    jobject world = mc ? env->GetObjectField(mc, g_game.fWorld) : nullptr;
    if (world) {
        for (auto& kv : m_shift) {
            jobject e = env->CallObjectMethod(world, g_api.m(kWorld, 0x30), kv.first);
            if (e && env->IsInstanceOf(e, g_api.cls(0xe8))) resetPosition(env, e);
            if (e) env->DeleteLocalRef(e);
        }
    }
    env->PopLocalFrame(nullptr);
    if (g_api.version() == 0xd) relocateParticles(env);   // FUN_1800dd340
}

// FUN_1800dd340, 1.7.10 only. Particles are entities there (EntityFX extends Entity).
//   1. Age the map: every id's count += 1; ids whose new count > 20 are erased.
//   2. For every particle p in every list of mc.effectRenderer.fxLayers (List[]):
//        type 1 = EntityCritFX / EntityCrit2FX (class table +0x2f0 / +0x2f8),
//        type 2 = EntityDiggingFX (+0x308), else 0.
//        dist = |p - (player.x, player.y - 2, player.z)|.
//        If p's entity id is NOT in the map: type 2 with dist < 1 -> map[id] = 1 (left alone);
//        type 2 with dist >= 1, or type 1 -> shifted:
//          a = yawTo(player.x, player.z, p.x, p.z) + (Disadvantage ? -90 : 90)   (degrees)
//          k = Reach range low / 1000 - 3
//          posX -= cos(a)*k, posZ -= sin(a)*k, lastTickPosX/Z likewise.
//      Shifted particles are not recorded, so they move again on every call (literal).
void Reach::relocateParticles(JNIEnv* env) {
    for (auto it = m_particleSeen.begin(); it != m_particleSeen.end();) {
        if (++it->second > 20) it = m_particleSeen.erase(it);
        else ++it;
    }
    const double turn = m_disadvantage.bValue ? -90.0 : 90.0;
    const double k = m_reach.loValue() / 1000.0 - 3.0;
    env->PushLocalFrame(0x40);
    jobject mc = mcInstance(env);
    jobject player = mc ? env->GetObjectField(mc, g_api.f(kMc, 0x18)) : nullptr;
    jobject fx = mc ? env->GetObjectField(mc, g_api.f(kMc, 0xa8)) : nullptr;   // effectRenderer
    // Accessor 66 (app+0x40 +0x210, read at 0x1800dd6f5), ctor FUN_18015d3f0, built only on
    // 0xd: EffectRenderer (class table +0x2e8) field "fxLayers" "[Ljava/util/List;"
    // (generated/ApiTable.inc row 66 / 0x10).
    const jfieldID fLayers = fx ? g_api.f(66, 0x10) : nullptr;
    jobjectArray layers = fLayers ? static_cast<jobjectArray>(env->GetObjectField(fx, fLayers)) : nullptr;
    // 0x1800dd5xx..0x1800dd6f5: the player holder is never null-tested; on 0xd (the only caller
    // version) a null player's posX/Y/Z read 0 (FUN_18013c030/1a0/4c0), so particles are still
    // measured and shifted relative to the origin.
    if (layers) {   // RECON guard: GetArrayLength on a null fxLayers
        const int nLayers = env->GetArrayLength(layers);
        for (int i = 0; i < nLayers; ++i) {
            jobject list = env->GetObjectArrayElement(layers, i);
            const int n = list ? env->CallIntMethod(list, g_api.m(47, 0x20)) : 0;   // size
            for (int j = 0; j < n; ++j) {
                jobject p = env->CallObjectMethod(list, g_api.m(17, 0x20), j);     // get
                if (!p) continue;   // RECON guard: FUN_1800dd340 goes on with a null particle (0x1800dd849 / 0x1800dd993 / 0x1800ddabf)
                int type = 0;
                if (env->IsInstanceOf(p, g_api.cls(0x2f0)) || env->IsInstanceOf(p, g_api.cls(0x2f8))) type = 1;
                if (env->IsInstanceOf(p, g_api.cls(0x308))) type = 2;
                // Re-read per particle: player z, y(-2), x, then particle x, y, z
                // (0x1800dd8f7..0x1800dd941).
                const double pz = pos(env, player, 2);
                const double py2 = pos(env, player, 1) - 2.0;
                const double px = pos(env, player, 0);
                const double x = pos(env, p, 0), y = pos(env, p, 1), z = pos(env, p, 2);
                const double dy = y - py2;
                const float dist = static_cast<float>(std::sqrt(dy * dy + (x - px) * (x - px) + (z - pz) * (z - pz)));
                const int id = env->GetIntField(p, g_api.f(kEntity, 0x48));
                if (m_particleSeen.find(id) == m_particleSeen.end()) {
                    bool shift = type != 0;
                    if (type == 2 && dist < 1.0f) { m_particleSeen[id] = 1; shift = false; }
                    if (shift) {
                        // yawTo inputs re-read: z, x, z, x (0x1800dda24..0x1800dda47).
                        const double yz2 = pos(env, p, 2), yx2 = pos(env, p, 0);
                        const double yz1 = pos(env, player, 2), yx1 = pos(env, player, 0);
                        const float yaw = static_cast<float>(yawTo(yx1, yz1, yx2, yz2) + static_cast<float>(turn));
                        const double a = (yaw / 180.0) * kPi;
                        const double dx = std::cos(a) * k, dz = std::sin(a) * k;
                        setD(env, p, kEntity, 0x20, pos(env, p, 0) - dx);   // re-read 0x1800dda95
                        setD(env, p, kEntity, 0x30, pos(env, p, 2) - dz);   // re-read 0x1800ddaca
                        setD(env, p, kEntity, 0x58, getD(env, p, kEntity, 0x58) - dx);
                        setD(env, p, kEntity, 0x68, getD(env, p, kEntity, 0x68) - dz);
                    }
                }
                env->DeleteLocalRef(p);
            }
            if (list) env->DeleteLocalRef(list);
        }
    }
    // FUN_1800dd340 has no ExceptionCheck/ExceptionClear and no Push/PopLocalFrame (its holders
    // delete their local refs); the frame here only stands in for those holders.
    env->PopLocalFrame(nullptr);
}

// FUN_1800dc230
void Reach::onRenderTickStart(JNIEnv* env) {
    if (!m_misplace.bValue) return;
    JniRef mc(env, mcInstance(env));
    JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
    // 0x1800dc230: the only exit test is `(**(code**)*holder)(holder)` on the +0x20 WORLD holder
    // (the one later passed to FUN_180143e70); the +0x18 player holder is never tested. Below
    // 0x23 a null player's posX/posZ read 0 (discarded distance only).
    if (world.isNull()) return;
    if (player.isNull() && g_api.version() >= 0x23) return;   // RECON guard: the 0x23+ pos read
                                                              // calls getPositionVec() on null
    forOtherPlayers(env, world.get(), [&](jobject e) {
        const int id = env->GetIntField(e, g_api.f(kEntity, 0x48));
        // Discarded distance: pz, px, ez, ex + hypot (0x1800dc6bf..0x1800dc6f2).
        {
            const double qz = pos(env, player.get(), 2), qx = pos(env, player.get(), 0);
            const double rz = pos(env, e, 2), rx = pos(env, e, 0);
            (void)std::hypot(qx - rx, qz - rz);
        }
        Shift& s = m_shift[id];
        capture(env, e, s);
        setD(env, e, kEntity, 0x20, s.sx);
        setD(env, e, kEntity, 0x30, s.sz);
        setD(env, e, kEntity, 0x58, s.sLastX);
        setD(env, e, kEntity, 0x68, s.sLastZ);
        setD(env, e, kPlayer, 0x18, s.sChaseX);
        setD(env, e, kPlayer, 0x28, s.sChaseZ);
        resetPosition(env, e);
    });
}

// FUN_1800dcc40
void Reach::onRenderTick(JNIEnv* env) {
    if (!m_misplace.bValue) return;
    env->PushLocalFrame(0x32);
    jobject mc = mcInstance(env);
    jobject world = mc ? env->GetObjectField(mc, g_game.fWorld) : nullptr;
    if (world) {
        for (auto& kv : m_shift) {
            jobject e = env->CallObjectMethod(world, g_api.m(kWorld, 0x30), kv.first);
            if (e && env->IsInstanceOf(e, g_api.cls(0xe8))) {
                Shift& s = kv.second;
                s.prevSx = s.sx;
                s.prevSz = s.sz;
                setD(env, e, kEntity, 0x20, s.x);
                setD(env, e, kEntity, 0x30, s.z);
                setD(env, e, kEntity, 0x58, s.lastX);
                setD(env, e, kEntity, 0x68, s.lastZ);
                setD(env, e, kPlayer, 0x18, s.chaseX);
                setD(env, e, kPlayer, 0x28, s.chaseZ);
                resetPosition(env, e);
            }
            if (e) env->DeleteLocalRef(e);
        }
    }
    env->PopLocalFrame(nullptr);
}

// FUN_1800df980
void Reach::onDisableJni(JNIEnv*) { m_shift.clear(); }

} // namespace payload
