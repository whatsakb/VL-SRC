// See RenderState.h. Provenance: FUN_18015f760 (ctor), FUN_18015ff60 (begin), FUN_18015fab0
// (camera), FUN_180160010 (rotation push), FUN_180160890 / FUN_180160610 (projection),
// FUN_180161280 (filled box), FUN_180160a10 (outline box), FUN_180171580 (vertex counts).
#include "RenderState.h"
#include "Api.h"
#include <windows.h>
#include <GL/gl.h>
#include <cmath>
#include <vector>

#ifndef GL_VERTEX_ARRAY
#define GL_VERTEX_ARRAY 0x8074
#endif

namespace payload {

namespace {

// Corner selectors: 0 = (x / y / z), 1 = (x+w / y+h / z+d). Recovered vertex-by-vertex from
// the float stores of each function (all three components verified in x, y, z order).
const unsigned char kQuadBox[48][3] = {   // FUN_180161280 (+0x154 = 0x30 vertices, GL_QUADS)
    {0,0,0},{0,1,0},{1,0,0},{1,1,0},{1,0,1},{1,1,1},{0,0,1},{0,1,1},
    {1,1,0},{1,0,0},{0,1,0},{0,0,0},{0,1,1},{0,0,1},{1,1,1},{1,0,1},
    {0,1,0},{1,1,0},{1,1,1},{0,1,1},{0,1,0},{0,1,1},{1,1,1},{1,1,0},
    {0,0,0},{1,0,0},{1,0,1},{0,0,1},{0,0,0},{0,0,1},{1,0,1},{1,0,0},
    {0,0,0},{0,1,0},{0,0,1},{0,1,1},{1,0,1},{1,1,1},{1,0,0},{1,1,0},
    {0,1,1},{0,0,1},{0,1,0},{0,0,0},{1,1,0},{1,0,0},{1,1,1},{1,0,1}};
const unsigned char kLineBox[24][3] = {   // FUN_180160a10 (+0x148 = 0x18 vertices, GL_LINES)
    {0,0,0},{1,0,0},{0,0,1},{1,0,1},{0,0,0},{0,0,1},{1,0,0},{1,0,1},
    {0,1,0},{1,1,0},{0,1,1},{1,1,1},{0,1,0},{0,1,1},{1,1,0},{1,1,1},
    {0,0,0},{0,1,0},{0,0,1},{0,1,1},{1,0,1},{1,1,1},{1,0,0},{1,1,0}};

template <size_t N>
void drawBox(const double cam[3], const unsigned char (&tbl)[N][3], GLenum mode,
             double x, double y, double z, double w, double h, double d) {
    // The original computes the six camera-relative bounds as floats, stages them in one
    // buffer, copies into the submitted buffer, then glVertexPointer(3, GL_FLOAT) +
    // glDrawArrays(mode, 0, N). One buffer is equivalent.
    const float lo[3] = {static_cast<float>(x - cam[0]), static_cast<float>(y - cam[1]),
                         static_cast<float>(z - cam[2])};
    const float hi[3] = {static_cast<float>((x + w) - cam[0]),
                         static_cast<float>((y + h) - cam[1]),
                         static_cast<float>((z + d) - cam[2])};
    static std::vector<float> buf;
    buf.resize(N * 3);
    for (size_t i = 0; i < N; ++i)
        for (int k = 0; k < 3; ++k) buf[i * 3 + k] = tbl[i][k] ? hi[k] : lo[k];
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, buf.data());
    glDrawArrays(mode, 0, static_cast<GLsizei>(N));
    glDisableClientState(GL_VERTEX_ARRAY);
}

jobject minecraft(JNIEnv* env) {
    return env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
}

} // namespace

RenderState& RenderState::instance() {
    static RenderState rs;
    return rs;
}

RenderState::RenderState() = default;

const float (&RenderState::circleTable())[36][2] {
    static float t[36][2];
    static bool built = false;
    if (!built) {
        // FUN_18015f760 @0x18015fa10..0x18015fa51: the angle is narrowed to FLOAT
        // ((float)i + (float)i, widened, * pi / 36.0, cvtpd2ps), then cosf / sinf
        // (FUN_180192cb5 / FUN_180192cdf, CRT cosf / sinf) -- single-precision trig.
        for (int i = 0; i < 36; ++i) {
            const float fi = static_cast<float>(i);
            const float a = static_cast<float>(static_cast<double>(fi + fi) * 3.141592653589793 / 36.0);
            t[i][0] = std::cos(a);   // float overloads = cosf / sinf
            t[i][1] = std::sin(a);
        }
        built = true;
    }
    return t;
}

void RenderState::begin(JNIEnv* env) {          // FUN_18015ff60
    glPushMatrix();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(1.5f);
    m_lightingWasOn = glIsEnabled(GL_LIGHTING) != GL_FALSE;
    if (m_lightingWasOn) glDisable(GL_LIGHTING);
    glEnable(GL_LINE_SMOOTH);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    refreshCamera(env);
    pushCameraRotation(env);
}

