// Payload-side Tracers — reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0xc  (VERIFIED: 8/8 settings match on idx and type; the one default that
//               disagreed was an ERROR IN THE EXE RECONSTRUCTION, now fixed -- see below)
//   ctor        FUN_1800e94f0
//   hook        slot 7 onRender3D  FUN_1800e9b90 (664 lines)
//   classifier  FUN_1800e90f0 (shared taxonomy -- see EntityClassify.h)
//   See PAYLOAD_UNDERSTANDING.md section 21.
//
// Settings live in GLOBALS, in a different block from Velocity's (DAT_1802f5fxx vs
// DAT_1802d72xx). Inline-constructed, so the shared setting ctors never appear.

#include "Tracers.h"
#include "../Helpers.h"
#include "../RenderState.h"
#include "../Api.h"
#include "../Trace.h"
#include <windows.h>
#include <GL/gl.h>
#include <cmath>
#include <vector>

namespace payload {

Tracers::Tracers() : PayloadModule(0xc) {
    m_invisibles.type = Setting::Bool; m_invisibles.idx = 0; m_invisibles.bValue = true;
    m_players.type    = Setting::Bool; m_players.idx    = 1; m_players.bValue    = true;
    m_mobs.type       = Setting::Bool; m_mobs.idx       = 2; m_mobs.bValue       = false;
    m_animals.type    = Setting::Bool; m_animals.idx    = 3; m_animals.bValue    = false;

    // idx 4 default FALSE. The exe reconstruction claimed `true`; that was a misread of
    // `in_stack_fffffffffffffef0 & 0xffffff00` in the exe ctor FUN_14017fd10, where the mask
    // zeroes the low byte carrying the bool. Both binaries agree on false.
    m_highlightFocusing.type = Setting::Bool;
    m_highlightFocusing.idx  = 4;
    m_highlightFocusing.bValue = false;

    // Colours (inline ctor, vtable 0x1801d9f48): HSVA at +0x22c/+0x230/+0x234/+0x238,
    // rainbow +0x23c = 0 (FUN_1800e94f0 lines 141-189). They were left untyped with
    // HSVA 0 (alpha 0 = invisible lines) before this audit.
    auto colour = [](Setting& c, int idx, float h) {
        c.type = Setting::Color; c.idx = idx; c.h = h; c.s = 1.f; c.v = 1.f; c.a = 1.f;
    };
    colour(m_playersColor, 5, 0.f);     // DAT_1802f5fd8
    colour(m_mobsColor,    6, 100.f);   // DAT_1802f5fe0
    colour(m_animalsColor, 7, 200.f);   // DAT_1802f5fe8
    // Parents (+0x218 = [0x43]): 5 -> Players (1), 6 -> Mobs (2), 7 -> Animals (3).
    m_playersColor.parent = &m_players;
    m_mobsColor.parent    = &m_mobs;
    m_animalsColor.parent = &m_animals;

    // Registration order as emitted by FUN_1800e94f0: idx 0 is registered immediately,
    // then 1, 2, 3, 5, 6, 7, and finally 4.
    addSetting(&m_invisibles);
    addSetting(&m_players);
    addSetting(&m_mobs);
    addSetting(&m_animals);
    addSetting(&m_playersColor);
    addSetting(&m_mobsColor);
    addSetting(&m_animalsColor);
    addSetting(&m_highlightFocusing);
}

// ---------------------------------------------------------------------------------------
// slot 7 -- FUN_1800e9b90 (env, event). Draws a line from the view origin to each selected
// living entity; highlighted lines are drawn last, on top.
//
//   gs.viewBobbing saved; < 0x1a: viewBobbing = false and
//       entityRenderer.setupCameraTransform(partialTicks, 0)
//   FUN_18015ff60 render prologue: glPushMatrix; blend on (SRC_ALPHA, ONE_MINUS_SRC_ALPHA);
//       glLineWidth(1.5); lighting saved+disabled; LINE_SMOOTH on; TEXTURE_2D off; DEPTH off;
//       depthMask(false); camera = renderViewEntity interpolated, y += its eye height on
//       > 0x1b (FUN_18015fab0 -> render snapshot +0x10/+0x18/+0x20); FUN_180160010 (> 0x22 only).
//   glPushMatrix; glDisable(DEPTH); entityRenderer.disableLightmap (FUN_1800ee360)
//   eye = player.getEyeHeight() for versions 0xe..0x19, else 0
//   collect: each living entity (IsInstanceOf class 0x48) that is not the player and is
//       accepted by FUN_1800e90f0 -> record {entityId, r, g, b, a, width, highlighted} in one
//       of two static arrays (DAT_1802e84e0 normal / DAT_1802ef240 highlighted, 0x1c B each)
//   fade (DAT_1802f5fa8): no highlighted entity -> +1 up to 20, else -1 down to 0
//   save GL_ALPHA_TEST_FUNC/REF; glAlphaFunc(GL_GREATER, 0)
//   draw normal (alpha -= (1 - fade/20) * 0.5), then highlighted; each entity is re-fetched
//       with world.getEntityByID(id) and skipped when gone (FUN_1800fd400 -> FUN_1800fd040)
//   restore alpha func; glColor3d(1,1,1); enableLightmap; glEnable(DEPTH); glPopMatrix;
//   (> 0x22: glPopMatrix); depthMask(true); DEPTH, TEXTURE_2D on; lighting back if it was on;
//   LINE_SMOOTH, BLEND off; glPopMatrix; < 0x1a: viewBobbing restored.
namespace {

struct Line { jint id; float r, g, b, a, width; bool highlighted; };
int g_fade = 0;   // DAT_1802f5fa8

// FUN_18013c030 / 18013c1a0 / 18013c4c0: posX/Y/Z, one axis per call. Legacy: acc 2
// +0x20/+0x28/+0x30. > 0x22: getPositionVec() (acc 2 +0x178) -> Vec3 acc 14 +0x10/+0x18/+0x20,
// fetched afresh by each per-axis call.
double posAxis(JNIEnv* env, jobject e, int i) {
    if (g_api.version() > 0x22) {
        jobject v = env->CallObjectMethod(e, g_api.m(2, 0x178));
        const double r = v ? env->GetDoubleField(v, g_api.f(14, 0x10 + 8 * i)) : 0.0;
        if (v) env->DeleteLocalRef(v);
        return r;
    }
    return env->GetDoubleField(e, g_api.f(2, 0x20 + 8 * i));
}

// FUN_1800fd400: per axis lastTick read twice, then pos: (pos - l2) * pt + l1; on y the eye
// height (FUN_1800edbb0, 0x1800fd55a) is read between the lastY reads and posY and added last.
// (x 0x1800fd46e / 0x1800fd4a1, y 0x1800fd4fd / 0x1800fd531, z 0x1800fd5b1 / 0x1800fd5de)
void eyePos(JNIEnv* env, jobject e, float pt, double out[3]) {
    for (int i = 0; i < 3; ++i) {
        const double l1 = env->GetDoubleField(e, g_api.f(2, 0x58 + 8 * i));
        const double l2 = env->GetDoubleField(e, g_api.f(2, 0x58 + 8 * i));
        const float eye = (i == 1) ? env->CallFloatMethod(e, g_api.m(2, 0x140)) : 0.f;
        out[i] = (posAxis(env, e, i) - l2) * pt + l1;
        if (i == 1) out[1] += static_cast<double>(eye);
    }
}

// FUN_180143e70 + the iterator walk in FUN_1800e9b90 (0x1800ea2d8..0x1800ea4d6): < 0x1a
// world.loadedEntityList (acc 10 +0x10), else world.getAllEntities() (acc 10 +0x48); then
// iterator() (acc 72 +0x10), hasNext / next (acc 73 +0x10 / +0x18). Same list choice as the
// shared forEachEntity (Jni.h); local only so the 0x48 IsInstanceOf runs on the raw next().
template <typename F>
void eachEntity(JNIEnv* env, jobject world, F&& body) {
    JniRef list(env, g_api.version() < 0x1a
                         ? env->GetObjectField(world, g_api.f(10, 0x10))
                         : env->CallObjectMethod(world, g_api.m(10, 0x48)));
    if (list.isNull()) return;
    JniRef it(env, env->CallObjectMethod(list.get(), g_api.m(72, 0x10)));
    if (it.isNull()) return;
    while (env->CallBooleanMethod(it.get(), g_api.m(73, 0x10))) {
        jobject raw = env->CallObjectMethod(it.get(), g_api.m(73, 0x18));
        // 0x1800ea4cd: IsInstanceOf(raw, class 0x48 = EntityLivingBase) BEFORE wrapping.
        if (!env->IsInstanceOf(raw, g_api.cls(0x48))) continue;
        JniRef e(env, raw);
        if (!e.isNull()) body(e);
    }
}

// FUN_1800fd6e0(entity, player): how far the entity's look ray, cast for its distance to the
// player, lands from the player (XZ). dist = entity.getDistanceToEntity(player) (acc 2 +0x108),
// yaw (acc 2 +0x38) re-read for each axis; `yaw + 90` is a FLOAT add (addss 0x1800fd772 /
// 0x1800fd7e1) before the double /180*pi; cos/sin are the double CRT ones; positions via
// FUN_18013c030 / FUN_18013c4c0 (version-aware). sqrt(dx*dx + 0 + dz*dz).
double focusOffset(JNIEnv* env, jobject e, jobject player) {
    const double dist = e ? static_cast<double>(env->CallFloatMethod(e, g_api.m(2, 0x108), player)) : 0.0;
    const float yaw1 = e ? env->GetFloatField(e, g_api.f(2, 0x38)) : 0.f;
    const double ox = std::cos(static_cast<double>(yaw1 + 90.0f) / 180.0 * 3.141592653589793) * dist;
    const float yaw2 = e ? env->GetFloatField(e, g_api.f(2, 0x38)) : 0.f;
    // Reads: e.posX, e.posZ, then player.posZ, player.posX; Y never (0x1800fd7cb, 0x1800fd7dc,
    // 0x1800fd814, 0x1800fd81f).
    const double px = posAxis(env, e, 0) + ox;
    const double ez = posAxis(env, e, 2);
    const double pz = ez + std::sin(static_cast<double>(yaw2 + 90.0f) / 180.0 * 3.141592653589793) * dist;
    const double ppz = posAxis(env, player, 2);
    const double ppx = posAxis(env, player, 0);
    const double dx = px - ppx, dz = pz - ppz;
    return std::sqrt(dx * dx + 0.0 + dz * dz);
}

// FUN_1800ee210 (enable) / FUN_1800ee360 (disable). < 0x23: EntityRenderer methods acc 15
// +0x28 / +0x30, taking a double 0 on < 0xe. Else lightmapTexture (acc 15 +0x18) -> acc 93
// +0x10 / +0x18.
void lightmap(JNIEnv* env, jobject entityRenderer, bool enable) {
    if (!entityRenderer) return;
    const int v = g_api.version();
    if (v < 0x23) {
        jmethodID m = g_api.m(15, enable ? 0x28 : 0x30);
        if (!m) return;
        if (v < 0xe) { jvalue a[1]; a[0].d = 0.0; env->CallVoidMethodA(entityRenderer, m, a); }
        else env->CallVoidMethod(entityRenderer, m);
        return;
    }
    jobject tex = env->GetObjectField(entityRenderer, g_api.f(15, 0x18));
    if (tex) {
        env->CallVoidMethod(tex, g_api.m(93, enable ? 0x10 : 0x18));
        env->DeleteLocalRef(tex);
    }
}

// FUN_1800fd040: a line from `start` to `end - cam`, with a black underlay at 1.5x width when
// highlighted.
void drawLine(JNIEnv* env, jobject player, double eye, const double end[3], const double cam[3],
              const Line& l, float alpha) {
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean lighting = glIsEnabled(GL_LIGHTING);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (!blend) glEnable(GL_BLEND);
    if (lighting) glDisable(GL_LIGHTING);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_LINE_SMOOTH);
    glDisable(GL_TEXTURE_2D);
    // Start point, computed per line after the GL prologue (0x1800fd11e gate; pitch read at
    // 0x1800fd169, yaw at 0x1800fd1ff): (0, eye, 0); on versions >= 0x11 offset by the player's
    // look vector: (0,0,1) rotated by -pitch, then -yaw. angle = (float)-((double)deg / 180.0 *
    // pi), cosf/sinf, rotation in double with the literal zero terms kept. (The gate reads
    // DAT_1802d72d0, the version.) A null player reads 0 (0x1800fd148).
    double start[3] = {0.0, eye, 0.0};
    if (g_api.version72d0() >= 0x11) {   // DAT_1802d72d0, cmp 0x11 / jl at 0x1800fd11e
        const float pitch = static_cast<float>(-(static_cast<double>(
            player ? env->GetFloatField(player, g_api.f(2, 0x40)) : 0.f) / 180.0 * 3.141592653589793));
        const double c1 = std::cos(pitch), s1 = std::sin(pitch);
        const double yP = c1 * 0.0 + s1;
        const double zP = c1 - s1 * 0.0;
        const float yaw = static_cast<float>(-(static_cast<double>(
            player ? env->GetFloatField(player, g_api.f(2, 0x38)) : 0.f) / 180.0 * 3.141592653589793));
        const double c2 = std::cos(yaw), s2 = std::sin(yaw);
        start[0] = zP * s2 + c2 * 0.0;
        start[1] = eye + yP;
        start[2] = zP * c2 - s2 * 0.0;
    }
    if (l.highlighted) {
        glLineWidth(l.width * 0.5f + l.width);
        glColor4f(0.f, 0.f, 0.f, 1.f);
        glBegin(GL_LINES);
        glVertex3d(start[0], start[1], start[2]);
        glVertex3d(end[0] - cam[0], end[1] - cam[1], end[2] - cam[2]);
        glEnd();
    }
    glLineWidth(l.width);
    glColor4f(l.r, l.g, l.b, alpha);
    glBegin(GL_LINES);
    glVertex3d(start[0], start[1], start[2]);
    glVertex3d(end[0] - cam[0], end[1] - cam[1], end[2] - cam[2]);
    glEnd();
    if (lighting) glEnable(GL_LIGHTING);
    if (!blend) glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_LINE_SMOOTH);
}

} // namespace

