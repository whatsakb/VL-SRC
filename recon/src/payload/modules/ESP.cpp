// Payload-side ESP — reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0xf  (VERIFIED: 9/9 settings match the exe reconstruction on idx, type
//               AND default -- including Players defaulting to true and the gap at idx 8)
//   ctor        FUN_18001e150
//   hooks       slot 7  onRender3D        FUN_18001f3c0  (1253 lines)
//               slot 10 onClientTick      FUN_180021610  (81 lines, fully decoded)
//               slot 20 onRenderOverlay2D FUN_18001e8d0  (369 lines)
//   See PAYLOAD_UNDERSTANDING.md sections 19-20.
//
// STATUS: ctor, slot 7 (both passes + the 2D box list), slot 10, slot 20, the classifier
// FUN_1800217d0 and the 1004 overlay reply (espOverlayWords) are translated.
//
// Unlike Velocity, ESP holds its settings in MODULE FIELDS, not globals. CORRECTED
// 2026-12-02: the ctor DOES write three +0x218 parent links (and the parents' +0x228 child
// lists): colour 3 under Players (bool 0), colour 4 under Mobs (bool 1), colour 5 under
// Animals (bool 2). Colour 9 (fill) has no parent. The in-game GUI draws children under
// their parent bool (FUN_18000f7f0).

#include "ESP.h"
#include "EntityClassify.h"
#include "../Helpers.h"
#include "../Api.h"
#include "../RenderState.h"
#include "../Trace.h"
#include <windows.h>
#include <GL/gl.h>
#include <algorithm>
#include <cmath>

namespace payload {

ESP* ESP::s_instance = nullptr;

ESP::ESP() : PayloadModule(0xf) {
    s_instance = this;
    // Registration order as emitted by FUN_18001e150 (lines 236-244). Note this differs
    // from the exe's order: the payload registers all bools then all colours, while the
    // exe interleaves each colour under its parent toggle. Settings sync by idx, so the
    // order is cosmetic -- the exe's order is the authoritative GUI order.
    // FUN_1800f0c30 leaves the type tag 0 (the recon's Enum); it was tagged Type4 here,
    // which kept bridge 112 from finding it. Colours: inline ctor, vtable 0x1801d9f48,
    // HSVA at +0x22c/+0x230/+0x234/+0x238.
    m_mode.type = Setting::Enum;   m_mode.idx = 7;   // enum, FUN_1800f0c30(obj, 7, opts)
    m_invisibles.type = Setting::Bool; m_invisibles.idx = 6; m_invisibles.bValue = false;
    m_players.type    = Setting::Bool; m_players.idx    = 0; m_players.bValue    = true;
    m_mobs.type       = Setting::Bool; m_mobs.idx       = 1; m_mobs.bValue       = false;
    m_animals.type    = Setting::Bool; m_animals.idx    = 2; m_animals.bValue    = false;
    auto colour = [](Setting& c, int idx, float h, float sat, float v, float a) {
        c.type = Setting::Color; c.idx = idx; c.h = h; c.s = sat; c.v = v; c.a = a;
    };
    colour(m_playersOutlineColor, 3, 0.f,   1.0f, 1.f, 1.0f);   // param_1[0x57]
    colour(m_playersFillColor,    9, 0.f,   0.5f, 1.f, 0.3f);   // param_1[0x58]
    colour(m_mobsColor,           4, 100.f, 1.0f, 1.f, 1.0f);   // param_1[0x59]
    colour(m_animalsColor,        5, 200.f, 1.0f, 1.f, 1.0f);   // param_1[0x5a]
    m_playersOutlineColor.parent = &m_players;                  // local_28[0x43] = [0x54]
    m_mobsColor.parent           = &m_mobs;                     // [0x59] -> [0x55]
    m_animalsColor.parent        = &m_animals;                  // [0x5a] -> [0x56]

    addSetting(&m_mode);
    addSetting(&m_invisibles);
    addSetting(&m_players);
    addSetting(&m_mobs);
    addSetting(&m_animals);
    addSetting(&m_playersOutlineColor);
    addSetting(&m_playersFillColor);
    addSetting(&m_mobsColor);
    addSetting(&m_animalsColor);
}

// ---------------------------------------------------------------------------------------
// slot 10 -- FUN_180021610, fully decoded.
// Clears the cached entity count whenever there is no local player (world change,
// disconnect), so the next render pass rebuilds from scratch.
void ESP::onClientTick(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));  // Minecraft +0x18
    if (player.isNull()) {              // original: FUN_180172410(ref) -> ref->obj == 0
        m_cachedCount = 0;              // +0x2d8
    }
}

