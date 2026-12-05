#pragma once
// The render-state object: accessor 26 of the variant B accessor table
// (*(DAT_1802e1cb0 + 0x40) + 0xd0), i.e. class-table entry 0x138 "RenderManager".
//   alloc 0x1c0, zeroed by FUN_1801061b0, ctor FUN_18015f760, global DAT_18a2f8598.
//
// Layout (what the payload's own code reads / writes):
//   +0x10/+0x18/+0x20  camera x/y/z (doubles), filled by FUN_18015fab0 every begin()
//   +0x138  byte  GL_LIGHTING was enabled at begin()        (FUN_18015ff60)
//   +0x139  byte  version > 0xd                              (ctor)
//   +0x148  int   line-box vertex count  = 0x18   } written by FUN_180171580 (the app ctor),
//   +0x154  int   quad-box vertex count  = 0x30   } NOT by this object's ctor
//   +0x14c  int   components per vertex  = 3      (ctor)
//   +0x150  int   line-box GL mode       = 1 GL_LINES   (ctor)
//   +0x158  int   = 3 (ctor; sizes the quad buffer in FUN_180171580: +0x158 * 0x30 floats)
//   +0x15c  int   quad-box GL mode       = 7 GL_QUADS   (ctor)
//   +0x160  int   write cursor (-1 at ctor, 0 after each draw)
//   +0x168/+0x178  float buffers for the line box (staging / submitted)
//   +0x170/+0x180  float buffers for the quad box (staging / submitted)
//   +0x190 / +0x198  field ids playerViewX / playerViewY (< 0x23)
//   +0x1a0 / +0x1a8  field ids cameraOrientation / info  (>= 0x23)
//   +0x188  class-table entry 0x138's +0x60 (ctor)
//   +0x1b0  static instance (version <= 0xd)
//   DAT_18a2f85a0: 36 (cos, sin) pairs, angle i * 2pi / 36, built by the ctor.
//
// IMPORTANT (variant B): nothing refreshes this object at RenderTick START. FUN_18015f150 /
// FUN_18014fcd0 are variant A only; in variant B the camera is filled by begin() itself, from
// inside each render hook that uses it. So there is no separate refresh() to wire into
// Events -- call begin() from the hook, exactly as the original does.
#include <jni.h>

namespace payload {

class RenderState {
public:
    static RenderState& instance();           // DAT_18a2f8598

    // FUN_18015ff60(rs, env): glPushMatrix; blend (SRC_ALPHA, ONE_MINUS_SRC_ALPHA); line
    // width 1.5; save+disable lighting; LINE_SMOOTH on; TEXTURE_2D off; DEPTH_TEST off;
    // depth mask off; then refreshCamera() and pushCameraRotation().
    void begin(JNIEnv* env);

    // FUN_18015fab0: camera = renderViewEntity interpolated by renderPartialTicks;
    // y += getEyeHeight() when version > 0x1b. A null renderViewEntity yields camera (0,0,0).
    void refreshCamera(JNIEnv* env);

    // FUN_180160010: version > 0x22 only -- glPushMatrix; glRotatef(pitch, 1,0,0);
    // glRotatef(yaw + 180, 0,1,0) of mc.renderViewEntity. Returns whether it pushed.
    bool pushCameraRotation(JNIEnv* env);

    // FUN_180160890 -> FUN_180160610: world point -> window coordinates using the CURRENT
    // GL modelview / projection / viewport. Outputs are zeroed first and stay zero when
    // the eye-space depth is 0 (the original ignores the return value; it is returned here).
    bool project(double x, double y, double z, double& sx, double& sy, double& sz) const;

    // FUN_180161280: filled box (GL_QUADS, 48 vertices) from (x,y,z) to (x+w,y+h,z+d),
    // camera-relative, colour = ints / 255.
    void drawFilledBox(double x, double y, double z, int r, int g, int b, int a,
                       double w, double h, double d);
    // FUN_180160a10: wireframe box (GL_LINES, 24 vertices), same geometry. Note the
    // original's argument order: colour r,g,b, then size w,h,d, then alpha.
    void drawOutlineBox(double x, double y, double z, int r, int g, int b,
                        double w, double h, double d, int a);

    const double* camera() const { return m_cam; }
    bool lightingWasOn() const { return m_lightingWasOn; }

    // DAT_18a2f85a0
    static const float (&circleTable())[36][2];

private:
    RenderState();
    double m_cam[3] = {0, 0, 0};    // +0x10
    bool   m_lightingWasOn = false; // +0x138
};

} // namespace payload
