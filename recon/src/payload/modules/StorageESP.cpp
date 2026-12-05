// Payload-side StorageESP -- reconstructed from LiteDLL.dll.
//
// Provenance
//   module id   0x12 (VERIFIED, PAYLOAD_UNDERSTANDING.md §13.5 / §14.2: 7 bool + 7 colour)
//   ctor        FUN_1800e5920      vtable 0x1801daf58
//   slot 7      FUN_1800e64b0  onRender3D (499 lines)
//   slot 25     FUN_1800e6470  scalar deleting destructor (nothing module-specific)
//   helpers     FUN_18015ff60 render-state setup (RenderState::begin), FUN_18015fab0 camera
//               position (RenderState::refreshCamera), FUN_1800ee360 / FUN_1800ee210 disable /
//               enable lightmap, FUN_1801438c0 chest type, FUN_180161280 filled 1x1x1 box
//               (RenderState::drawFilledBox: vertex array, GL_QUADS)
//
// Draws a translucent box over every loaded tile entity whose kind is enabled, in that
// kind's colour.
#include "StorageESP.h"
#include "EntityClassify.h"
#include "../RenderState.h"
#include "../Api.h"
#include "../Helpers.h"
#include <windows.h>
#include <GL/gl.h>

namespace payload {

namespace {

// Class-table entries (generated/ClassTable.inc)
constexpr int kTileEntity  = 0x368, kChest = 0x370, kEnderChest = 0x380, kHopper = 0x388,
              kFurnace = 0x390, kDropper = 0x398, kDispenser = 0x3a0, kBlastFurnace = 0x548,
              kTrappedChest = 0x4b8;

void initColor(Setting& c, int idx, float hue) {
    // FUN_1800e5920: +0x22c hue, +0x230 = 1.0, +0x234 = 1.0, +0x238 = 0.5
    // (the exe recon passes (h, 0.5, 1, 1) to its addColor -- same values, its own order)
    c.type = Setting::Color; c.idx = idx; c.h = hue; c.s = 1.0f; c.v = 1.0f; c.a = 0.5f;
}

// FUN_1800ee360 (on = false) / FUN_1800ee210 (on = true): entityRenderer (accessor 0 +0x48)
// disableLightmap (accessor 15 +0x30) / enableLightmap (+0x28), with a 0.0 argument below
// 0xe. >= 0x23: entityRenderer +0x18 (light texture) -> accessor 93 +0x18 / +0x10.
void lightmap(JNIEnv* env, jobject mc, bool on) {
    JniRef er(env, env->GetObjectField(mc, g_api.f(0, 0x48)));
    if (er.isNull()) return;   // RECON guard: FUN_1800ee360 / FUN_1800ee210 make no null test
    const int v = g_api.version();
    if (v < 0x23) {
        jmethodID m = g_api.m(15, on ? 0x28 : 0x30);
        if (!m) return;
        if (v < 0xe) env->CallVoidMethod(er.get(), m, 0.0);
        else         env->CallVoidMethod(er.get(), m);
    } else {
        JniRef lt(env, env->GetObjectField(er.get(), g_api.f(15, 0x18)));
        if (!lt.isNull()) env->CallVoidMethod(lt.get(), g_api.m(93, on ? 0x10 : 0x18));
    }
}

// FUN_1801438c0: 0 = normal chest, non-zero = trapped.
//   < 0x11  TileEntityChest.cachedChestType? (accessor 91 +0x18, int) -- returned as is
//   < 0x1a  the same field as an object: 1 when non-null and not BlockChest$Type.BASIC
//           (accessor 92 +0x10)
//   else    instanceof TrappedChestTileEntity (class-table 0x4b8)
int chestType(JNIEnv* env, jobject te) {
    const int v = g_api.version();
    if (v < 0x11) return env->GetIntField(te, g_api.f(91, 0x18));
    if (v < 0x1a) {
        jobject t = env->GetObjectField(te, g_api.f(91, 0x18));
        if (!t) return 0;
        jobject basic = env->GetStaticObjectField(g_api.accClass(92), g_api.f(92, 0x10));
        const int r = env->IsSameObject(t, basic) ? 0 : 1;
        if (basic) env->DeleteLocalRef(basic);
        env->DeleteLocalRef(t);
        return r;
    }
    return env->IsInstanceOf(te, g_api.cls(kTrappedChest)) ? 1 : 0;
}

} // namespace

StorageESP::StorageESP() : PayloadModule(0x12) {
    auto b = [](Setting& s, int idx, bool def) { s.type = Setting::Bool; s.idx = idx; s.bValue = def; };
    b(m_chests, 0, true);      initColor(m_chestColor, 1, 154.0f);
    b(m_trapped, 2, false);    initColor(m_trappedColor, 3, 0.0f);
    b(m_ender, 4, false);      initColor(m_enderColor, 5, 286.0f);
    b(m_hoppers, 6, false);    initColor(m_hoppersColor, 7, 200.0f);
    b(m_furnaces, 8, false);   initColor(m_furnaceColor, 9, 215.0f);
    b(m_dispensers, 10, false); initColor(m_dispenserColor, 11, 230.0f);
    b(m_droppers, 12, false);  initColor(m_dropperColor, 13, 245.0f);

    Setting* order[] = {&m_chests, &m_chestColor, &m_trapped, &m_trappedColor, &m_ender,
                        &m_enderColor, &m_hoppers, &m_hoppersColor, &m_furnaces,
                        &m_furnaceColor, &m_dispensers, &m_dispenserColor, &m_droppers,
                        &m_dropperColor};
    for (int i = 0; i < 14; ++i) {
        if (i % 2) order[i]->parent = order[i - 1];   // colour -> its bool (+0x218)
        addSetting(order[i]);                         // registration order = idx order
    }
}

// Selection logic of FUN_1800e64b0, kept with its control flow:
//   chest class (0x370): Chests && type 0 -> Chest Color; else Trapped && type 1 -> Trapped
//     (FUN_1801438c0 is called afresh for each test, 0x1800e6a21 / 0x1800e6a4b).
//   otherwise, in order: Ender (0x380), Hoppers (0x388); then
//     Furnaces ON : furnace (0x390) or blast furnace (0x548) -> Furnace Color, else NOTHING --
//                   QUIRK kept: with Furnaces on, dispensers and droppers are never drawn;
//     Furnaces OFF: Dispensers && dispenser (0x3a0) && !dropper (0x398) -> Dispenser Color,
//                   else Droppers && dropper -> Dropper Color.
const Setting* StorageESP::colorFor(JNIEnv* env, jobject te) const {
    auto is = [&](int off) { jclass c = g_api.cls(off); return c && env->IsInstanceOf(te, c); };
    if (is(kChest)) {
        if (m_chests.bValue && chestType(env, te) == 0) return &m_chestColor;
        if (m_trapped.bValue && chestType(env, te) == 1) return &m_trappedColor;
        return nullptr;
    }
    if (m_ender.bValue && is(kEnderChest)) return &m_enderColor;
    if (m_hoppers.bValue && is(kHopper)) return &m_hoppersColor;
    if (m_furnaces.bValue) {
        if (is(kFurnace) || is(kBlastFurnace)) return &m_furnaceColor;
        return nullptr;
    }
    if (m_dispensers.bValue && is(kDispenser) && !is(kDropper)) return &m_dispenserColor;
    if (m_droppers.bValue && is(kDropper)) return &m_dropperColor;
    return nullptr;
}

// slot 7 -- FUN_1800e64b0
void StorageESP::onRender3D(JNIEnv* env, void* ctx) {
    (void)ctx;
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;                                        // RECON guard (none in the original)
    JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
    if (world.isNull()) return;                                     // FUN_180172410

    RenderState& rs = RenderState::instance();
    rs.begin(env);                                                  // FUN_18015ff60

    lightmap(env, mc.get(), false);                                 // FUN_1800ee360
    glPushMatrix();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(1.5f);                                              // movss [0x1801def00] = 1.5 (0x1800e67c0)
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_LINE_SMOOTH);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    // world.loadedTileEntityList (accessor 10 +0x20) is fetched here, BEFORE the second
    // FUN_18015fab0 (0x1800e6815 vs 0x1800e6889).
    JniRef list(env, env->GetObjectField(world.get(), g_api.f(10, 0x20)));
    rs.refreshCamera(env);                                          // FUN_18015fab0 again