// ---------------------------------------------------------------------------------------
namespace {

// Local refs are released as soon as they are wrapped (the original holds every object in a
// global-ref holder, PTR_FUN_1801d4e70).
JniRef wrap(JNIEnv* env, jobject local) {
    JniRef r(env, local);
    if (local) env->DeleteLocalRef(local);
    return r;
}

// One axis of FUN_18013c030 / 18013c1a0 / 18013c4c0 (each call fetches its own Vec3 on > 0x22).
double posAxis(JNIEnv* env, jobject e, int i) {
    if (g_api.version() > 0x22) {
        jobject v = env->CallObjectMethod(e, g_api.m(2, 0x178));       // getPositionVec
        const double r = v ? env->GetDoubleField(v, g_api.f(14, 0x10 + 8 * i)) : 0.0;
        if (v) env->DeleteLocalRef(v);
        return r;
    }
    return env->GetDoubleField(e, g_api.f(2, 0x20 + 8 * i));
}
double lastAxis(JNIEnv* env, jobject e, int i) {   // lastTickPosX/Y/Z = acc 2 +0x58/+0x60/+0x68
    return env->GetDoubleField(e, g_api.f(2, 0x58 + 8 * i));
}

// Per axis: lastTick read TWICE, then pos (pass 1 0x18001fd07..0x18001fe8e: (pos - l1) * pt + l2;
// pass 2 0x1800203e1..0x180020568: (pos - l2) * pt + l1). Same value, original read order.
void interpPos(JNIEnv* env, jobject e, float pt, double out[3], bool pass2) {
    for (int i = 0; i < 3; ++i) {
        const double l1 = lastAxis(env, e, i);
        const double l2 = lastAxis(env, e, i);
        const double p = posAxis(env, e, i);
        out[i] = pass2 ? (p - l2) * pt + l1 : (p - l1) * pt + l2;
    }
}

// FUN_18013cb90: modern size (acc 2 +0xd8) -> acc 68 +0x10; legacy height acc 2 +0x50.
// Modern when version > 0x19.
float entityHeight(JNIEnv* env, jobject e) {
    if (g_api.version() > 0x19) {
        jobject s = env->GetObjectField(e, g_api.f(2, 0xd8));
        const float h = s ? env->GetFloatField(s, g_api.f(68, 0x10)) : 0.f;
        if (s) env->DeleteLocalRef(s);
        return h;
    }
    return env->GetFloatField(e, g_api.f(2, 0x50));
}

// FUN_180139800 / FUN_1801396b0: modern mainWindow (acc 0 +0xb0) -> acc 71 +0x18 / +0x10;
// legacy displayHeight / displayWidth (acc 0 +0x78 / +0x70).
// Modern when version > 0x19.
int displayDim(JNIEnv* env, jobject mc, bool height) {
    if (g_api.version() > 0x19) {
        jobject win = env->GetObjectField(mc, g_api.f(0, 0xb0));
        const int v = win ? env->GetIntField(win, g_api.f(71, height ? 0x18 : 0x10)) : 0;
        if (win) env->DeleteLocalRef(win);
        return v;
    }
    return env->GetIntField(mc, g_api.f(0, height ? 0x78 : 0x70));
}

// FUN_180143e70 + the iterator walk in FUN_18001f3c0: < 0x1a world.loadedEntityList
// (acc 10 +0x10), else world.getAllEntities() (acc 10 +0x48); then iterator() (acc 72 +0x10),
// hasNext / next (acc 73 +0x10 / +0x18). World and list are refetched for every pass.
template <typename F>
void eachEntity(JNIEnv* env, jobject mc, F&& body, const bool* stop = nullptr) {
    JniRef world = wrap(env, env->GetObjectField(mc, g_api.f(0, 0x20)));
    if (world.isNull()) return;
    JniRef list = wrap(env, g_api.version() < 0x1a
                                ? env->GetObjectField(world.get(), g_api.f(10, 0x10))
                                : env->CallObjectMethod(world.get(), g_api.m(10, 0x48)));
    if (list.isNull()) return;
    JniRef it = wrap(env, env->CallObjectMethod(list.get(), g_api.m(72, 0x10)));
    if (it.isNull()) return;
    // `stop`: the pass-2 box cap leaves the loop (0x18002110c `cmp rsi,0x3e7; jge 0x180021265`).
    while (!(stop && *stop) && env->CallBooleanMethod(it.get(), g_api.m(73, 0x10))) {
        JniRef e = wrap(env, env->CallObjectMethod(it.get(), g_api.m(73, 0x18)));
        if (!e.isNull()) body(e.get());
    }
}

// FUN_1800ee360 (disable) / FUN_1800ee210 (enable).
void lightmap(JNIEnv* env, jobject er, bool enable) {
    const int ver = g_api.version();
    if (ver < 0x23) {
        jmethodID m = g_api.m(15, enable ? 0x28 : 0x30);
        if (!m) return;
        if (ver < 0xe) { jvalue a[1]; a[0].d = 0.0; env->CallVoidMethodA(er, m, a); }
        else env->CallVoidMethod(er, m);
        return;
    }
    JniRef tex = wrap(env, env->GetObjectField(er, g_api.f(15, 0x18)));   // lightmapTexture
    if (!tex.isNull()) env->CallVoidMethod(tex.get(), g_api.m(93, enable ? 0x10 : 0x18));
}

// The hue -> RGB ramp inlined four times in FUN_18001e8d0 (saturation = value = 1).
void rainbowColor(float hue, double alpha) {
    const float hp = static_cast<float>(std::fmod(hue / 60.0, 6.0));
    const float x = static_cast<float>(1.0 - std::fabs(std::fmod(static_cast<double>(hp), 2.0) - 1.0));
    float r = 0, g = 0, b = 0;
    if      (hp >= 0 && hp < 1) { r = 1; g = x; }
    else if (hp >= 1 && hp < 2) { r = x; g = 1; }
    else if (hp >= 2 && hp < 3) { g = 1; b = x; }
    else if (hp >= 3 && hp < 4) { g = x; b = 1; }
    else if (hp >= 4 && hp < 5) { r = x; b = 1; }
    else if (hp >= 5 && hp < 6) { r = 1; b = x; }
    glColor4d(r + 0.0f, g + 0.0f, b + 0.0f, alpha);
}

} // namespace