void RenderState::refreshCamera(JNIEnv* env) {  // FUN_18015fab0
    // Every JNI result is held in a global-ref holder (vtable 0x1801d4e70 = JniRef: NewGlobalRef,
    // IsSameObject(null) + DeleteGlobalRef on release); the local refs are never deleted.
    JniRef mc(env, minecraft(env));
    // RECON: the original does not test mc / timer -- GetObjectField / GetFloatField run on
    // them unguarded (0x18015fb8f, 0x18015fc73), i.e. it would fault. Guarded here.
    if (mc.isNull()) return;
    JniRef view(env, env->GetObjectField(mc.get(), g_api.f(0, 0x28)));     // renderViewEntity
    JniRef timer(env, env->GetObjectField(mc.get(), g_api.f(0, 0x88)));
    if (timer.isNull()) return;
    const double pt = env->GetFloatField(timer.get(), g_api.f(50, 0x10));   // cvtss2sd
    // A null renderViewEntity is NOT an early return: every view read yields 0 (the holder
    // null tests at 0x18015fccf.., FUN_18013c030's `test r10, r10` at 0x18013c141), so the
    // camera becomes (0, 0, 0).
    auto last = [&](int i) {
        return view.isNull() ? 0.0 : env->GetDoubleField(view.get(), g_api.f(2, 0x58 + 8 * i));
    };
    auto pos = [&](int i) -> double {        // FUN_18013c030 / FUN_18013c1a0 / FUN_18013c4c0
        if (g_api.version() > 0x22) {
            // RECON: above 0x22 the original calls the getter (FUN_18000acd0) and the
            // GetDoubleField on its result without null tests; guarded here.
            if (view.isNull()) return 0.0;
            JniRef v(env, env->CallObjectMethod(view.get(), g_api.m(2, 0x178)));
            return v.isNull() ? 0.0 : env->GetDoubleField(v.get(), g_api.f(14, 0x10 + 8 * i));
        }
        return view.isNull() ? 0.0 : env->GetDoubleField(view.get(), g_api.f(2, 0x20 + 8 * i));
    };
    // Order as the original: x, y, (eye height), z. lastTickPos is read TWICE per axis before
    // pos: (pos - l2) * pt + l1 (x 0x18015fcf0 / 0x18015fd23, y 0x18015fd7c / 0x18015fdaf,
    // z 0x18015fe3f / 0x18015fe6c).
    double l1 = last(0), l2 = last(0);
    m_cam[0] = (pos(0) - l2) * pt + l1;
    l1 = last(1); l2 = last(1);
    m_cam[1] = (pos(1) - l2) * pt + l1;
    if (g_api.version() > 0x1b && !view.isNull())   // RECON: original calls it on a null view too
        m_cam[1] += env->CallFloatMethod(view.get(), g_api.m(2, 0x140));   // FUN_1800edbb0
    l1 = last(2); l2 = last(2);
    m_cam[2] = (pos(2) - l2) * pt + l1;
}

bool RenderState::pushCameraRotation(JNIEnv* env) {   // FUN_180160010
    if (g_api.version() <= 0x22) return false;
    glPushMatrix();
    JniRef mc(env, minecraft(env));
    // RECON: the original GetObjectField's mc unguarded (0x1801600d8).
    JniRef view(env, mc.isNull() ? nullptr : env->GetObjectField(mc.get(), g_api.f(0, 0x28)));
    const float pitch = view.isNull() ? 0.f : env->GetFloatField(view.get(), g_api.f(2, 0x40));
    glRotatef(pitch, 1.f, 0.f, 0.f);
    const float yaw = view.isNull() ? 0.f : env->GetFloatField(view.get(), g_api.f(2, 0x38));
    glRotatef(yaw + 180.f, 0.f, 1.f, 0.f);
    return true;
}

bool RenderState::project(double x, double y, double z,
                          double& sx, double& sy, double& sz) const {   // FUN_180160890
    GLdouble mv[16], pr[16];
    GLint vp[4];
    glGetDoublev(GL_MODELVIEW_MATRIX, mv);
    glGetDoublev(GL_PROJECTION_MATRIX, pr);
    glGetIntegerv(GL_VIEWPORT, vp);
    sx = sy = sz = 0.0;
    // FUN_180160610: the point is narrowed to float, each eye component rounded to float.
    const double px = static_cast<float>(x - m_cam[0]);
    const double py = static_cast<float>(y - m_cam[1]);
    const double pz = static_cast<float>(z - m_cam[2]);
    const float ez = static_cast<float>(px * mv[2] + py * mv[6] + pz * mv[10] + mv[14]);
    const double ey = static_cast<float>(px * mv[1] + py * mv[5] + pz * mv[9] + mv[13]);
    const double ex = static_cast<float>(py * mv[4] + px * mv[0] + pz * mv[8] + mv[12]);
    const double ew = static_cast<float>(px * mv[3] + py * mv[7] + pz * mv[11] + mv[15]);
    const float f = -ez;
    if (f == 0.0f) return false;
    const float inv = static_cast<float>(1.0 / static_cast<double>(f));   // divsd @0x18016075f
    const double ezd = ez;
    sx = (static_cast<double>(static_cast<float>(ey * pr[4] + ex * pr[0] + ezd * pr[8] + ew * pr[12]) * inv)
              * 0.5 + 0.5) * vp[2] + vp[0];
    sy = (static_cast<double>(static_cast<float>(ex * pr[1] + ey * pr[5] + ezd * pr[9] + ew * pr[13]) * inv)
              * 0.5 + 0.5) * vp[3] + vp[1];
    sz = (static_cast<double>(static_cast<float>(ex * pr[2] + ey * pr[6] + ezd * pr[10] + ew * pr[14]) * inv)
              + 1.0) * 0.5;
    return true;
}

void RenderState::drawFilledBox(double x, double y, double z, int r, int g, int b, int a,
                                double w, double h, double d) {   // FUN_180161280
    glColor4d(r / 255.0, g / 255.0, b / 255.0, a / 255.0);
    drawBox(m_cam, kQuadBox, GL_QUADS, x, y, z, w, h, d);
}

void RenderState::drawOutlineBox(double x, double y, double z, int r, int g, int b,
                                 double w, double h, double d, int a) {   // FUN_180160a10
    glColor4d(r / 255.0, g / 255.0, b / 255.0, a / 255.0);
    drawBox(m_cam, kLineBox, GL_LINES, x, y, z, w, h, d);
}

} // namespace payload
