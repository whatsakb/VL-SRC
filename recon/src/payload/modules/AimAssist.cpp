// Payload-side AimAssist -- reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0x2 -- VERIFIED: all 16 payload settings match the exe reconstruction on type,
//               idx and default. The exe's 17th (bool 7 "Targeting options") is a GUI group
//               container and is never synced.
//   ctor        FUN_180017820
//   vtable      PTR_FUN_1801d9ab0: [0] = FUN_1800181f0, [13] = FUN_18001a570
//   See PAYLOAD_UNDERSTANDING.md section 22.
//
// Notes (audit 2026-12-03, dumps/asm_verify/AN_approx.md):
//   FUN_18015fab0 (RenderState::refreshCamera) is called at 0x180019ac5 and 0x18001a197. Its
//                 result (render state +0x10..+0x20) is not read by slot 0: FUN_18013c630 /
//                 FUN_18013c8c0 / FUN_1800fd9c0 / FUN_1800fa360 / FUN_1800fcc50 / FUN_1800fdb40
//                 read the entities live. Side effect only, as here. (FUN_1800fd950 and
//                 FUN_1800fd9c0 make their own refresh call at 0x1800fd982 / 0x1800fd9fb,
//                 which Helpers.cpp angleTo / yawDelta reproduce.)
//   Version globals: FUN_18013c310 tests DAT_1802d6f50 (0x18013c458); only the inline eye Y
//                 of FUN_1800fdb40 (0x1800fdc9b) / FUN_1800fdde0 (0x1800fdf35) reads
//                 DAT_1802d72d0. Api has no DAT_1802d72d0 accessor; it is FUN_180025b30()
//                 stored at 0x18017192e, i.e. the same value as g_api.version(). See ver72d0().
//   DAT_1802d6f95 (in-game GUI open) is owned by InGameGui.cpp.
//   The original keeps all of this state in plain globals shared between the slot-0 thread and
//   the render thread, with no locking. This translation does the same.
#include "AimAssist.h"
#include "../RenderState.h"
#include "../Bridge.h"
#include "ItemFilters.h"
#include "ClickerBase.h"   // attackKeyHeld = FUN_1800fb510
#include "ModuleUtil.h"
#include "../Api.h"
#include "../Helpers.h"
#include <cmath>
#include <string>