// ---------------------------------------------------------------------------------------
// FUN_1800217d0(module, mc, entity, &outline r,g,b,a, &fill r,g,b,a, &rainbow, &hue): the
// original takes the Minecraft holder and reads mc.player (acc 0 +0x18) itself.
bool ESP::classify(JNIEnv* env, jobject e, jobject player, Box& out) const {
    if (env->IsSameObject(e, player)) return false;
    if (!m_invisibles.bValue && env->CallBooleanMethod(e, g_game.mGetFlag, 5))   // getFlag(5)
        return false;
    auto is = [&](int off) { return env->IsInstanceOf(e, g_game.cls(off)) == JNI_TRUE; };
    bool accepted = false;
    float oc[4] = {0, 0, 0, 0}, fc[4] = {0, 0, 0, 0};
    if (m_players.bValue && is(kOtherPlayer)) {
        hsvToRgb(m_playersOutlineColor.h, m_playersOutlineColor.s, m_playersOutlineColor.v,
                 oc[0], oc[1], oc[2]);
        oc[3] = m_playersOutlineColor.a;
        hsvToRgb(m_playersFillColor.h, m_playersFillColor.s, m_playersFillColor.v,
                 fc[0], fc[1], fc[2]);
        fc[3] = m_playersFillColor.a;
        accepted = true;
        out.rainbow = m_playersOutlineColor.rainbow;   // outline setting +0x23c
        out.hue = m_playersOutlineColor.h;             // outline setting +0x22c
    }
    // Mobs: Mob | Slime | Dragon | Ghast. Animals: Animal | Creature, and not a mob.
    const bool mob = is(kMob) || is(kSlime) || is(kDragon) || is(kGhast);
    const bool animal = is(kAnimal) || is(kCreature);
    const Setting* c = nullptr;
    if (m_mobs.bValue && mob) c = &m_mobsColor;
    else if (m_animals.bValue && !mob && animal) c = &m_animalsColor;
    if (c) {
        hsvToRgb(c->h, c->s, c->v, oc[0], oc[1], oc[2]);
        oc[3] = c->a;
        accepted = true;
    }
    // FLOAT multiply then truncate: mulss by 255.0f (0x1801df174), cvttss2si (0x180021c6e..).
    for (int i = 0; i < 4; ++i) {
        out.outline[i] = static_cast<int>(oc[i] * 255.0f);
        out.fill[i] = static_cast<int>(fc[i] * 255.0f);
    }
    return accepted;
}