void Tracers::onRender3D(JNIEnv* env, void* ctx) {
    (void)ctx;
    const int ver = g_api.version();
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;
    JniRef player(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));   // 0x1800e9ca5
    JniRef world(env, env->GetObjectField(mc.get(), g_api.f(0, 0x20)));    // 0x1800e9d18
    JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));       // 0x1800e9d95
    if (player.isNull() || world.isNull() || gs.isNull()) { VTRACE("tracers: null player=%d world=%d gs=%d", player.isNull(), world.isNull(), gs.isNull()); return; }          // RECON guard

    const jboolean bobbing = env->GetBooleanField(gs.get(), g_api.f(22, 0x50));
    if (ver < 0x1a) {
        // timer and entityRenderer are fetched only here, then released (0x1800e9e89,
        // 0x1800e9f2f); the timer is fetched again below for pt (0x1800ea0a4).
        env->SetBooleanField(gs.get(), g_api.f(22, 0x50), JNI_FALSE);
        JniRef timer0(env, env->GetObjectField(mc.get(), g_api.f(0, 0x88)));
        const float pt0 = timer0.isNull() ? 0.f                             // RECON guard
                                          : env->GetFloatField(timer0.get(), g_api.f(50, 0x10));
        JniRef er0(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));
        if (!er0.isNull() && g_api.m(15, 0x38)) {
            jvalue a[2]; a[0].f = pt0; a[1].i = 0;
            env->CallVoidMethodA(er0.get(), g_api.m(15, 0x38), a);
        }
    }
    JniRef timer(env, env->GetObjectField(mc.get(), g_api.f(0, 0x88)));    // 0x1800ea0a4
    const float pt = timer.isNull() ? 0.f                                   // RECON guard
                                    : env->GetFloatField(timer.get(), g_api.f(50, 0x10));

    // FUN_18015ff60(render snapshot, env) at 0x1800ea193 -- the shared prologue, which also
    // writes the snapshot's +0x138 lighting byte that the epilogue below reads (0x1800eac3d).
    // (Was inlined here with a local lighting flag, leaving the shared +0x138 stale.)
    RenderState& rs = RenderState::instance();
    rs.begin(env);
    // Camera = the render snapshot (+0x10/+0x18/+0x20) written by FUN_18015fab0 inside
    // FUN_18015ff60, read right after it (FUN_1800e9b90 lines 256-259).
    double cam[3] = {rs.camera()[0], rs.camera()[1], rs.camera()[2]};

    glPushMatrix();
    glDisable(GL_DEPTH_TEST);
    {   // entityRenderer re-fetched for FUN_1800ee360 (0x1800ea1de)
        JniRef er(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));
        lightmap(env, er.get(), false);
    }
    const float eye = (ver >= 0xe && ver <= 0x19)
                          ? env->CallFloatMethod(player.get(), g_api.m(2, 0x140)) : 0.f;

    std::vector<Line> normal, high;
    eachEntity(env, world.get(), [&](const JniRef& e) {
        if (env->IsSameObject(e.get(), player.get())) return;
        // FUN_1800e90f0(entity, player, &r, &g, &b, &a) -> 0 skip / 1 draw; ints 0..255.
        // FUN_1800e90f0 takes mc and re-fetches the player per call (0x1800e913e).
        const EntityKind kind = classifyEntityMc(env, e, mc.get(), m_invisibles.bValue,
                                                 m_players.bValue, m_mobs.bValue, m_animals.bValue);
        if (kind == EntityKind::Skip) return;
        const Setting& c = (kind == EntityKind::Player) ? m_playersColor
                         : (kind == EntityKind::Mob)    ? m_mobsColor
                                                        : m_animalsColor;
        const Hsva hsva = readColor(c);
        float r, g, b;
        hsvToRgb(hsva.h, hsva.s, hsva.v, r, g, b);
        // FUN_1800e90f0 writes (int)(x * 255.0f) -- a FLOAT multiply (mulss by 255.0f +
        // cvttss2si, 0x1800e9479..0x1800e94c6); the record stores (float)((double)i / 255.0)
        // (cvtsi2sd / divsd / cvtpd2ps, 0x1800ea640..0x1800ea697).
        auto q = [](float x) {
            return static_cast<float>(static_cast<double>(static_cast<int>(x * 255.0f)) / 255.0);
        };
        Line l{0, q(r), q(g), q(b), q(hsva.a), 1.0f, false};
        // "Highlight if focusing": the entity can see the player and its look ray passes
        // within 5 blocks of it (LivingEntity +0x48 canEntityBeSeen, FUN_1800fd6e0;
        // `comisd 5.0, off; jbe` at 0x1800ea5fe = strictly 5.0 > off).
        if (m_highlightFocusing.bValue
            && callBoolMethod(e, g_game.mCanEntityBeSeen, player.get())
            && 5.0 > focusOffset(env, e.get(), player.get())) {
            l.width = 3.0f;
            l.highlighted = true;
        }
        l.id = env->GetIntField(e.get(), g_api.f(2, 0x48));   // read after the focus test (0x1800ea639)
        (l.highlighted ? high : normal).push_back(l);
    });