namespace payload {

namespace {

constexpr double kPi = 3.141592653589793;

// --- persisted state (the original's globals) -----------------------------------------
jobject g_target = nullptr;      // DAT_1802d7008, a global-ref holder
int    g_breakCooldown = 0;      // DAT_18a2f89e8 (BreakBlocks: 250 ticks after hitting a block)
int    g_retargetTicks = 0;      // DAT_1802d6f90 (re-pick after 700 ticks without ClickAim)
float  g_pendYaw = 0.f;          // DAT_1802d6fd0  -- consumed by slot 13
float  g_pendPitch = 0.f;        // DAT_1802d6fcc  -- consumed by slot 13
int    g_driftX = 0, g_driftY = 0;          // DAT_1802d6fbc / DAT_1802d6fb8 (idle drift, px)
int    g_driftTimer = 0;                    // DAT_1802d6fc0
int    g_driftDirX = 0, g_driftDirY = 0;    // DAT_1802d6fc8 / DAT_1802d6fc4
float  g_yawBoost = 0.f;         // DAT_1802d6fb4
float  g_pitchBoost = 0.f;       // DAT_1802d6fb0
int    g_windowTicks = 0;        // DAT_1802d6fd4
float  g_yawStep = 0.f;          // DAT_1802d6fd8 (previous window's yaw sum)
float  g_yawSum = 0.f;           // DAT_1802d6fdc
float  g_pitchStep = 0.f;        // DAT_1802d6fe0
float  g_pitchSum = 0.f;         // DAT_1802d6fe4
int    g_angleTicks = 0;         // DAT_1802d6fe8
double g_lastAngle = 0.0;        // DAT_1802d6ff0
bool   g_lastPitchDown = false;  // DAT_1802d6f02
bool   g_lastYawLeft = false;    // DAT_1802d6f03
double g_prevTX = 0.0, g_prevTZ = 0.0;            // DAT_1802d7000 / DAT_1802d6ff8
double g_aimX = 0.0, g_aimY = 0.0, g_aimZ = 0.0;  // DAT_1802d6fa8 / fa0 / f98 (for slot 13)


// chatColor index -> colour-code character (FUN_1800f1980's switch; FUN_1800f1650 inverts it).
constexpr char kColorCode[16] = {'4','c','6','e','2','a','b','3','1','9','d','5','f','7','8','0'};
constexpr char16_t kSection = 0x00a7;   // the section sign

// --- small accessors ------------------------------------------------------------------
// FUN_18013c030 / FUN_18013c4c0: `cmp DAT_1802d6f50, 0x23; jl` (0x18013c045, 0x18013c4d5) --
// below 0x23 the posX/posZ fields (acc 2 +0x20 / +0x30), from 0x23 on getPositionVec()
// (acc 2 +0x178) and its x/z (acc 14 +0x10 / +0x20).
double posAxis(JNIEnv* env, jobject e, int axis) {
    if (g_api.version() < 0x23) return env->GetDoubleField(e, g_api.f(2, 0x20 + axis * 8));
    jobject v = env->CallObjectMethod(e, g_api.m(2, 0x178));
    const double r = v ? env->GetDoubleField(v, g_api.f(14, 0x10 + axis * 8)) : 0.0;
    if (v) env->DeleteLocalRef(v);
    return r;
}
double posX(JNIEnv* env, jobject e)  { return posAxis(env, e, 0); }     // FUN_18013c030
double posZ(JNIEnv* env, jobject e)  { return posAxis(env, e, 2); }     // FUN_18013c4c0
double lastX(JNIEnv* env, jobject e) { return env->GetDoubleField(e, g_api.f(2, 0x58)); }
double lastZ(JNIEnv* env, jobject e) { return env->GetDoubleField(e, g_api.f(2, 0x68)); }

void dropTarget(JNIEnv* env) {   // FUN_180015dd0 on the holder, then DAT_1802d7008 = 0
    if (g_target) env->DeleteGlobalRef(g_target);
    g_target = nullptr;
}

void zeroPending() {             // LAB_1800188d9
    g_pendYaw = 0.f; g_driftDirX = 0; g_driftDirY = 0;
    g_driftX = 0; g_driftY = 0; g_pendPitch = 0.f;
}

bool chance(int pct) { return randInt(0, 100) < pct; }   // FUN_180017800

float partialTicks(JNIEnv* env, jobject mc) {   // FUN_180139ab0 (mc.timer) + FUN_18016b980
    jobject timer = env->GetObjectField(mc, g_api.f(0, 0x88));
    const float pt = timer ? env->GetFloatField(timer, g_api.f(50, 0x10)) : 0.f;
    if (timer) env->DeleteLocalRef(timer);
    return pt;
}

// (pos - last) * pt + last with a caller-supplied pt: the form FUN_1800fa360 inlines (it takes
// pt as a stack argument, 0x1800fa400).
// lastTickPos is read twice -- the value added, then the value subtracted (0x1800fa3c1 /
// 0x1800fa3f5; same in FUN_18013c630 at 0x18013c83a / 0x18013c867): (pos - l2) * pt + l1.
double lerpX(JNIEnv* env, jobject e, float pt) {
    const double l1 = lastX(env, e), l2 = lastX(env, e);
    return (posX(env, e) - l2) * static_cast<double>(pt) + l1;
}
double lerpZ(JNIEnv* env, jobject e, float pt) {
    const double l1 = lastZ(env, e), l2 = lastZ(env, e);
    return (posZ(env, e) - l2) * static_cast<double>(pt) + l1;
}

// FUN_18013c630 / FUN_18013c8c0: render-interpolated X / Z. Each call fetches mc.timer's
// renderPartialTicks itself (0x18013c683..0x18013c771: getMinecraft, GetObjectField +0x88,
// GetFloatField acc 50 +0x10) -- the slot-0 thread runs beside the render thread, so pt is
// re-read per call rather than shared.
double interpX(JNIEnv* env, jobject e) { return lerpX(env, e, partialTicks(env, mu::minecraft(env))); }
double interpZ(JNIEnv* env, jobject e) { return lerpZ(env, e, partialTicks(env, mu::minecraft(env))); }

// The two version globals the eye-Y code reads. Both hold FUN_180025b30() (DAT_1802d6f50 via
// 0x180011d0f, DAT_1802d72d0 via 0x18017192e). The only other write is 6f50 = 0xd at 0x18015118c
// in variant A. ver72d0() reads Api::version72d0 (set at the 0x18017192e point in Entry.cpp).
int ver6f50() { return g_api.version(); }
int ver72d0() { return g_api.version72d0(); }   // DAT_1802d72d0

// boundingBox.minY + getEyeHeight(). Three copies: FUN_18013c310 (tests DAT_1802d6f50,
// 0x18013c458), the inline one in FUN_1800fdb40 (DAT_1802d72d0, 0x1800fdc9b) and the one in
// FUN_1800fdde0 (DAT_1802d72d0, 0x1800fdf35). `ver` is the global that copy reads. When it is
// 0xd, an instance of class-table +0x58 (the client player) uses posY instead (FUN_18013c1a0,
// which does its own DAT_1802d6f50 < 0x23 test, 0x18013c1b5). On that version its posY is
// already at eye level.
double eyeY(JNIEnv* env, jobject e, int ver) {
    // bbox / minY / getEyeHeight are read BEFORE the version test (0x18013c359, 0x18013c3d4,
    // 0x18013c3fc, then cmp at 0x18013c458).
    jobject bb = env->GetObjectField(e, g_api.f(2, 0x10));
    const double minY = bb ? env->GetDoubleField(bb, g_api.f(16, 0x18)) : 0.0;
    if (bb) env->DeleteLocalRef(bb);
    const double eye = minY + env->CallFloatMethod(e, g_api.m(2, 0x140));
    if (ver == 0xd && env->IsInstanceOf(e, g_api.cls(0x58)))   // 0x18013c47f
        return posAxis(env, e, 1);                              // FUN_18013c1a0
    return eye;
}

// FUN_18013cf40: motionY (> 0x19: the motion Vec3 at +0xe0, then y).
double motionY(JNIEnv* env, jobject e) {
    if (g_api.version() > 0x19) {
        jobject v = env->GetObjectField(e, g_api.f(2, 0xe0));
        const double y = v ? env->GetDoubleField(v, g_api.f(14, 0x18)) : 0.0;
        if (v) env->DeleteLocalRef(v);
        return y;
    }
    return env->GetDoubleField(e, g_api.f(2, 0x80));
}

// FUN_18013cb90: height (> 0x19: EntitySize at +0xd8, then accessor 68 +0x10).
float height(JNIEnv* env, jobject e) {
    if (g_api.version() > 0x19) {
        jobject s = env->GetObjectField(e, g_api.f(2, 0xd8));
        const float h = s ? env->GetFloatField(s, g_api.f(68, 0x10)) : 0.f;
        if (s) env->DeleteLocalRef(s);
        return h;
    }
    return env->GetFloatField(e, g_api.f(2, 0x50));
}

float wrap180(float v) {
    if (180.0f <= v) v -= 360.0f;
    if (v < -180.0f) v += 360.0f;
    return v;
}

// FUN_1800fdb40(env, from, x, y, z): signed pitch error to the point.
double pitchError(JNIEnv* env, jobject from, double x, double y, double z) {
    const double ey = eyeY(env, from, ver72d0());   // inline copy, cmp DAT_1802d72d0 at 0x1800fdc9b
    const double dx = x - posX(env, from), dz = z - posZ(env, from);
    const double a = std::atan2(y - ey, std::sqrt(dz * dz + dx * dx));
    const float pitch = env->GetFloatField(from, g_api.f(2, 0x40));
    return wrap180(std::fmod(pitch - static_cast<float>(-((a * 180.0) / kPi)), 360.0f));
}

// FUN_1800fdde0(env, from, target): pitchError toward the target's eye.
double pitchErrorTo(JNIEnv* env, jobject from, jobject target) {
    // Read order eyeY, posZ (0x1800fdf78), posX (0x1800fdf83).
    const double ey = eyeY(env, target, ver72d0());   // inline copy, cmp DAT_1802d72d0 at 0x1800fdf35
    const double z = posZ(env, target);
    const double x = posX(env, target);
    return pitchError(env, from, x, ey, z);
}

// FUN_1800fa360(env, from, x, z, pt): true when the signed yaw to (x, z), seen from `from`'s
// interpolated position, is negative.
bool yawIsNegative(JNIEnv* env, jobject from, double x, double z, float pt) {
    const double dx = x - lerpX(env, from, pt);
    const double dz = z - lerpZ(env, from, pt);
    // Branches as at 0x1800fa4ad..0x1800fa548 (comisd, so a NaN dx/dz falls through to 0).
    double yaw = 0.0;
    if (dz > 0.0 && (dx > 0.0 || dx < 0.0)) {
        yaw = (-std::atan(dx / dz) * 180.0) / kPi;
    } else if (dz < 0.0) {
        if (dx > 0.0)      yaw = std::atan(dz / dx) * 180.0 / kPi - 90.0;
        else if (dx < 0.0) yaw = std::atan(dz / dx) * 180.0 / kPi + 90.0;
    }
    const double r = std::fmod(yaw - env->GetFloatField(from, g_api.f(2, 0x38)), 360.0);
    return wrap180(std::fmod(static_cast<float>(r), 360.0f)) < 0.0f;
}

// FUN_1800fcc50(env, player, box, dx, dy, dz, &x, &y, &z, &dist): the point of the target's
// box (shifted by dx/dy/dz) closest to the player's eye, clamped per axis. X and Z get +0.01
// when the eye coordinate already lies inside the box. Eye = posX, getPositionEyes(0).y, posZ.
void aimPoint(JNIEnv* env, jobject player, jobject box, double dx, double dy, double dz,
              double& ox, double& oy, double& oz, double& dist) {
    auto bf = [&](int off) { return env->GetDoubleField(box, g_api.f(16, off)); };
    const double minX = bf(0x10) + dx, minY = bf(0x18) + dy, minZ = bf(0x20) + dz;
    const double maxX = bf(0x28) + dx, maxY = bf(0x30) + dy, maxZ = bf(0x38) + dz;
    const double ex = posX(env, player);
    jobject eye = env->CallObjectMethod(player, g_api.m(3, 0x30), 0.0);
    const double ey = eye ? env->GetDoubleField(eye, g_api.f(14, 0x18)) : 0.0;
    if (eye) env->DeleteLocalRef(eye);
    const double ez = posZ(env, player);
    auto clamp = [](double v, double lo, double hi) { return v > hi ? hi : (v < lo ? lo : v); };
    ox = clamp(ex, minX, maxX);
    oy = clamp(ey, minY, maxY);
    oz = clamp(ez, minZ, maxZ);
    if (ox == ex) ox = ex + 0.01;
    if (oz == ez) oz = ez + 0.01;
    dist = std::sqrt((ey - oy) * (ey - oy) + (ex - ox) * (ex - ox) + (ez - oz) * (ez - oz));
}

// Entity.getDisplayName() -> getFormattedText() as UTF-16, at most 255 units (the original
// reads into a 256-short buffer).
std::u16string displayName16(JNIEnv* env, jobject e) {
    std::u16string r;
    jobject comp = env->CallObjectMethod(e, g_api.m(2, 0x118));
    if (!comp) return r;
    jstring s = static_cast<jstring>(env->CallObjectMethod(comp, g_api.m(31, 0x10)));
    env->DeleteLocalRef(comp);
    if (!s) return r;
    jsize n = env->GetStringLength(s);
    if (n > 255) n = 255;   // RECON guard: the original copies the full length into a 256-char stack buffer (0x1800f9c57..0x1800f9c87), no clamp
    r.resize(static_cast<size_t>(n));
    if (n) env->GetStringRegion(s, 0, n, reinterpret_cast<jchar*>(&r[0]));
    env->DeleteLocalRef(s);
    return r;
}

// Position of the colour code: a name that starts with section-r then section-X has it at
// index 3; a name that starts with section-X has it at index 1.
size_t codePos(const std::u16string& n) { return n.size() > 1 && n[1] == u'r' ? 3 : 1; }

// FUN_1800f99f0(env, entity): the same-team test for "Teams by server". Same colour code on
// both display names -> true; otherwise playerTeam.isSameTeam(entityTeam), false if either
// team is null.
bool sameServerTeam(JNIEnv* env, jobject player, jobject e) {
    if (!e || !env->IsInstanceOf(e, g_api.cls(0xe8))) return false;
    // Player's name first (0x1800f9bcf..0x1800f9c7b), then the entity's (0x1800f9d15..0x1800f9dc1).
    const std::u16string pn = displayName16(env, player);
    const std::u16string en = displayName16(env, e);
    if (!en.empty() && !pn.empty() && en[0] == kSection && pn[0] == kSection) {
        // The position comes from the PLAYER's name (local_448 = thePlayer; the 'r' test is
        // local_448[1]). Both names sit in 256-short stack buffers with a 0 written at [len]
        // (GetStringRegion + "local_448[iVar14] = 0"), so index len compares as 0 -- two names
        // ending right at the code position are "same team". The buffers are NOT zeroed
        // (FUN_1800f99f0 has no memset, unlike FUN_1800f1980/FUN_1800f1650), so past the
        // terminator the original reads stale stack; that case returns false here.
        const size_t p = codePos(pn);
        if (p <= en.size() && p <= pn.size()) {
            const char16_t a = p < en.size() ? en[p] : u'\0';
            const char16_t b = p < pn.size() ? pn[p] : u'\0';
            if (a == b) return true;
        }
    }
    jobject et = env->CallObjectMethod(e, g_api.m(4, 0x50));                  // getTeam
    jobject pt = et ? env->CallObjectMethod(player, g_api.m(4, 0x50)) : nullptr;
    bool same = false;
    if (et && pt) {
        // getTeam is fetched again for both before isSameTeam (0x1800fa0b5 entity,
        // 0x1800fa123 player, isSameTeam at 0x1800fa198).
        jobject et2 = env->CallObjectMethod(e, g_api.m(4, 0x50));
        jobject pt2 = env->CallObjectMethod(player, g_api.m(4, 0x50));
        if (pt2) same = env->CallBooleanMethod(pt2, g_api.m(20, 0x10), et2) != JNI_FALSE;   // RECON guard: no null test at 0x1800fa198
        if (pt2) env->DeleteLocalRef(pt2);
        if (et2) env->DeleteLocalRef(et2);
    }
    if (pt) env->DeleteLocalRef(pt);
    if (et) env->DeleteLocalRef(et);
    return same;
}

// FUN_1800f1980(entity): its display-name colour code equals the selected team colour.
bool sameColor(JNIEnv* env, jobject e, int colorIdx) {
    const std::u16string n = displayName16(env, e);
    // The name sits in a zeroed 0x200-byte buffer and is measured with a wcslen loop
    // (0x1800f1b9a..0x1800f1baf, then `cmp rax, 3; jbe`): the length ends at the first U+0000, not at
    // GetStringLength.
    const size_t len = std::char_traits<char16_t>::length(n.c_str());
    if (len < 4 || n[0] != kSection) return false;
    // Index outside 0..15 -> 'f' (the switch default).
    const char code = colorIdx >= 0 && colorIdx < 16 ? kColorCode[colorIdx] : 'f';
    return n[codePos(n)] == static_cast<char16_t>(code);
}

} // namespace

AimAssist::AimAssist() : PayloadModule(0x2) {
    // Registration order follows FUN_180017820.
    auto mkBool = [](Setting& s, int idx, bool v) { s.type = Setting::Bool; s.idx = idx; s.bValue = v; };
    auto mkInt  = [](Setting& s, int idx, int v)  { s.type = Setting::Int;  s.idx = idx; s.iValue = v; };
    mkBool(m_clickAim, 0, false);                                        // DAT_1802d7078
    m_whitelist.type = Setting::Whitelist; m_whitelist.idx = 6;          // DAT_1802d7070
    m_targetPriority.type = Setting::Enum; m_targetPriority.idx = 0xc;   // DAT_1802d7060
    m_targetPriority.selected = 0;
    mkBool(m_invisibles, 3, false);                                      // DAT_1802d7048
    mkBool(m_throughWalls, 5, true);                                     // DAT_1802d7040
    mkBool(m_breakBlocks, 0xb, false);                                   // DAT_1802d7010
    mkBool(m_teamsByColor, 8, false);                                    // DAT_1802d7038
    mkBool(m_autoDetect, 10, true);                                      // DAT_1802d7028
    m_teamColor.type = Setting::Enum; m_teamColor.idx = 9;               // DAT_1802d7030
    m_teamColor.selected = 0;   // chatColor: the original keeps it in the enum/colour list
    mkBool(m_teamsByServer, 2, false);                                   // DAT_1802d7020
    mkBool(m_aimWhileOnTarget, 6, false);                                // DAT_1802d7018
    mkBool(m_vertical, 4, false);                                        // DAT_1802d7068
    mkInt(m_horizontalSpeed, 0, 50);                                     // DAT_1802d7098
    makeRange(&m_distance, 1, 0, 5000, true);                            // DAT_1802d7090
    mkInt(m_maxAngle, 2, 100);                                           // DAT_1802d7088
    mkInt(m_verticalSpeed, 3, 50);                                       // DAT_1802d7080
    m_verticalSpeed.parent = &m_vertical;
    // FUN_180017820: Team colour (DAT_1802d7030[0x43]) and AutoDetect (DAT_1802d7028[0x43]) are
    // children of Teams by color (DAT_1802d7038), pushed into its child list in that order.
    m_teamColor.parent  = &m_teamsByColor;
    m_autoDetect.parent = &m_teamsByColor;

    addSetting(&m_clickAim);
    addSetting(&m_whitelist);
    addSetting(&m_targetPriority);
    addSetting(&m_invisibles);
    addSetting(&m_throughWalls);
    addSetting(&m_breakBlocks);
    addSetting(&m_teamsByColor);
    addSetting(&m_autoDetect);
    addSetting(&m_teamColor);
    addSetting(&m_teamsByServer);
    addSetting(&m_aimWhileOnTarget);
    addSetting(&m_vertical);
    addSetting(&m_horizontalSpeed);
    addSetting(&m_distance);
    addSetting(&m_maxAngle);
    addSetting(&m_verticalSpeed);
}

// ---------------------------------------------------------------------------------------
// vtable slot 0 -- FUN_1800181f0 (1143 lines). Target acquisition + aim accumulation.
// It only accumulates g_pendYaw / g_pendPitch; slot 13 applies them.
void AimAssist::onSlot0(JNIEnv* env) {
    if (env->PushLocalFrame(1000) != 0) return;   // RECON guard: 0x180018238 ignores the result
    jobject mc = mu::minecraft(env);
    jobject world = mc ? env->GetObjectField(mc, g_api.f(0, 0x20)) : nullptr;
    jobject player = world ? env->GetObjectField(mc, g_api.f(0, 0x18)) : nullptr;
    if (!world || !player) { env->PopLocalFrame(nullptr); return; }   // LAB_18001a526

    // Range halves: the int at +0x23c, cvtdq2ps, divss 1000.0f (float), cvtps2pd, then a double
    // compare against the (float) distance (0x180018be9..0x180018c21, 0x1800190b7..0x1800190f7).
    // Re-read at every use: hi (+0x238) at 0x180018be9 / 0x1800190b7, then lo (+0x230) at
    // 0x180018c08 / 0x1800190da, each only reached when the hi test passed.
    auto hi = [this] { return static_cast<double>(static_cast<float>(m_distance.hiValue()) / 1000.0f); };
    auto lo = [this] { return static_cast<double>(static_cast<float>(m_distance.loValue()) / 1000.0f); };

    // --- gate -----------------------------------------------------------------------------
    bool pass = !g_guiOpen;
    if (pass && m_breakBlocks.bValue) {
        jobject pc = env->GetObjectField(mc, g_api.f(0, 0x30));          // playerController
        const bool hitting = pc && env->GetBooleanField(pc, g_api.f(12, 0x10));
        if (hitting)                                    { g_breakCooldown = 250; pass = false; }
        else if (g_breakCooldown >= 1 && --g_breakCooldown >= 1) pass = false;
    }
    if (pass && m_whitelist.wlEnabled && !itemfilter::heldWhitelisted(env, player, m_whitelist))
        pass = false;
    if (!pass) { zeroPending(); env->PopLocalFrame(nullptr); return; }

    const bool mouseDown = attackKeyHeld(env);                           // FUN_1800fb510
    if (!mouseDown && m_clickAim.bValue) {
        dropTarget(env);
        zeroPending();
        env->PopLocalFrame(nullptr);
        return;
    }

    // --- revalidate the current target --------------------------------------------------
    if (g_target) {
        bool keep = false;
        if (!env->GetBooleanField(g_target, g_api.f(2, 0x70))) {         // isDead
            const float d = distanceToEntity(env, player, g_target);
            keep = d < hi() && lo() < d;
        }
        if (!keep) { zeroPending(); dropTarget(env); }
    }

    // LAB_180018c6f: search unless ClickAim is on and (the mouse is up or a target is held).
    // The original polls FUN_1800fb510 a second time here (0x180018c8a), only when ClickAim is on.
    if (!m_clickAim.bValue || (attackKeyHeld(env) && !g_target)) {
        int bestId = 0;
        env->PushLocalFrame(500);
        int best = 999;
        jobject coll = g_api.version() < 0x1a
            ? env->GetObjectField(world, g_game.fLoadedEntityList)
            : env->CallObjectMethod(world, g_game.mGetEntities);          // FUN_180143e70
        jobject it = coll ? env->CallObjectMethod(coll, g_game.mIterator) : nullptr;
        while (it && env->CallBooleanMethod(it, g_game.mHasNext)) {
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            jobject e = env->CallObjectMethod(it, g_game.mNext);
            if (!e) continue;
            const bool skip = [&] {
                if (env->IsSameObject(e, player)) return true;
                if (!env->IsInstanceOf(e, g_api.cls(0xe8))) return true;     // EntityOtherPlayerMP
                // getDistanceToEntity is called twice (0x180019068 -> score, 0x1800190a4 ->
                // range test); a NaN distance fails both comisd tests and is skipped.
                const float dScore = distanceToEntity(env, player, e);
                const float d = distanceToEntity(env, player, e);
                if (!(d < hi()) || !(lo() < d)) return true;
                if (env->CallBooleanMethod(e, g_api.m(2, 0x120), 5) && !m_invisibles.bValue)
                    return true;                                             // getFlag(5) invisible
                if (isFriend(env, e)) return true;                           // FUN_180102ff0
                const double ang = angleTo(env, player, e);                  // FUN_1800fd950
                if (static_cast<int>(ang) > m_maxAngle.iValue / 2) return true;
                const float score = m_targetPriority.selected == 0          // "FOV"
                    ? static_cast<float>(static_cast<int>(ang)) : dScore;
                if (!m_throughWalls.bValue &&
                    !env->CallBooleanMethod(player, g_api.m(3, 0x48), e)) return true;  // canEntityBeSeen
                if (m_teamsByServer.bValue && sameServerTeam(env, player, e)) return true;
                if (m_teamsByColor.bValue && sameColor(env, e, m_teamColor.selected)) return true;
                if (score < static_cast<float>(best)) {
                    bestId = env->GetIntField(e, g_api.f(2, 0x48));          // entityId
                    best = static_cast<int>(score);
                }
                return false;
            }();
            (void)skip;
            env->DeleteLocalRef(e);
        }
        env->PopLocalFrame(nullptr);

        auto adopt = [&] {                                                // world.getEntityByID
            jobject t = env->CallObjectMethod(world, g_api.m(10, 0x30), bestId);
            if (t) { g_target = env->NewGlobalRef(t); env->DeleteLocalRef(t); }
        };
        // NOTE: when getEntityByID returns null the original still installs a holder with a
        // null reference in DAT_1802d7008 (and goes on to aim at it this tick); the recon
        // leaves g_target null instead.
        if (bestId != 0) {
            if (m_clickAim.bValue) {
                dropTarget(env);
                adopt();
            } else if (++g_retargetTicks > 700 || !g_target) {
                dropTarget(env);
                adopt();
                g_retargetTicks = 0;
            }
        } else {
            dropTarget(env);
        }
    }

    // LAB_1800198fe / LAB_18001990c: aim only with a target and no screen open.
    bool aiming = false;
    if (g_target) aiming = env->GetObjectField(mc, g_api.f(0, 0x58)) == nullptr;  // currentScreen
    if (!aiming) { zeroPending(); env->PopLocalFrame(nullptr); return; }

    // --- aiming ---------------------------------------------------------------------------
    if (++g_windowTicks > 10) {
        g_pitchStep = g_pitchSum; g_yawStep = g_yawSum;
        g_yawSum = 0.f; g_pitchSum = 0.f; g_windowTicks = 0;
    }
    if (g_driftX == 0 && g_driftY == 0) {                                 // idle drift
        ++g_driftTimer;
        if (randInt(0, 50) + 250 <= g_driftTimer) {
            g_driftTimer = randInt(-50, -10);
            g_driftDirX = randInt(-1, 1);
            g_driftDirY = randInt(-1, 1);
            if (g_driftDirY == 0) g_driftDirY = randInt(-1, 1);
        }
        randInt(0, 10); randInt(0, 10);                                   // drawn and discarded
        int dx = randInt(0, 10) > 1 ? g_driftDirX : 0;
        int dy = randInt(0, 10) < 2 ? 0 : g_driftDirY;
        if (g_driftTimer < 0) { dx = 0; dy = 0; }
        if (randInt(0, randInt(20, 50)) == 1) { g_driftX += dx; g_driftY += dy; }
        if ((g_pendYaw > 0.f && g_driftX < 0) || (g_pendYaw < 0.f && g_driftX > 0)) g_driftX = 0;
    }

    jobject target = g_target;
    const float pt = partialTicks(env, mc);       // 0x180019a8d; passed to FUN_1800fa360 only
    RenderState::instance().refreshCamera(env);   // FUN_18015fab0 (0x180019ac5); result unused
    const double tx = interpX(env, target);       // FUN_18013c630 (own pt read)
    const double tz = interpZ(env, target);       // FUN_18013c8c0
    double vx = tx - g_prevTX, vz = tz - g_prevTZ;
    g_prevTZ = tz; g_prevTX = tx;                 // 0x180019b15 / 0x180019b22
    // The box is read after the g_prev stores, in either branch (0x180019b41 / 0x180019c52).
    jobject box = env->GetObjectField(target, g_api.f(2, 0x10));         // FUN_18013bbe0
    if (!box) { env->PopLocalFrame(nullptr); return; }   // RECON guard: no null-box exit in FUN_1800181f0

    double ax, ay, az, adist, pitchErr;   // pitchErr is xmm12 in the original
    bool yawLeft, pitchDown;              // cVar2 / bVar1
    if (!m_aimWhileOnTarget.bValue) {
        vx *= 1.6; vz *= 1.6;                                             // lead the target
        aimPoint(env, player, box, vx, 0.0, vz, ax, ay, az, adist);
        pitchErr = pitchError(env, player, tx, ay, tz);
        g_aimX = tx; g_aimZ = tz; g_aimY = ay;
        yawLeft = yawIsNegative(env, player, tx + vx, tz + vz, pt);
        pitchDown = pitchErr < 0.0;
    } else {
        aimPoint(env, player, box, vx, 0.0, vz, ax, ay, az, adist);
        pitchErr = pitchError(env, player, tx, ay, tz);
        g_aimX = ax; g_aimZ = az; g_aimY = ay;
        yawLeft = yawIsNegative(env, player, ax, az, pt);
        pitchDown = pitchError(env, player, g_aimX, g_aimY, g_aimZ) < 0.0;
    }

    // FUN_18013c310 (DAT_1802d6f50) on the player (0x180019d64), then on the target (0x180019d73).
    if (motionY(env, player) > 0.0) {
        const double eyeP = eyeY(env, player, ver6f50());
        if (eyeP > eyeY(env, target, ver6f50())) g_aimY -= height(env, target) * 0.5f;
    }

    const double angle = angleTo(env, player, target);
    float yawStep = static_cast<float>((randInt(0, 2) + 1.0f) + angle / 50.0);
    const double pitchBase = randInt(0, 2) + 1.0f;
    const double absPitch = std::fabs(pitchErr);
    if (std::fabs(angle - g_lastAngle) > 6.0) yawStep = static_cast<float>(angle / 35.0 + yawStep);

    const float dist = distanceToEntity(env, player, target);
    const float distF = (9.0f - dist) / 2.5f - 2.0f;
    // maxsd(0.0, distF) at 0x180019ed5 returns distF when it is NaN.
    float step = (0.f > distF ? 0.f : distF) + yawStep;
    // The < 0.5 test calls getDistanceToEntity again (0x180019f00; comiss 0.5, d).
    if (0.5f > distanceToEntity(env, player, target)) step /= 5.0f;
    step /= 90.0f;
    float pStep = static_cast<float>(pitchBase + absPitch / 50.0) / 90.0f;
    if (yawLeft) step = -step;
    if (!pitchDown) pStep = -pStep;

    float yawSum = g_yawSum;
    if (yawLeft != g_lastYawLeft) { g_yawStep = -g_yawStep; g_pendYaw = 0.f; yawSum = -g_yawSum; }
    float yawW = g_yawStep;
    float pitchSum = g_pitchSum;
    if (pitchDown != g_lastPitchDown) { g_pitchStep = -g_pitchStep; g_pendPitch = 0.f; pitchSum = -g_pitchSum; }
    float pitchW = g_pitchStep;
    if (!m_aimWhileOnTarget.bValue && absPitch - 10.0 < 5.0) {
        pitchW *= 0.7f; pStep = 0.f; g_pitchStep = pitchW;
    }
    g_yawSum = yawSum + step;
    g_pitchSum = pitchSum + pStep;

    if (std::fabs(yawW) > 10.0f) { g_yawSum = 0.f; g_yawStep = 0.f; env->PopLocalFrame(nullptr); return; }
    yawW *= 0.2f;
    if (!m_aimWhileOnTarget.bValue && m_horizontalSpeed.iValue < 101) {
        jobject mi = env->GetObjectField(player, g_api.f(5, 0x10));      // movementInput
        const float strafe = mi ? env->GetFloatField(mi, g_api.f(21, 0x18)) : 0.f;   // moveStrafe
        // 0x18001a0a1..0x18001a0ae: comiss + ja, so a NaN strafe counts as "with".
        const bool with = yawLeft ? !(0.f > strafe) : !(strafe > 0.f);
        if (with && angle <= 9.0) yawW = static_cast<float>(yawW / (10.0 - angle));
    }
    if (std::isnan(yawW)) { g_yawSum = 0.f; g_yawStep = 0.f; env->PopLocalFrame(nullptr); return; }

    if (yawW == 0.f) {
        g_pendYaw = 0.f;
    } else {
        int sp = m_horizontalSpeed.iValue;
        if (chance(50)) { sp += randInt(4, 8); if (chance(40)) sp += randInt(1, 10); }
        // cvtdq2ps, cvtps2pd, divsd 10.0, cvtpd2ps (0x18001a171..0x18001a192).
        float speed = static_cast<float>(static_cast<double>(static_cast<float>(sp)) / 10.0);
        RenderState::instance().refreshCamera(env);   // FUN_18015fab0 (0x18001a197); result unused
        const double zNow = interpZ(env, target);   // FUN_18013c8c0 first (0x18001a19f),
        const double xNow = interpX(env, target);   // then FUN_18013c630 (0x18001a1aa)
        const float yd = static_cast<float>(yawDelta(env, player, xNow, zNow));   // FUN_1800fd9c0
        if (yd <= 10.0f) g_yawBoost = speed;
        if (0.f < g_yawBoost) {
            speed -= g_yawBoost / 3.0f;
            // 0x18001a1ee..0x18001a207: boost - yd/200.0 in double, then cvtpd2ps.
            g_yawBoost = static_cast<float>(static_cast<double>(g_yawBoost) - static_cast<double>(yd) / 200.0);
        }
        g_pendYaw = yawW * 5.0f * speed + g_pendYaw;
    }
    if (m_vertical.bValue) {
        const float pw = static_cast<float>(static_cast<double>(pitchW) * 0.2);   // mulsd 0.2 (0x18001a240)
        if (std::isnan(pw)) {          // exits without the bookkeeping below
            g_pitchSum = 0.f; g_pitchStep = 0.f;
            env->PopLocalFrame(nullptr);
            return;
        }
        if (pw == 0.f) {
            g_pendPitch = 0.f;
        } else {
            int sp = m_verticalSpeed.iValue;
            if (chance(50)) { sp += randInt(4, 8); if (chance(40)) sp += randInt(1, 10); }
            // cvtdq2ps, cvtps2pd, divsd 10.0, cvtpd2ps (0x18001a344..0x18001a356).
            float speed = static_cast<float>(static_cast<double>(static_cast<float>(sp)) / 10.0);
            const float pd = static_cast<float>(pitchErrorTo(env, player, target));   // signed
            if (pd <= 10.0f) g_pitchBoost = speed;
            if (0.f < g_pitchBoost) {
                speed -= g_pitchBoost / 3.0f;
                // 0x18001a38a..0x18001a3a2: double subtract, then cvtpd2ps.
                g_pitchBoost = static_cast<float>(static_cast<double>(g_pitchBoost) - static_cast<double>(pd) / 200.0);
            }
            g_pendPitch = g_pendPitch + pw * 5.0f * speed;
        }
    }
    g_lastPitchDown = pitchDown;
    g_lastYawLeft = yawLeft;
    if (++g_angleTicks > 10) { g_angleTicks = 0; g_lastAngle = angle; }
    env->PopLocalFrame(nullptr);
}

// ---------------------------------------------------------------------------------------
// vtable slot 13 -- FUN_18001a570 (275 lines). Applies the queued rotation through
// Entity.setAngles in whole "mouse pixel" steps scaled by the vanilla sensitivity factor
// (sens * 0.6 + 0.2)^3 * 8. The pitch sign is negated before version 0x1a.
void AimAssist::onRenderTickStart(JNIEnv* env) {
    if (env->PushLocalFrame(100) != 0) return;   // RECON guard: 0x18001a5a6 ignores the result
    jobject mc = mu::minecraft(env);
    jobject world = mc ? env->GetObjectField(mc, g_api.f(0, 0x20)) : nullptr;
    // RECON guard (`mc ?`): 0x18001a5d6.. reads world / player from an untested Minecraft.
    jobject player = mc ? env->GetObjectField(mc, g_api.f(0, 0x18)) : nullptr;
    jobject screen = world ? env->GetObjectField(mc, g_api.f(0, 0x58)) : nullptr;
    if (!world || screen || !player) { env->PopLocalFrame(nullptr); return; }

    if (m_autoDetect.bValue) {                                            // FUN_1800f1650
        // The name sits in a zeroed 0x200-byte buffer and is measured with a wcslen loop
        // (0x1800f17e0): the length ends at the first U+0000.
        const std::u16string n = displayName16(env, player);
        const size_t len = std::char_traits<char16_t>::length(n.c_str());
        if (len > 3 && n[0] == kSection) {                                // 0x1800f17e9 / 0x1800f17f8
            const char16_t c = n[codePos(n)];
            int idx = 0;                                                  // unmatched -> 0
            for (int i = 0; i < 16; ++i) if (c == static_cast<char16_t>(kColorCode[i])) idx = i;
            if (m_teamColor.selected != idx) {
                m_teamColor.selected = idx;                               // +0x264, 0x1800f18c3
                // Setting vtable 0x1801db7f8 [3] = FUN_1800f11d0(setting, 0, DAT_1802e1c48)
                // (0x1800f18c9): four lines, each std::to_string (FUN_1800da6d0) sent by
                // FUN_180164c90: 24, setting+0x210 (the module id, copied in by
                // FUN_180017590 at 0x1800175af), setting+0x20c (idx 9), setting+0x264.
                if (g_outbound) {   // RECON guard: DAT_1802e1c48 is passed unchecked
                    g_outbound->sendLine(std::to_string(24));
                    g_outbound->sendLine(std::to_string(id()));
                    g_outbound->sendLine(std::to_string(m_teamColor.idx));
                    g_outbound->sendLine(std::to_string(m_teamColor.selected));
                }
            }
        }
    }

    jobject gs = env->GetObjectField(mc, g_api.f(0, 0x50));              // gameSettings
    float sens = 0.f;
    // RECON guard (`if (gs)`): 0x18001a9e9 / 0x18001a9f8 read an untested GameSettings.
    // (Fixed 2026-12-05: a comment had swallowed "= g_api.version() < 0x1a", leaving sens 0.)
    if (gs) sens = g_api.version() < 0x1a
        ? env->GetFloatField(gs, g_api.f(22, 0x18))                       // mouseSensitivity
        : static_cast<float>(env->GetDoubleField(gs, g_api.f(22, 0x18)));

    const int yawPx = static_cast<int>(g_pendYaw);
    float pitchPx = g_api.version() > 0x19 ? g_pendPitch : -g_pendPitch;
    float f = sens * 0.6f + 0.2f;
    f = f * f * f * 8.0f;
    const double yawErr = yawDelta(env, player, g_aimX, g_aimZ);           // FUN_1800fd9c0
    const double pitchErr = pitchError(env, player, g_aimX, g_aimY, g_aimZ);
    if (m_aimWhileOnTarget.bValue) {
        if (yawErr < std::fabs(static_cast<float>(yawPx) * f))
            g_pendYaw = static_cast<float>(static_cast<int>(
                std::ceil(static_cast<double>(static_cast<int>(g_pendYaw / 10.0f)))));   // divss 10.0f (0x18001ab45)
        const double lim = std::fabs(static_cast<float>(static_cast<int>(pitchPx)) * f);
        if (std::fabs(pitchErr) < lim) g_pendPitch = 0.f;
    }
    if (g_pendYaw != 0.f || g_pendPitch != 0.f) {
        g_pendYaw += static_cast<float>(g_driftX);
        g_pendPitch += static_cast<float>(g_driftY);
    }
    if (yawErr < 0.5 && (std::fabs(pitchErr) < 0.5 || !m_vertical.bValue)) {
        g_pendYaw = 0.f; g_pendPitch = 0.f;
    }
    pitchPx = g_api.version() > 0x19 ? g_pendPitch : -g_pendPitch;
    env->CallVoidMethod(player, g_api.m(2, 0x110),                        // setAngles / rotateTowards
                        static_cast<jdouble>(static_cast<float>(static_cast<int>(g_pendYaw)) * f),
                        static_cast<jdouble>(static_cast<float>(static_cast<int>(pitchPx)) * f));
    g_pendYaw = 0.f; g_pendPitch = 0.f; g_driftX = 0; g_driftY = 0;
    env->PopLocalFrame(nullptr);
}

// ---------------------------------------------------------------------------------------
// Slot-0 dispatcher (FOUND 2026-12-02). Variant B's app vtable 0x1801dee28 [0] = FUN_180171d00
// does CreateThread(FUN_180171c30). That thread attaches to the VM (FUN_180009790 /
// FUN_1801368d0). While the app's running flag DAT_1802e1cb0+0x31 is set (it is cleared by the
// teardown FUN_180009b20), it does Sleep(1) and then calls vtable[0](module, env) on every
// module in the container whose +0x08 enabled flag is set (call site 0x180171cbb). AimAssist is
// the only module that overrides slot 0, so this is a ~1 ms AimAssist tick on its own JNI
// thread. On exit: detach (FUN_180136940) and ExitThread.

} // namespace payload