// ---------------------------------------------------------------------------------------
// slot 7 -- FUN_18001f3c0.
void ESP::onRender3D(JNIEnv* env, void* ctx) {
    (void)ctx;
    const int ver = g_api.version();
    JniRef mc = wrap(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;
    JniRef er = wrap(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));   // entityRenderer
    // FUN_1800ee360 (lightmap off) returns void; the original has no gate here. The early
    // return on a null entityRenderer is a recon safety guard (the call would throw).
    if (er.isNull()) return;
    lightmap(env, er.get(), false);
    glPushMatrix();
    glLineWidth(1.5f);
    glDisable(GL_TEXTURE_2D);
    GLint alphaFunc = 0;
    GLfloat alphaRef = 0;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &alphaFunc);
    glGetFloatv(GL_ALPHA_TEST_REF, &alphaRef);
    glAlphaFunc(GL_GREATER, 0.f);

    JniRef player = wrap(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));
    RenderState& rs = RenderState::instance();
    rs.begin(env);                                                     // FUN_18015ff60

    float pt = 0.f;
    {
        JniRef timer = wrap(env, env->GetObjectField(mc.get(), g_api.f(0, 0x88)));
        if (!timer.isNull()) pt = env->GetFloatField(timer.get(), g_api.f(50, 0x10));
    }
    // ScaledResolution: guiScale 0 -> 1000; grow while width/(s+1) >= 320 && height/(s+1) >= 240.
    int scale = 1;
    {
        JniRef gs = wrap(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
        if (!gs.isNull()) {
            int gui = env->GetIntField(gs.get(), g_api.f(22, 0x68));
            const int h = displayDim(env, mc.get(), true);
            const int w = displayDim(env, mc.get(), false);
            if (gui == 0) gui = 1000;
            if (gui >= 2)
                for (int d = 2; w / d >= 320 && h / d >= 240 && scale < gui; ++d) ++scale;
        }
    }
    const double H = static_cast<float>(displayDim(env, mc.get(), true));

    const bool threeD = m_mode.selected == m_optThreeD;      // +0x264 == *(+0x280)
    // Pass 1 (3D only): depth-only fill, then a colour fill at GL_LEQUAL, fill colour.
    if (threeD) {
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 0) {
                glDepthMask(GL_TRUE);
                glEnable(GL_DEPTH_TEST);
                glClear(GL_DEPTH_BUFFER_BIT);
                glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
            } else {
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthFunc(GL_LEQUAL);
            }
            eachEntity(env, mc.get(), [&](jobject e) {
                Box b;
                if (!classify(env, e, player.get(), b)) return;
                double p[3];
                interpPos(env, e, pt, p, false);                      // 0x18001fd07
                const float h = entityHeight(env, e);
                rs.drawFilledBox(p[0] - 0.5, p[1], p[2] - 0.5, b.fill[0], b.fill[1], b.fill[2],
                                 b.fill[3], 1.0, h + 0.1, 1.0);       // FUN_180161280
            });
        }
    }
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    // Pass 2: 3D -> outline box (outline colour); 2D modes -> project the bounding box.
    int n = 0;
    bool full = false;                                 // 0x18002110c: break at 999 stored boxes
    eachEntity(env, mc.get(), [&](jobject e) {
        Box b;
        if (!classify(env, e, player.get(), b)) return;
        // The mode is re-read for every entity here (0x1800203ac), unlike the pass-1 gate.
        if (m_mode.selected == m_optThreeD) {
            double p[3];
            interpPos(env, e, pt, p, true);                           // 0x1800203e1
            const float h = entityHeight(env, e);
            rs.drawOutlineBox(p[0] - 0.5, p[1], p[2] - 0.5, b.outline[0], b.outline[1],
                              b.outline[2], 1.0, h + 0.1, 1.0, b.outline[3]);   // FUN_180160a10
            return;
        }
        JniRef bb = wrap(env, env->GetObjectField(e, g_api.f(2, 0x10)));   // boundingBox
        if (bb.isNull()) return;
        // 0x180020690..0x180020b8b: no prior interpolation; per component (minX..maxZ, acc 16
        // +0x10..+0x38): last x2, bb field, pos x2 -> ((pos2 - l2) * pt + l1) + (bb - pos1).
        double c[6];
        for (int k = 0; k < 6; ++k) {
            const int i = k % 3;
            const double l1 = lastAxis(env, e, i);
            const double l2 = lastAxis(env, e, i);
            const double bf = env->GetDoubleField(bb.get(), g_api.f(16, 0x10 + 8 * k));
            const double off = bf - posAxis(env, e, i);
            c[k] = ((posAxis(env, e, i) - l2) * pt + l1) + off;
        }
        const double mn[3] = {c[0], c[1], c[2]}, mx[3] = {c[3], c[4], c[5]};
        const double corners[8][3] = {
            {mn[0], mn[1], mn[2]}, {mx[0], mn[1], mn[2]}, {mx[0], mn[1], mx[2]}, {mn[0], mn[1], mx[2]},
            {mn[0], mx[1], mn[2]}, {mx[0], mx[1], mn[2]}, {mx[0], mx[1], mx[2]}, {mn[0], mx[1], mx[2]}};
        double sx[8], sy[8], sz[8];
        for (int i = 0; i < 8; ++i) {
            rs.project(corners[i][0], corners[i][1], corners[i][2], sx[i], sy[i], sz[i]);
            if (!(sz[i] >= 0.0 && sz[i] < 1.0)) return;
        }
        double x1 = sx[0], x2 = sx[0], y1 = sy[0], y2 = sy[0];
        for (int i = 1; i < 8; ++i) {
            x1 = (std::min)(x1, sx[i]); x2 = (std::max)(x2, sx[i]);
            y1 = (std::min)(y1, sy[i]); y2 = (std::max)(y2, sy[i]);
        }
        if (m_mode.selected == m_opt2DExternal) {   // raw window coordinates (for the exe)
            b.x1 = x1; b.y1 = y1; b.x2 = x2; b.y2 = y2;
        } else {                                     // 2D Internal: GUI coordinates, y flipped
            b.x1 = x1 / scale; b.y1 = (H - y2) / scale;
            b.x2 = x2 / scale; b.y2 = (H - y1) / scale;
        }
        m_boxes[n++] = b;
        if (n >= kMaxBoxes) full = true;                              // 0x18002110c
    }, &full);
    m_cachedCount = n;                                                 // +0x2d8