#ifdef VAPE_TRACE
    {   static int n = 0; if (n < 5) { ++n; VTRACE("tracers frame: normal=%zu high=%zu cam=%.1f,%.1f,%.1f eye=%.2f pt=%.2f",
            normal.size(), high.size(), cam[0], cam[1], cam[2], eye, pt); } }
#endif
    if (high.empty()) { if (g_fade < 20) ++g_fade; }
    else if (g_fade > 0) --g_fade;

    GLint alphaFunc = 0;
    GLfloat alphaRef = 0;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &alphaFunc);
    glGetFloatv(GL_ALPHA_TEST_REF, &alphaRef);
    glAlphaFunc(GL_GREATER, 0.f);

    // 0x1800ea7b0..0x1800ea7eb: dim = (float)((double)(1.0f - (float)((double)fade / 20.0)) * 0.5)
    const float fadeF = static_cast<float>(static_cast<double>(static_cast<float>(g_fade)) / 20.0);
    const float dimBy = static_cast<float>(static_cast<double>(1.0f - fadeF) * 0.5);
    auto pass = [&](const std::vector<Line>& lines, bool dim) {
        for (const Line& l : lines) {
            JniRef e(env, env->CallObjectMethod(world.get(), g_api.m(10, 0x30), l.id));
            if (e.isNull()) continue;
            double end[3];
            eyePos(env, e.get(), pt, end);
            const float a = dim ? l.a - dimBy : l.a;                // subss 0x1800ea8dc
            drawLine(env, player.get(), eye, end, cam, l, a);         // start per line (FUN_1800fd040, 0x1800fd11e)
        }
    };
    pass(normal, true);
    pass(high, false);

    glAlphaFunc(static_cast<GLenum>(alphaFunc), alphaRef);
    glColor3d(1.0, 1.0, 1.0);
    {   // entityRenderer re-fetched for FUN_1800ee210 (0x1800eab09)
        JniRef er(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));
        lightmap(env, er.get(), true);
    }
    glEnable(GL_DEPTH_TEST);
    glPopMatrix();
    if (ver > 0x22) glPopMatrix();
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    if (rs.lightingWasOn()) glEnable(GL_LIGHTING);                       // snapshot +0x138
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    glPopMatrix();
    if (ver < 0x1a) env->SetBooleanField(gs.get(), g_api.f(22, 0x50), bobbing);
    // No ExceptionCheck/ExceptionClear here: FUN_1800e9b90 makes no such JNIEnv call
    // (0x720 / 0x88); the recon's trailing clear was removed.
}

} // namespace payload