    GLint alphaFunc = 0; GLfloat alphaRef = 0;
    glGetIntegerv(GL_ALPHA_TEST_FUNC, &alphaFunc);
    glGetFloatv(GL_ALPHA_TEST_REF, &alphaRef);
    glAlphaFunc(GL_GREATER, 0.0f);

    // List.size = accessor 47 +0x20 (FUN_180104690, re-read every iteration), List.get =
    // accessor 17 +0x20 (FUN_18000acd0).
    if (!list.isNull()) {   // RECON guard: the size call on the list is unguarded (0x1800e68e2)
        const jmethodID size = g_api.m(47, 0x20);
        const jmethodID get  = g_api.m(17, 0x20);
        const int v = g_api.version();
        for (int i = 0; i < env->CallIntMethod(list.get(), size); ++i) {
            jobject te = env->CallObjectMethod(list.get(), get, i);
            // RECON guard: the original has no null test (IsInstanceOf(NULL) is true, then
            // GetObjectClass(NULL) at 0x1800e69a1).
            if (!te) continue;
            // (0x1800e69a1: the original also calls GetObjectClass(te) and discards it.)
            const Setting* c = env->IsInstanceOf(te, g_api.cls(kTileEntity)) ? colorFor(env, te)
                                                                             : nullptr;
            if (c) {
                float r, g, b;
                hsvToRgb(c->h, c->s, c->v, r, g, b);                 // FUN_1800f0a90
                int x, y, z;
                // Read order y, x, z (0x1800e6cbc first); for v != 0xd TileEntity.pos is
                // re-fetched for each coordinate (0x1800e6cde / 0x1800e6dae / 0x1800e6e7e).
                auto posInt = [&](int off) {
                    jobject pos = env->GetObjectField(te, g_api.f(89, 0x18));
                    const int r = pos ? env->GetIntField(pos, g_api.f(90, off)) : 0;
                    if (pos) env->DeleteLocalRef(pos);
                    return r;
                };
                if (v == 0xd) {          // TileEntity xCoord/yCoord/zCoord (accessor 89)
                    y = env->GetIntField(te, g_api.f(89, 0x28));
                    x = env->GetIntField(te, g_api.f(89, 0x20));
                    z = env->GetIntField(te, g_api.f(89, 0x30));
                } else {                 // TileEntity.pos (89 +0x18) -> Vec3i x/y/z (accessor 90)
                    y = posInt(0x18);
                    x = posInt(0x10);
                    z = posInt(0x20);
                }
                // 0x1800e6f08..0x1800e6f68: each channel is mulss by 255.0f (float) then
                // cvttss2si; FUN_180161280(rs, x, y, z, r, g, b, a, 1.0, 1.0, 1.0).
                rs.drawFilledBox(x, y, z, static_cast<int>(r * 255.0f), static_cast<int>(g * 255.0f),
                                 static_cast<int>(b * 255.0f), static_cast<int>(c->a * 255.0f),
                                 1.0, 1.0, 1.0);
            }
            env->DeleteLocalRef(te);
        }
    }

    glAlphaFunc(static_cast<GLenum>(alphaFunc), alphaRef);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    glPopMatrix();
    lightmap(env, mc.get(), true);                                  // FUN_1800ee210
    if (g_api.version() > 0x22) glPopMatrix();
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    if (rs.lightingWasOn()) glEnable(GL_LIGHTING);
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    glPopMatrix();
    // No ExceptionCheck / ExceptionClear: FUN_1800e64b0 makes no such call.
}

} // namespace payload