#ifdef VAPE_TRACE
    { static int t = 0; if (t < 400 && (t++ % 80) == 0)
        VTRACE("esp frame: mode=%d (3D=%d ext=%d int=%d) boxes=%d", m_mode.selected, m_optThreeD, m_opt2DExternal, m_opt2DInternal, n); }
#endif

    // Restore
    glAlphaFunc(static_cast<GLenum>(alphaFunc), alphaRef);
    if (ver > 0x22) glPopMatrix();                                     // FUN_180160010's push
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    if (rs.lightingWasOn()) glEnable(GL_LIGHTING);
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    glPopMatrix();                                                     // begin()'s push
    glPopMatrix();                                                     // this hook's push
    {   // 0x18002149e: entityRenderer re-fetched (GetObjectField mc, acc 0 +0x48) for FUN_1800ee210
        JniRef er2 = wrap(env, env->GetObjectField(mc.get(), g_api.f(0, 0x48)));
        if (!er2.isNull()) lightmap(env, er2.get(), true);            // RECON null guard
    }
}

// ---------------------------------------------------------------------------------------
// slot 20 -- FUN_18001e8d0. 2D Internal only: draws m_boxes in GUI space.
void ESP::onRenderOverlay2D(JNIEnv* env) {
    (void)env;
    if (m_mode.selected != m_opt2DInternal) return;               // +0x264 == *(+0x288)
    GLint alphaFunc = 0;
    GLfloat alphaRef = 0;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &alphaFunc);
    glGetFloatv(GL_ALPHA_TEST_REF, &alphaRef);
    glAlphaFunc(GL_GREATER, 0.f);
    const GLboolean blendWas = glIsEnabled(GL_BLEND);
    if (!blendWas) glEnable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(1.5f);
    glEnable(GL_LINE_SMOOTH);
    glEnable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    for (int i = 0; i < m_cachedCount; ++i) {
        const Box& b = m_boxes[i];
        glColor4d(b.fill[0] / 255.0, b.fill[1] / 255.0, b.fill[2] / 255.0, b.fill[3] / 255.0);
        glBegin(GL_QUADS);
        glVertex2d(b.x1, b.y1);
        glVertex2d(b.x2, b.y1);
        glVertex2d(b.x2, b.y2);
        glVertex2d(b.x1, b.y2);
        glEnd();
        if (!b.rainbow) {
            glColor4d(b.outline[0] / 255.0, b.outline[1] / 255.0, b.outline[2] / 255.0,
                      b.outline[3] / 255.0);
            glBegin(GL_LINE_LOOP);
            glVertex2d(b.x1, b.y1);
            glVertex2d(b.x2, b.y1);
            glVertex2d(b.x2, b.y2);
            glVertex2d(b.x1, b.y2);
            glEnd();
            continue;
        }
        // Rainbow outline: one vertex per unit along the perimeter, the hue advancing by
        // 360 / perimeter per vertex (wrapping past 360), alpha = outline alpha.
        glBegin(GL_LINE_STRIP);
        // 0x18001eb69..eb9c: 360 / ((dy + dy) + (dx + dx)), in that summation order.
        const double dx = b.x2 - b.x1, dy = b.y2 - b.y1;
        const double step = 360.0 / ((dy + dy) + (dx + dx));
        glColor4d(1.0, 1.0, 1.0, 1.0);
        const double alpha = b.outline[3] / 255.0;
        float hue = b.hue;
        auto vert = [&](double x, double y) {
            rainbowColor(hue, alpha);
            hue = static_cast<float>(hue + step);
            if (hue > 360.f) hue -= 360.f;
            glVertex2d(x, y);
        };
        for (double x = b.x1; x < b.x2; x += 1.0) vert(x, b.y1);
        for (double y = b.y1; y < b.y2; y += 1.0) vert(b.x2, y);
        for (double x = b.x2; x > b.x1; x -= 1.0) vert(x, b.y2);
        for (double y = b.y2; y > b.y1; y -= 1.0) vert(b.x1, y);
        glVertex2d(b.x1, b.y1);
        glEnd();
    }

    glDisable(GL_LINE_SMOOTH);
    glEnable(GL_TEXTURE_2D);
    if (!blendWas) glDisable(GL_BLEND);
    glColor3d(1.0, 1.0, 1.0);
    glAlphaFunc(static_cast<GLenum>(alphaFunc), alphaRef);
}

// ---------------------------------------------------------------------------------------
// FUN_18015b030: overlay reply 1004.
std::vector<int> espOverlayWords() {
    std::vector<int> w;
    const ESP* esp = ESP::s_instance;
    // RECON guard (`esp ?`): FUN_18015b030 reads +0x2d8 of the looked-up module untested.
    const int n = esp ? esp->m_cachedCount : 0;
    w.push_back(n);
    for (int i = 0; i < n; ++i) {
        const ESP::Box& b = esp->m_boxes[i];
        w.push_back(static_cast<int>(b.x1));
        w.push_back(static_cast<int>(b.y1));
        w.push_back(static_cast<int>(b.x2));
        w.push_back(static_cast<int>(b.y2));
        w.push_back(b.outline[0]);
        w.push_back(b.outline[1]);
        w.push_back(b.outline[2]);
    }
    return w;
}

} // namespace payload
