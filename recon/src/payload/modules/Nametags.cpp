// Module 0xa = Nametags -- see Nametags.h.
//
// STATUS: settings, entity filter, slots 1 / 10 / 7 / 19 are translated, including the
// slot 7 Equipment block and the slot 19 (>= 0x23) MatrixStack path. Slot 20 is translated
// as control flow only (see Nametags::onRenderOverlay2D: its entry list has no writer in
// the binary, so the per-entry ImGui draw FUN_180167020 is unreachable and not rebuilt).
//
// Version-literal oddities kept as found:
//   * slot 19 on >= 0x23 skips the raw-GL setup (it is gated < 0x23) but still draws the
//     graphical health bars with raw GL and no transform, then the MatrixStack draw.
//     (Audit 2026-12-02: an earlier note here claimed two unpopped pushes; wrong.)
//   * the Equipment block's first item pass sets glColor4f(1, 0, 0, 1) before every armour
//     piece; when the player's inventory is null the 1.1 scale push of a pass is never
//     popped.
//   * the >= 0x23 nameplate text is always white (0xffffffff), not the friend / invisible
//     colour used by the legacy path.
#include "../Trace.h"
#include "Nametags.h"
#include "../Api.h"
#include "../Bridge.h"
#include "../Helpers.h"
#include "../RenderState.h"
#include <windows.h>
#include <GL/gl.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace payload {

std::vector<int> Nametags::s_enchantIds;

namespace {

Nametags*  g_nametags = nullptr;  // DAT_1802e8430
std::mutex g_recLock;             // recon only: 1001 is answered on the bridge thread
float      g_maxAbsorption = 0.f; // DAT_18a2f89f8 (only ever grows)

// FUN_18013c030 / c1a0 / c4c0: < 0x23 Entity.posX/Y/Z (acc 2 +0x20..); later the position
// vector (acc 2 +0x178) -> Vec3d x / y / z (acc 14 +0x10..).
// A null entity reads 0 below 0x23 (0x18013c141); the >= 0x23 branch has no test
// (CallObjectMethod at 0x18013c090) and is only reached with a non-null entity here.
double posAxis(JNIEnv* env, jobject e, int axis) {
    if (g_api.version() > 0x22) {
        JniRef v(env, env->CallObjectMethod(e, g_api.m(2, 0x178)));
        return v.isNull() ? 0.0 : env->GetDoubleField(v.get(), g_api.f(14, 0x10 + 8 * axis));
    }
    if (!e) return 0.0;
    return env->GetDoubleField(e, g_api.f(2, 0x20 + 8 * axis));
}
// The callers test the wrapper inline and use 0 for a null entity (0x1800d3102 / 0x1800d313a,
// 0x1800cf7af / 0x1800cf7e8).
double lastAxis(JNIEnv* env, jobject e, int axis) {  // FUN_18013cd10 / cd50 / cd90
    if (!e) return 0.0;
    return env->GetDoubleField(e, g_api.f(2, 0x58 + 8 * axis));
}
// lastTickPos is read TWICE, then the position: (pos - l2) * pt + l1 (0x1800d3117,
// 0x1800d314e, 0x1800d3162; likewise FUN_1800cf260 and FUN_1800cee10).
double interp(JNIEnv* env, jobject e, int axis, float pt) {
    const double l1 = lastAxis(env, e, axis);
    const double l2 = lastAxis(env, e, axis);
    const double p = posAxis(env, e, axis);
    return (p - l2) * pt + l1;
}
// FUN_18013cb90: <= 0x19 Entity.height (acc 2 +0x50); later Entity.size (+0xd8).height
// (acc 68 +0x10).
float entityHeight(JNIEnv* env, jobject e) {
    if (g_api.version() <= 0x19) return env->GetFloatField(e, g_api.f(2, 0x50));
    JniRef size(env, env->GetObjectField(e, g_api.f(2, 0xd8)));
    return size.isNull() ? 0.f : env->GetFloatField(size.get(), g_api.f(68, 0x10));
}
float partialTicks(JNIEnv* env, jobject mc) {         // timer (acc 0 +0x88), acc 50 +0x10
    JniRef timer(env, env->GetObjectField(mc, g_api.f(0, 0x88)));
    // RECON guard: GetFloatField on the timer is untested (0x1800d3059 / 0x1800cf71a).
    return timer.isNull() ? 0.f : env->GetFloatField(timer.get(), g_api.f(50, 0x10));
}
// FUN_1800ef3a0 .. FUN_1800ef620: GlStateManager statics (accessor 57, CallStaticVoidMethod
// through FUN_1800ed310). Each tests DAT_1802d6f50 == 0xd first, then the byte
// DAT_1802d6f10+0x13 (e.g. 0x1800ef3a0 / 0x1800ef3b0); either one falls back to raw GL.
// That byte's only writer is FUN_180024bb0 at 0x180025007 (deobfuscated-client path, together
// with ctx+0x21), i.e. g_api.deobfVanilla(). The fallbacks are kept as found: those for
// 0x48 / 0x70 are the reverse of their accessor names.
bool rawGl() { return g_api.version() == 0xd || g_api.deobfVanilla(); }
void gsm(JNIEnv* env, int slot) {
    if (rawGl()) {
        switch (slot) {
        case 0x28: glEnable(GL_LIGHTING); break;     // FUN_1800ef3a0 enableLighting
        case 0x30: glDisable(GL_LIGHTING); break;    // FUN_1800ef3f0 disableLighting
        case 0x40: glDisable(GL_DEPTH_TEST); break;  // FUN_1800ef4e0 disableDepth
        case 0x48: glDisable(GL_BLEND); break;       // FUN_1800ef530 enableBlend (sic)
        case 0x58: glEnable(GL_TEXTURE_2D); break;   // FUN_1800ef5d0 enableTexture2D
        case 0x68: glEnable(GL_DEPTH_TEST); break;   // FUN_1800ef490 enableDepth
        case 0x70: glEnable(GL_BLEND); break;        // FUN_1800ef580 disableBlend (sic)
        }
        return;
    }
    env->CallStaticVoidMethod(g_api.accClass(57), g_api.m(57, slot));
}
void gsmDepthMask(JNIEnv* env, bool on) {             // FUN_1800ef440 (slot 0x38)
    if (rawGl()) { glDepthMask(on ? GL_TRUE : GL_FALSE); return; }   // 0x1800ef440 / 0x1800ef450
    env->CallStaticVoidMethod(g_api.accClass(57), g_api.m(57, 0x38), static_cast<jboolean>(on));
}
void gsmColor(JNIEnv* env, float r, float g, float b, float a) {   // FUN_1800ef620 (0x78)
    if (rawGl()) { glColor4f(r, g, b, a); return; }   // 0x1800ef624 / 0x1800ef642
    env->CallStaticVoidMethod(g_api.accClass(57), g_api.m(57, 0x78), r, g, b, a);
}
// FUN_18015ee00 (+0x18) and the inline +0x10 call: RenderHelper statics (accessor 56; names
// from the generated table: +0x18 enableStandardItemLighting, +0x10 disable...).
void itemLighting(JNIEnv* env, int slot) {
    env->CallStaticVoidMethod(g_api.accClass(56), g_api.m(56, slot));
}
// FUN_1800ee360 / FUN_1800ee210 (< 0x23): EntityRenderer (acc 0 +0x48) disableLightmap
// (acc 15 +0x30) / enableLightmap (+0x28). Below 0xe they take one argument, passed as 0.
void lightmap(JNIEnv* env, jobject mc, bool enable) {
    JniRef er(env, env->GetObjectField(mc, g_api.f(0, 0x48)));
    // RECON guard: FUN_1800ee360 tests only the method id (0x1800ee469); a null renderer
    // goes into CallVoidMethod (0x1800ee476 / 0x1800ee496).
    if (er.isNull()) return;
    jmethodID m = g_api.m(15, enable ? 0x28 : 0x30);
    if (!m) return;
    if (g_api.version() < 0xe) env->CallVoidMethod(er.get(), m, 0.0);
    else env->CallVoidMethod(er.get(), m);
}

// FUN_180160290(x1, y1, x2, y2, r, g, b, a)
void rect(double x1, double y1, double x2, double y2, double r, double g, double b, double a) {
    glEnable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_LINE_SMOOTH);
    glPushMatrix();
    glColor4d(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2d(x2, y1);
    glVertex2d(x1, y1);
    glVertex2d(x1, y2);
    glVertex2d(x2, y2);
    glEnd();
    glColor4d(1.0, 1.0, 1.0, 1.0);
    glPopMatrix();
    glDisable(GL_LINE_SMOOTH);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
}

// FUN_18013d740 + FUN_18016a170: getDisplayName (acc 2 +0x118) -> getFormattedText
// (acc 31 +0x10), copied with GetStringRegion into the 0x200-byte buffer local_2e8.
std::wstring displayName(JNIEnv* env, jobject e) {
    JniRef comp(env, env->CallObjectMethod(e, g_api.m(2, 0x118)));
    // RECON guard: FUN_18016a170 tests neither the component nor the string; it calls
    // getFormattedText (0x18016a1a8) and GetStringLength (0x18016a1ba) on them directly.
    if (comp.isNull()) return {};
    JniRef js(env, env->CallObjectMethod(comp.get(), g_api.m(31, 0x10)));
    if (js.isNull()) return {};   // RECON guard: see above
    jsize n = env->GetStringLength(static_cast<jstring>(js.get()));
    if (n > 0xff) n = 0xff;   // recon guard: the original copies unbounded
    std::wstring w(static_cast<size_t>(n), L'\0');
    if (n) env->GetStringRegion(static_cast<jstring>(js.get()), 0, n,
                                reinterpret_cast<jchar*>(&w[0]));
    // The name is appended with a wcscpy loop (0x1800d3c70) and measured with wcslen
    // (0x1800d40d0; FUN_1800cee10 0x1800cf010): it ends at the first U+0000.
    const size_t nul = w.find(L'\0');
    if (nul != std::wstring::npos) w.resize(nul);
    return w;
}

// The health / absorption number: floor((v*0.5 + 0.25) * 2) * 0.5 through "%f"
// (FUN_1800da3a0, format at 0x1801da930), cut two characters after the '.'.
// The cut length is find(L".") + 2 (FUN_1800d6c20 returns -1 when there is no '.', e.g.
// "inf" / "nan"): 0x1800d3e0d `add eax, 2` / 0x1800d3f6a `lea r9, [rax + 2]`, so a string
// without a '.' keeps its first character only.
std::wstring halfHearts(float v) {
    const double r = std::floor((static_cast<double>(v * 0.5f) + 0.25) * 2.0) * 0.5;
    wchar_t b[64];
    swprintf(b, 64, L"%f", r);
    std::wstring s = b;
    const size_t dot = s.find(L'.');
    return s.substr(0, dot == std::wstring::npos ? 1 : dot + 2);
}


// FUN_180103bd0 below 0x23 -> FUN_1801045d0: FontRenderer.drawString (acc 32 +0x10). Up to
// 0x19 the (String, int, int, int) overload; 0x1a..0x22 the (String, float, float, int) one
// (floats go through the varargs as doubles: int -> float -> double, cvtdq2ps + cvtps2pd at
// 0x180104651..0x18010465a).
void drawString(JNIEnv* env, jobject font, jobject s, int x, int y, jint colour) {
    jmethodID m = g_api.m(32, 0x10);
    // RECON guard: FUN_180103bd0 / FUN_1801045d0 test neither the font nor the method id
    // (CallIntMethod at 0x18010462b..). A null string is passed through, as there.
    if (!font || !m) return;
    if (g_api.version() > 0x19)
        env->CallIntMethod(font, m, s, static_cast<double>(static_cast<float>(x)),
                           static_cast<double>(static_cast<float>(y)), colour);
    else
        env->CallIntMethod(font, m, s, x, y, colour);
}

// ---- Equipment helpers (FUN_1800d2c50 0x1800d4823..) ----

// FUN_180139b50: version 0xd (DAT_1802d6f50, 0x180139b5c) -> with DAT_1802d6f01 set
// (0x180139b72) the instance cached in accessor 58 +0x48, otherwise RenderItem.getInstance
// (acc 58 +0x18); else Minecraft.renderItem (acc 0 +0xa0). DAT_1802d6f01 = ctx+0x54, copied
// by every accessor ctor (FUN_180011cd0, 0x180011d5a), so it equals g_api.vanilla().
// Accessor 58 +0x48 = NewGlobalRef(NewObjectV(RenderItem, <init>()V)), built by the acc 58
// ctor (0x1800eedc9..0x1800eee12); Api keeps it as g_api.renderItem58() (Api.cpp, built when
// vanilla && version == 0xd, null if the class or <init> did not resolve). getInstance is not
// bound on that vanilla (+0x48) path anyway (ApiTable acc 58 +0x18: !V && v == 0xd); it is
// bound on the non-vanilla branch below.
// Either object is wrapped in a fresh holder (0x180139ba7 / 0x180139c07) that takes
// NewGlobalRef of it (vtable +0xa8 at 0x180139c3c) when non-null; the recon hands back a local
// ref instead, as with the other holder-returning helpers (the caller owns it either way).
jobject renderItemObj(JNIEnv* env, jobject mc) {
    if (g_api.version() == 0xd) {
        if (g_api.vanilla()) {                 // acc 58 +0x48 (0x180139b8a)
            jobject ri = g_api.renderItem58();
            return ri ? env->NewLocalRef(ri) : nullptr;
        }
        jmethodID m = g_api.m(58, 0x18);
        return m ? env->CallStaticObjectMethod(g_api.accClass(58), m) : nullptr;
    }
    return env->GetObjectField(mc, g_api.f(0, 0xa0));
}

// FUN_1800eebd0(renderItem, font, textureManager, stack, x, y): version 0xd the
// (FontRenderer, TextureManager, ItemStack, int, int) overload at acc 58 +0x20; else
// renderItemIntoGUI(ItemStack, int, int) at +0x30 (a tail jump keeping x / y on the stack).
void renderItemIntoGui(JNIEnv* env, jobject ri, jobject font, jobject tm, jobject stack,
                       int x, int y) {
    if (!ri) return;
    if (g_api.version() == 0xd) {
        if (jmethodID m = g_api.m(58, 0x20)) env->CallVoidMethod(ri, m, font, tm, stack, x, y);
    } else if (jmethodID m = g_api.m(58, 0x30)) {
        env->CallVoidMethod(ri, m, stack, x, y);
    }
}

// FUN_1800eec60(renderItem, font, textureManager, stack, x): y is the literal -26. Version
// 0xd: acc 58 +0x28 (font, tm, stack, x, -26, null); else renderItemOverlays(font, stack,
// x, -26) at +0x38.
void renderItemOverlays(JNIEnv* env, jobject ri, jobject font, jobject tm, jobject stack, int x) {
    if (!ri) return;
    if (g_api.version() == 0xd) {
        if (jmethodID m = g_api.m(58, 0x28))
            env->CallVoidMethod(ri, m, font, tm, stack, x, -26, static_cast<jobject>(nullptr));
    } else if (jmethodID m = g_api.m(58, 0x38)) {
        env->CallVoidMethod(ri, m, font, stack, x, -26);
    }
}

// FUN_180141870: the armour stacks. < 0x13 InventoryPlayer.armorInventory (acc 6 +0x20, an
// array); later the armour NonNullList (acc 6 +0x28) -> toArray (acc 47 +0x18). Every
// element is kept, null ones included.
std::vector<JniRef> armourList(JNIEnv* env, jobject inv) {
    std::vector<JniRef> out;
    jobject arr = nullptr;
    if (g_api.version() < 0x13) {
        arr = env->GetObjectField(inv, g_api.f(6, 0x20));
    } else {
        JniRef list(env, env->GetObjectField(inv, g_api.f(6, 0x28)));
        if (!list.isNull()) arr = env->CallObjectMethod(list.get(), g_api.m(47, 0x18));
    }
    if (!arr) return out;
    // The length is re-read on every loop test (0x180141999, 0x180141a3c) and the array's
    // local ref is not deleted (FUN_180141870).
    for (jsize i = 0; i < env->GetArrayLength(static_cast<jobjectArray>(arr)); ++i)
        out.emplace_back(env, env->GetObjectArrayElement(static_cast<jobjectArray>(arr), i));
    return out;
}

jobject itemOf(JNIEnv* env, jobject stack) {          // FUN_180142440: ItemStack.getItem
    // RECON guard (`stack ?`): FUN_180142440 calls getItem on the holder untested.
    return stack ? env->CallObjectMethod(stack, g_api.m(7, 0x20)) : nullptr;
}

jobject newStack(JNIEnv* env, jobject item) {         // FUN_180142840: new ItemStack(item)
    jclass k = g_api.accClass(7);
    jmethodID ctor = g_api.m(7, 0x30);
    return (k && ctor) ? env->NewObject(k, ctor, item) : nullptr;
}

// FUN_180157f30: NBTTagList size. Above 0x19 the backing list (acc 59 +0x10) -> size()
// (acc 47 +0x20); else tagCount() (acc 59 +0x18).
int tagCount(JNIEnv* env, jobject list) {
    if (g_api.version() > 0x19) {
        JniRef l(env, env->GetObjectField(list, g_api.f(59, 0x10)));
        return l.isNull() ? 0 : env->CallIntMethod(l.get(), g_api.m(47, 0x20));
    }
    return env->CallIntMethod(list, g_api.m(59, 0x18));
}

// FUN_180158070 (getCompoundTagAt, acc 59 +0x20) + FUN_180157d70 (getShort, acc 60 +0x10).
short tagShort(JNIEnv* env, jobject list, int i, const char* key) {
    JniRef tag(env, env->CallObjectMethod(list, g_api.m(59, 0x20), i));
    if (tag.isNull()) return 0;
    JniRef k(env, env->NewStringUTF(key));
    return env->CallShortMethod(tag.get(), g_api.m(60, 0x10), k.get());
}

// < 0x11: Enchantment.enchantmentsList (acc 61 +0x78, copied into a vector by FUN_1800f1d40
// and indexed by id unchecked -- bounds-checked here); else getEnchantmentByID (acc 61
// +0x90, FUN_1800f2040).
// FUN_1800f1d40 (< 0x11): one GetStaticObjectField, every element wrapped in a global ref;
// built once per stack before the tag count (0x1800d5233) and freed after the loop
// (0x1800d56ad..0x1800d5702).
std::vector<jobject> enchantTable(JNIEnv* env) {
    std::vector<jobject> out;
    jclass k = g_api.accClass(61);
    if (!k) return out;
    JniRef arr(env, env->GetStaticObjectField(k, g_api.f(61, 0x78)));
    if (arr.isNull()) return out;
    const jsize n = env->GetArrayLength(static_cast<jobjectArray>(arr.get()));
    for (jsize i = 0; i < n; ++i) {
        jobject el = env->GetObjectArrayElement(static_cast<jobjectArray>(arr.get()), i);
        out.push_back(el ? env->NewGlobalRef(el) : nullptr);
        if (el) env->DeleteLocalRef(el);
    }
    return out;
}
jobject enchantmentById(JNIEnv* env, int id, const std::vector<jobject>& table) {
    jclass k = g_api.accClass(61);
    if (!k) return nullptr;
    if (g_api.version() < 0x11) {
        // RECON guard: the original indexes vec[id] unchecked.
        if (id < 0 || id >= static_cast<int>(table.size()) || !table[id]) return nullptr;
        return env->NewLocalRef(table[id]);
    }
    jmethodID m = g_api.m(61, 0x90);
    return m ? env->CallStaticObjectMethod(k, m, id) : nullptr;
}

// FUN_1800f1e70(ench, buf, lvl): < 0x1a getTranslatedName(lvl) (acc 61 +0x88, a String);
// else acc 61 +0x98 (a text component) -> acc 31 +0x10. Only buf[0] is used by the caller.
char enchantInitial(JNIEnv* env, jobject ench, int lvl) {
    JniRef s;
    if (g_api.version() < 0x1a) {
        if (jmethodID m = g_api.m(61, 0x88)) s = JniRef(env, env->CallObjectMethod(ench, m, lvl));
    } else if (jmethodID m = g_api.m(61, 0x98)) {
        // FUN_1800f1e70 reads accessor 61 +0x98 on >= 0x1a, but the accessor ctor
        // FUN_1800f20f0 (object 0xa0 bytes) never writes that slot: an original bug. The
        // recon table has no entry, so this branch is skipped and the initial is blank.
        JniRef comp(env, env->CallObjectMethod(ench, m, lvl));
        if (!comp.isNull()) s = JniRef(env, env->CallObjectMethod(comp.get(), g_api.m(31, 0x10)));
    }
    if (s.isNull()) return '\0';
    const char* p = env->GetStringUTFChars(static_cast<jstring>(s.get()), nullptr);
    const char c = p ? p[0] : '\0';
    if (p) env->ReleaseStringUTFChars(static_cast<jstring>(s.get()), p);
    return c;
}

// One enchantment label at 0.7 scale: depth test and lighting saved and switched off, a
// black copy at +1 / +1, then the white text.
// getMinecraft once per label, the font read before each drawString (0x1800d5499,
// 0x1800d554d, 0x1800d5598; 0x1800d5aea, 0x1800d5b9e, 0x1800d5bed).
void drawEnchantLabel(JNIEnv* env, const std::string& label, int x, int y) {
    // NewStringUTF (FUN_180027770, 0x1800d5447) comes before getMinecraft (0x1800d5499); the
    // Minecraft holder is freed before the string's DeleteLocalRef (FUN_1800da6c0).
    JniRef js(env, env->NewStringUTF(label.c_str()));
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    glPushMatrix();
    const GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
    if (depth) glDisable(GL_DEPTH_TEST);
    const GLboolean light = glIsEnabled(GL_LIGHTING);
    if (light) glDisable(GL_LIGHTING);
    glScaled(0.7, 0.7, 0.7);
    const double k = 1.4285714285714286;   // 1 / 0.7, literal
    { JniRef font(env, env->GetObjectField(mc.get(), g_api.f(0, 0x68)));
      drawString(env, font.get(), js.get(), static_cast<int>(x * k) + 1,
                 static_cast<int>(y * k) + 1, static_cast<jint>(0xff000000)); }
    { JniRef font(env, env->GetObjectField(mc.get(), g_api.f(0, 0x68)));
      drawString(env, font.get(), js.get(), static_cast<int>(x * k), static_cast<int>(y * k),
                 static_cast<jint>(0xffffffff)); }
    glScaled(k, k, k);
    if (light) glEnable(GL_LIGHTING);
    if (depth) glEnable(GL_DEPTH_TEST);
    glPopMatrix();
}

// FUN_1801604e0 / FUN_1801603b0: the view angles. < 0x23 RenderManager playerViewY /
// playerViewX (acc 26 +0x198 / +0x190); later RenderManager.info (acc 26 +0x1a8) ->
// ActiveRenderInfo yaw / pitch (acc 95 +0x20 / +0x18). The original reads the instance
// cached at acc 26 +0x140 (see renderManagerObj).
// acc 26 +0x140 is stored once by FUN_180171580 (0x18017191d `mov [rbx + rcx]`, rbx =
// the acc 26 object), keyed on acc 26 +0x139 = `0xd < version` (FUN_18015f760; test at
// 0x1801718b2):
//   +0x139 == 0 (version <= 0xd): GetStaticObjectField(acc 26 class +0x188, +0x1b0 "instance");
//   else: getMinecraft, then GetObjectField(mc, acc 0 +0x60 renderManager).
// The original keeps that raw (init-time) reference; the recon fetches the same object here.
// (acc 0 +0x60 is not bound on version 0xd, ApiTable `v <= 0xc || v >= 0xe`.)
jobject renderManagerObj(JNIEnv* env, jobject mc) {
    if (g_api.version() > 0xd) return env->GetObjectField(mc, g_api.f(0, 0x60));
    jclass k = g_api.accClass(26);
    // RECON guard: the original calls GetStaticObjectField with the class unchecked.
    return k ? env->GetStaticObjectField(k, g_api.f(26, 0x1b0)) : nullptr;
}
void viewAngles(JNIEnv* env, jobject mc, float& viewY, float& viewX) {
    viewY = viewX = 0.f;
    JniRef rm(env, renderManagerObj(env, mc));
    if (rm.isNull()) return;   // RECON guard: FUN_1801604e0 / FUN_1801603b0 read +0x140 untested
    if (g_api.version() < 0x23) {
        viewY = env->GetFloatField(rm.get(), g_api.f(26, 0x198));
        viewX = env->GetFloatField(rm.get(), g_api.f(26, 0x190));
        return;
    }
    JniRef info(env, env->GetObjectField(rm.get(), g_api.f(26, 0x1a8)));
    if (info.isNull()) return;
    viewY = env->GetFloatField(info.get(), g_api.f(95, 0x20));
    viewX = env->GetFloatField(info.get(), g_api.f(95, 0x18));
}

// ---- >= 0x23 MatrixStack draw (FUN_1800cf260, LAB_1800d22ec) ----

// ms.push(); ms.translate(0, h + 0.5, z); ms.rotate(RenderManager.cameraOrientation);
// ms.scale(-s, -s, s); returns ms.getLast().matrix. MatrixStack = acc 96 (+0x20 push,
// +0x30 translate, +0x38 rotate, +0x40 scale, +0x48 getLast), Entry.matrix = acc 100 +0x10;
// cameraOrientation = acc 26 +0x1a0 (FUN_18015fa90).
// The entity height is read inside each push (FUN_18013cb90 at 0x1800d2302 and 0x1800d241c).
jobject pushTagMatrix(JNIEnv* env, jobject mc, jobject ms, jobject e, double z, float s) {
    env->CallVoidMethod(ms, g_api.m(96, 0x20));
    const float height = entityHeight(env, e);
    env->CallVoidMethod(ms, g_api.m(96, 0x30), 0.0, static_cast<double>(height + 0.5f), z);
    {
        JniRef rm(env, env->GetObjectField(mc, g_api.f(0, 0x60)));
        // RECON guard (`rm.isNull()`): FUN_18015fa90 reads acc 26 +0x140 untested. On >= 0x23
        // (the only caller) +0x140 is Minecraft.renderManager, as read here (renderManagerObj).
        JniRef q(env, rm.isNull() ? nullptr : env->GetObjectField(rm.get(), g_api.f(26, 0x1a0)));
        env->CallVoidMethod(ms, g_api.m(96, 0x38), q.get());
    }
    env->CallVoidMethod(ms, g_api.m(96, 0x40), static_cast<double>(-s), static_cast<double>(-s),
                        static_cast<double>(s));
    JniRef last(env, env->CallObjectMethod(ms, g_api.m(96, 0x48)));
    return last.isNull() ? nullptr : env->GetObjectField(last.get(), g_api.f(100, 0x10));
}

} // namespace

std::vector<int> nametagsOverlayWords() {
    std::vector<int> w{0};
    if (g_nametags) {
        std::lock_guard<std::mutex> lk(g_recLock);
        for (const auto& r : g_nametags->m_records) {
            w.push_back(r->entityId);
            w.push_back(static_cast<int>(r->x * 1000.0));
            w.push_back(static_cast<int>(r->y * 1000.0));
            w.push_back(static_cast<int>(r->z * 1000.0));
            w.push_back(static_cast<int>(r->dist));
            w.push_back(static_cast<int>(r->text.size()));
            w.insert(w.end(), r->text.begin(), r->text.end());
        }
    }
    w[0] = static_cast<int>(w.size());
    return w;
}

Nametags::Nametags() : PayloadModule(0xa) {
    g_nametags = this;
    // Overlay message 1001 is always answered by FUN_18015bd40 in the original (it looks the
    // module up by id 0xa, cached at DAT_18a2f8ec0); unset, the recon bridge would reply {0}
    // instead of {1} for an empty list. The owning module installs it (Bridge.h).
    g_overlay[1] = nametagsOverlayWords;
    auto b = [&](Setting& s, int idx, bool def) {
        s.type = Setting::Bool; s.idx = idx; s.bValue = def;
    };
    b(m_invisibles, 0, false);
    b(m_health, 1, false);
    m_display.type = Setting::Enum; m_display.idx = 9; m_display.selected = kOptText;
    b(m_absorbtion, 8, false);
    // FUN_180017550(parent = Health, child): Display and Absorbtion hang off Health.
    m_display.parent = &m_health;
    m_absorbtion.parent = &m_health;
    b(m_distance, 2, false);
    b(m_players, 3, true);
    b(m_mobs, 4, false);
    b(m_animals, 5, false);
    b(m_equipment, 6, false);
    b(m_overlayMode, 7, false);
    b(m_autoScale, 10, true);
    m_size.type = Setting::Int; m_size.idx = 0; m_size.iValue = 100;   // FUN_1800174b0(obj, 0, 100)

    // FUN_180017590 registration order (0x1800cdc09..0x1800ce262): bool0; bool1, enum9,
    // bool8 (after the two links); bool2, 3, 4, 5, 6, 7, 10; int0.
    for (Setting* s : {&m_invisibles, &m_health, &m_display, &m_absorbtion, &m_distance,
                       &m_players, &m_mobs, &m_animals, &m_equipment, &m_overlayMode,
                       &m_autoScale, &m_size})
        addSetting(s);
}

// slot 1 -- FUN_1800d6650: only when the list is empty. Ids, in order (Enchantment ids):
// 0 Protection, 34 Unbreaking, 16 Sharpness, 20 Fire Aspect, 32 Efficiency,
// 2 Feather Falling, 48 Power, 50 Flame, 49 Punch, 35 Fortune, 51 Infinity, 7 Thorns,
// 19 Knockback.
void Nametags::onEnableJni(JNIEnv*) {
    if (!s_enchantIds.empty()) return;
    s_enchantIds = {0, 0x22, 0x10, 0x14, 0x20, 2, 0x30, 0x32, 0x31, 0x23, 0x33, 7, 0x13};
}

// slot 10 -- FUN_1800d6960: world (Minecraft +0x20) null -> free and clear +0x278.
void Nametags::onClientTick(JNIEnv* env) {
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    if (mc.isNull()) return;   // RECON guard: FUN_1800d6960 reads the world from an untested Minecraft
    JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
    if (world.isNull()) {
        std::lock_guard<std::mutex> lk(g_recLock);
        m_records.clear();
    }
}

// FUN_1800cec40 (verified against the disasm at 0x1800cec40):
//   Players && instanceof EntityPlayer            (class table +0x50)
//   || Animals && (EntityAnimal || EntityCreature) (+0x238 / +0x240)
//   || Mobs && (EntityMob || EntitySlime)         (+0x248 / +0x250)
//   || EntityDragon || EntityGhast                (+0x260 / +0x258) -- UNGATED: these two
//      classes pass even with every toggle off. Literal, not a recon error.
bool Nametags::passesFilter(JNIEnv* env, jobject e) const {
    auto is = [&](int off) { jclass k = g_api.cls(off); return k && env->IsInstanceOf(e, k); };
    if (m_players.bValue && is(0x50)) return true;
    if (m_animals.bValue && (is(0x238) || is(0x240))) return true;
    if (m_mobs.bValue && (is(0x248) || is(0x250))) return true;
    return is(0x260) || is(0x258);
}

// slot 19 -- FUN_1800cf260.
//   Overlay mode on -> return. (So on >= 0x23, where slot 7 does nothing, Overlay mode
//   never fills +0x278: literal.)
//   < 0x23 (RenderLivingEvent$Specials$Pre): entity = event.entity (acc 29 +0x10); when it
//     is an EntityOtherPlayerMP (class +0xe8) that passes the filter, the vanilla tag is
//     cancelled (Event.setCanceled(true), acc 30 +0x10). The module draws its own in slot 7.
//   >= 0x23 (RenderNameplateEvent): entity = event.entity (acc 63 +0x10); EntityLivingBase
//     (class +0x48) passing the filter; skipped when posX, posY and posZ are all 0. No
//     Invisibles / self test here (unlike slot 7). Then the per-entity body of slot 7
//     (drawTag) with the event's MatrixStack (acc 98 +0x10).
void Nametags::onRenderLiving(JNIEnv* env, jobject event) {
    if (m_overlayMode.bValue) return;
    if (g_api.version() < 0x23) {
        // getMinecraft (0x1800d2948), event.entity (0x1800d29fa), mc.player (0x1800d2a67,
        // unused), then the entity null test (0x1800d2ac4).
        JniRef mc0(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
        JniRef e(env, env->GetObjectField(event, g_api.f(29, 0x10)));
        // RECON guard: the mc.player read at 0x1800d2a67 does not test Minecraft.
        JniRef pl0(env, mc0.isNull() ? nullptr : env->GetObjectField(mc0.get(), g_game.fPlayer));
        if (e.isNull()) return;
        jclass other = g_api.cls(0xe8);
        if (other && env->IsInstanceOf(e.get(), other) && passesFilter(env, e.get()))
            env->CallVoidMethod(event, g_api.m(30, 0x10), JNI_TRUE);
        if (env->ExceptionCheck()) env->ExceptionClear();   // RECON guard: not in the original
        return;
    }

    JniRef e(env, env->GetObjectField(event, g_api.f(63, 0x10)));
    // RECON guard: no test in the original; a null entity passes both filters (IsInstanceOf
    // on null is true) and reaches the untested >= 0x23 posX (0x1800cfa00 -> 0x18013c090).
    if (e.isNull()) return;
    // The filter runs twice: once on the bare entity (0x1800cf3d9), then again after the
    // EntityLivingBase test (0x1800cf65b). The event's acc 98 +0x10 / +0x20 / +0x18 objects are
    // read once between the two (0x1800cf405 / 0x1800cf477 / 0x1800cf4e9); only +0x10, the
    // MatrixStack, is used (by the draw, 0x1800d22f2 [rbp-0x40]), and it is not read again.
    if (!passesFilter(env, e.get())) return;
    JniRef ms(env, env->GetObjectField(event, g_api.f(98, 0x10)));
    JniRef evContent(env, env->GetObjectField(event, g_api.f(98, 0x20)));
    JniRef evBuffer(env, env->GetObjectField(event, g_api.f(98, 0x18)));
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    // RECON guard: mc.player is read from an untested Minecraft (0x1800cf5d0).
    if (mc.isNull()) return;
    JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
    // RECON guard: no test; the player's posX on >= 0x23 is untested (0x1800cf814 -> 0x18013c090).
    if (player.isNull()) return;
    jclass living = g_api.cls(0x48);
    if (!living || !env->IsInstanceOf(e.get(), living) || !passesFilter(env, e.get())) return;

    RenderState& rs = RenderState::instance();
    rs.refreshCamera(env);                   // FUN_18015fab0
    const double* rp = rs.camera();
    const float pt = partialTicks(env, mc.get());
    double rel[3], prel[3];
    // Player axes first (0x1800cf7c6..0x1800cf92a), then the entity's (0x1800cf9b9..0x1800cfb36).
    for (int a = 0; a < 3; ++a) prel[a] = interp(env, player.get(), a, pt) - rp[a];
    for (int a = 0; a < 3; ++a) rel[a] = interp(env, e.get(), a, pt) - rp[a];
    const double dx = rel[0] - prel[0], dy = rel[1] - prel[1], dz = rel[2] - prel[2];
    const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    // player.getDistanceToEntity(e), result discarded (0x1800cfbd4).
    env->CallFloatMethod(player.get(), g_game.mGetDistanceToEntity, e.get());
    if (posAxis(env, e.get(), 0) == 0.0 && posAxis(env, e.get(), 1) == 0.0 &&
        posAxis(env, e.get(), 2) == 0.0)
        return;
    env->GetIntField(event, g_api.f(98, 0x28));   // packedLight, result unused (0x1800cff2a)
    drawTag(env, mc.get(), player.get(), e.get(), rel, dist, pt, rp, ms.get());
    if (env->ExceptionCheck()) env->ExceptionClear();   // RECON guard: not in FUN_1800cf260
}

// FUN_1800cee10(instance, player, e, text, partialTicks): find the record whose id equals
// e.entityId (GetIntField acc 2 +0x48; the LAST match wins), else append a zeroed one; then
// overwrite position / distance / id / text and set +0x28. +0x04 is never reset.
void Nametags::upsertRecord(JNIEnv* env, jobject player, jobject e, const std::wstring& text,
                            float pt, const double rp[3]) {
    const int id = env->GetIntField(e, g_api.f(2, 0x48));
    OverlayRec* rec = nullptr;
    for (auto& r : m_records) if (r->entityId == id) rec = r.get();
    if (!rec) { m_records.push_back(std::make_unique<OverlayRec>()); rec = m_records.back().get(); }
    // X, Y, Z first (0x1800cef26..), the height afterwards (0x1800cefbf).
    const double ix = interp(env, e, 0, pt), iy = interp(env, e, 1, pt), iz = interp(env, e, 2, pt);
    const float h = entityHeight(env, e);
    rec->x = ix - rp[0];
    rec->y = static_cast<double>(h) + (iy - rp[1]) + 0.5;
    rec->z = iz - rp[2];
    // FUN_18013bfb0 returns 0 for a null player (0x18013bfbc).
    rec->dist = player ? env->CallFloatMethod(player, g_game.mGetDistanceToEntity, e) : 0.f;
    rec->entityId = env->GetIntField(e, g_api.f(2, 0x48));   // re-read, 0x1800ceffc
    rec->seen = true;
    rec->text.assign(text.begin(), text.end());   // one int per UTF-16 unit
}

// FUN_1800cf080: every record not seen this frame counts +0x04 up; any past 20 marks it (the
// LAST such record is taken). All +0x28 flags are cleared. The marked record moves to
// +0x290, which the next slot 7 frees.
void Nametags::pruneRecords() {
    OverlayRec* drop = nullptr;
    for (auto& r : m_records) {
        if (!r->seen && ++r->missed > 0x14) drop = r.get();
        r->seen = false;
    }
    if (!drop) return;
    for (auto it = m_records.begin(); it != m_records.end(); ++it) {
        if (it->get() == drop) {
            m_dropped.push_back(std::move(*it));
            m_records.erase(it);
            break;
        }
    }
}

// slot 7 -- FUN_1800d2c50 (the whole body is gated on version < 0x23).
void Nametags::onRender3D(JNIEnv* env, void*) {
    if (g_api.version() >= 0x23) return;
    // The render snapshot the exe reads through message 1002 (Bridge.h).
    glGetDoublev(GL_MODELVIEW_MATRIX, g_renderSnapshot->modelview);
    glGetDoublev(GL_PROJECTION_MATRIX, g_renderSnapshot->projection);
    glGetIntegerv(GL_VIEWPORT, g_renderSnapshot->viewport);

    std::lock_guard<std::mutex> lk(g_recLock);
    // The original has no early exit: every path ends at the +0x290 free and FUN_1800cf080
    // (0x1800d63db -> 0x1800d65c8..). The RECON guards below skip to that tail.
    [&] {
        JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
        // RECON guard: world / player are read from an untested Minecraft (0x1800d2dc1).
        if (mc.isNull()) return;
        JniRef world(env, env->GetObjectField(mc.get(), g_game.fWorld));
        // No player test in the original (0x1800d2e3a): a null player reads as 0 and its
        // distance calls are skipped (0x1800d3102, 0x1800d3991, 0x1800d3b7b, 0x18013bfbc).
        JniRef player(env, env->GetObjectField(mc.get(), g_game.fPlayer));
        // RECON guard: FUN_180143e70 reads from an untested world (0x180143ea6 / 0x180143f0f).
        if (world.isNull()) return;
        // FUN_180143e70: the world's entities, then Iterable.iterator (acc 72 +0x10).
        JniRef coll(env, g_api.version() < 0x1a
                             ? env->GetObjectField(world.get(), g_game.fLoadedEntityList)
                             : env->CallObjectMethod(world.get(), g_game.mGetEntities));
        // RECON guard: iterator() on an untested collection (0x1800d2f43).
        if (coll.isNull()) return;
        JniRef it(env, env->CallObjectMethod(coll.get(), g_game.mIterator));
        // RECON guard: hasNext() on an untested iterator (0x1800d3423).
        if (it.isNull()) return;

        RenderState& rs = RenderState::instance();
        rs.refreshCamera(env);                   // FUN_18015fab0 into acc 26 +0x10..+0x20
        const double* rp = rs.camera();
        const float pt = partialTicks(env, mc.get());
        double prel[3];
        for (int a = 0; a < 3; ++a) prel[a] = interp(env, player.get(), a, pt) - rp[a];
        // Unused reads (0x1800d3342, 0x1800d334c, 0x1800d3354, 0x1800d33ab):
        // Minecraft.gameSettings (acc 0 +0x50) -> guiScale (acc 22 +0x68); FUN_180139800
        // (height) and FUN_1801396b0 (width) -- > 0x19
        // mainWindow (acc 0 +0xb0) -> acc 71 +0x18 / +0x10, else displayHeight / displayWidth
        // (acc 0 +0x78 / +0x70); the GameSettings holder is freed; FUN_180139800 once more.
        {
            auto winRead = [&](int legacyOff, int windowOff) {
                if (g_api.version() > 0x19) {
                    JniRef win(env, env->GetObjectField(mc.get(), g_api.f(0, 0xb0)));
                    // RECON guard: GetIntField on an untested mainWindow (FUN_180139800).
                    if (!win.isNull()) env->GetIntField(win.get(), g_api.f(71, windowOff));
                } else {
                    env->GetIntField(mc.get(), g_api.f(0, legacyOff));
                }
            };
            {
                JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
                // RECON guard: GetIntField on an untested GameSettings (0x1800d3342).
                if (!gs.isNull()) env->GetIntField(gs.get(), g_api.f(22, 0x68));
                winRead(0x78, 0x18);   // FUN_180139800
                winRead(0x70, 0x10);   // FUN_1801396b0
            }
            winRead(0x78, 0x18);       // FUN_180139800
        }

#ifdef VAPE_TRACE
        int traceTags = 0;
        struct TagTrace { int& n; ~TagTrace() { static int t = 0; if (t < 400 && (t++ % 80) == 0) VTRACE("nametags frame: tags=%d", n); } } tagTrace{traceTags};
#endif
        while (env->CallBooleanMethod(it.get(), g_game.mHasNext)) {
            JniRef e(env, env->CallObjectMethod(it.get(), g_game.mNext));
            // No null test on the element: 0x1800d3492 only skips the NewGlobalRef. A null
            // element goes on as in the original: IsInstanceOf(null, EntityLivingBase) is true
            // (0x1800d34ec), so is every IsInstanceOf in FUN_1800cec40 (filter passes);
            // getFlag(5) is skipped for a null holder (0x1800d3583 -> 0x1800d35bf), so it counts
            // as visible; IsSameObject(null, player) (0x1800d35ca) skips it only when the player
            // is null too. Otherwise it reaches the body; see the guard in drawTag.
            jclass living = g_api.cls(0x48);   // EntityLivingBase
            if (!living || !env->IsInstanceOf(e.get(), living) || !passesFilter(env, e.get()))
                continue;
            const bool invisible = !e.isNull() &&   // 0x1800d3583 (the original's own test)
                env->CallBooleanMethod(e.get(), g_game.mGetFlag, 5) != JNI_FALSE;
            if ((invisible && !m_invisibles.bValue) || env->IsSameObject(e.get(), player.get()))
                continue;

            double rel[3];
            for (int a = 0; a < 3; ++a) rel[a] = interp(env, e.get(), a, pt) - rp[a];
            const double dx = rel[0] - prel[0], dy = rel[1] - prel[1], dz = rel[2] - prel[2];
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            // Per entity the timer is read again (0x1800d38a9..0x1800d391e; this value only feeds
            // the Overlay-mode record), then player.getDistanceToEntity(e) with the result
            // discarded, skipped for a null player (0x1800d3991 / 0x1800d39a7).
            const float ptRec = partialTicks(env, mc.get());
            if (!player.isNull())
                env->CallFloatMethod(player.get(), g_game.mGetDistanceToEntity, e.get());
            drawTag(env, mc.get(), player.get(), e.get(), rel, dist, ptRec, rp, nullptr);
#ifdef VAPE_TRACE
            ++traceTags;
            { static int ex = 0; if (env->ExceptionCheck() && ex < 3) { ++ex; traceJavaException(env, "nametags drawTag"); } }
#endif
            if (env->ExceptionCheck()) env->ExceptionClear();   // RECON guard: not in FUN_1800d2c50
        }
    }();
#ifdef VAPE_TRACE
    { static int ex = 0; if (env->ExceptionCheck() && ex < 3) { ++ex; traceJavaException(env, "nametags"); } }
#endif
    if (env->ExceptionCheck()) env->ExceptionClear();       // RECON guard
    m_dropped.clear();   // free the +0x290 list
    pruneRecords();
}

// The per-entity body shared by slot 7 (FUN_1800d2c50, < 0x23) and slot 19 (FUN_1800cf260,
// >= 0x23; `ms` is the event's MatrixStack read by slot 19, null from slot 7). Version tests are
// the ones in the original bodies; on < 0x23 the two are identical.
void Nametags::drawTag(JNIEnv* env, jobject /*mcCaller*/, jobject player, jobject e,
                       const double rel[3], double dist, float pt, const double rp[3],
                       jobject ms) {
    // Six settings are read once, before getMinecraft, and used from these copies for the
    // whole entity. Slot 7 (0x1800d39ac..0x1800d39ff): Display +0x264, the Graphical option's
    // index, Absorbtion, Equipment, Distance, Health. Slot 19 (0x1800cfec3..0x1800cff03):
    // Equipment, Absorbtion, Display, Graphical, Distance, then Health at 0x1800cff31, after
    // the packedLight read. Overlay mode, Auto scale and Size are read where they are used.
    const bool graphical = m_display.selected == kOptGraphical;   // iVar28 == *DAT_1802e83e8
    const bool setAbsorbtion = m_absorbtion.bValue;
    const bool setEquipment = m_equipment.bValue;
    const bool setDistance = m_distance.bValue;
    const bool setHealth = m_health.bValue;
    // Minecraft is fetched again per entity (0x1800d3a2e; slot 19 0x1800cff68) and that object
    // feeds the font and both lightmap calls.
    JniRef mcRef(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    jobject mc = mcRef.get();
    const bool modern = g_api.version() >= 0x23;
    JniRef font(env, env->GetObjectField(mc, g_api.f(0, 0x68)));   // FUN_180139610

    // Text (UTF-16 buffer at uStack_5ea+2, 0x200 bytes). The display name is fetched into its
    // own buffer first (0x1800d3aee) and appended after the distance prefix (0x1800d3c70).
    // RECON guard: a null entity (slot 7 only; see the loop) gets a null display-name holder
    // from FUN_18013d740 (0x1800d3aee), and FUN_18016a170 (0x1800d3b05) then calls
    // CallObjectMethodV (0x18016a1a8) and GetStringLength (0x18016a1ba) on it with no test --
    // the original faults here. Before this point it has made the same calls as the recon:
    // timer, player.getDistanceToEntity(null) (a Java NPE, left pending; cleared by the
    // loop's ExceptionClear), getMinecraft and the font field.
    if (!e) return;
    const std::wstring name = displayName(env, e);
    std::wstring text;
    if (setDistance) {
        // A null player skips the call and uses 0.0 (0x1800d3b7b, [rsp+0x64] = 0 at 0x1800d33d6).
        const float d = player ? env->CallFloatMethod(player, g_game.mGetDistanceToEntity, e) : 0.f;
        text += L"\u00A7a[\u00A7f";
        text += std::to_wstring(static_cast<int>(std::floor(d)));   // FUN_1800da5e0
        text += L"\u00A7a] \u00A7r";
    }
    text += name;

    // IsInstanceOf(EntityPlayer) is evaluated before getFlag(5) (0x1800d3ca6 / 0x1800d3ce4).
    const bool isPlayer = g_api.cls(0x50) && env->IsInstanceOf(e, g_api.cls(0x50));
    const bool invisible = env->CallBooleanMethod(e, g_game.mGetFlag, 5) != JNI_FALSE;
    jint colour = 0xffffff;
    if (invisible) colour = 0xfffa;
    if (isPlayer && isFriend(env, e)) colour = static_cast<jint>(0xff00ff00);

    const float health = env->CallFloatMethod(e, g_game.mGetHealth);
    const float maxHealth = env->CallFloatMethod(e, g_api.m(3, 0x58));
    const double pct = static_cast<double>(health * 0.5f) /
                       static_cast<double>(maxHealth * 0.5f) * 100.0;
    if (setHealth && !graphical) {
        // DAT_1801da908 / 90c / 910 / 914
        const wchar_t* code = pct > 75.0 ? L"2" : pct > 50.0 ? L"e" : pct > 25.0 ? L"6" : L"4";
        text += L" \u00A7";
        text += code;
        text += halfHearts(health);
        if (setAbsorbtion) {
            const float abs = env->CallFloatMethod(e, g_api.m(3, 0x50));
            if (abs > 0.f) { text += L" \u00A76"; text += halfHearts(abs); }
        }
    }

    if (m_overlayMode.bValue) {   // slot 7 only: slot 19 returned already
        upsertRecord(env, player, e, text, pt, rp);
        return;
    }

    // ---- GL draw ----
    JniRef jstr(env, env->NewString(reinterpret_cast<const jchar*>(text.c_str()),
                                    static_cast<jsize>(text.size())));   // FUN_1800da1a0
    // RECON guard: the width call (FUN_180103d90 at 0x1800d4103) is made on an untested font.
    // A null jstr is not tested here; the >= 0x23 path tests it only before the text draw.
    if (font.isNull()) return;
    const int halfW = env->CallIntMethod(font.get(), g_api.m(32, 0x18), jstr.get()) / 2;
    float f = static_cast<float>(dist) / 5.0f;
    f = (2.0f > f) ? 2.0f : f;                      // maxss xmm6(2.0), f (0x1800d4130)
    if (!m_autoScale.bValue) f = (3.5f < f) ? 3.5f : f;   // minss xmm0(3.5), f (0x1800d416b)
    const float scale = (static_cast<float>(m_size.iValue) / 100.0f) * f * 0.016666668f;
    const double x1 = static_cast<double>(-2 - halfW), x2 = static_cast<double>(halfW + 2);

    // The whole raw-GL setup is gated `version < 0x23` in both bodies (FUN_1800d2c50 after the
    // scale computation; FUN_1800cf260 line ~861 / 0x1800d1xxx). On >= 0x23 none of it runs:
    // no lightmap toggle, no camera push, no glPushMatrix / transform, no state calls.
    if (!modern) {
        lightmap(env, mc, false);                          // FUN_1800ee360
        // FUN_180160010 is called here, but it only acts on > 0x22, so it is a no-op inside
        // this < 0x23 block (likewise its pop FUN_180160270 at the end).
        RenderState::instance().pushCameraRotation(env);
        glPushMatrix();
        itemLighting(env, 0x18);                           // FUN_18015ee00
        glTranslated(rel[0], rel[1] + entityHeight(env, e) + 0.5, rel[2]);
        glNormal3f(0.f, 1.f, 0.f);
        float viewY = 0.f, viewX = 0.f;
        viewAngles(env, mc, viewY, viewX);                 // FUN_1801604e0 / FUN_1801603b0
        glRotatef(-viewY, 0.f, 1.f, 0.f);
        glRotatef(viewX, 1.f, 0.f, 0.f);
        glScalef(-scale, -scale, scale);
        gsm(env, 0x30);                                    // FUN_1800ef3f0
        gsmDepthMask(env, false);                          // FUN_1800ef440(0)
        gsm(env, 0x40);                                    // FUN_1800ef4e0
        gsm(env, 0x48);                                    // FUN_1800ef530
        gsm(env, 0x30);                                    // FUN_1800ef3f0
    }
    // Graphical health bars (not version-gated): on >= 0x23 they are drawn with raw GL and
    // no transform, as in the original.

    if (setHealth && graphical) {
        // One bar per health point: green (0, .9, 0) up to the current health, red after.
        // getMaxHealth is called again for the step (0x1800d42ea), then for the loop test.
        const double step = (x2 - x1) / env->CallFloatMethod(e, g_api.m(3, 0x58));
        double cur = x1;
        for (float i = 0.f; i < env->CallFloatMethod(e, g_api.m(3, 0x58)); i += 1.f) {
            const double prev = cur;
            cur += step;
            // comiss i, health; jbe -> green: unordered (NaN) also takes green (0x1800d4354).
            if (!(i > env->CallFloatMethod(e, g_game.mGetHealth)))
                rect(prev, -11.0, cur, -9.0, 0.0, 0.9, 0.0, 1.0);
            else
                rect(prev, -11.0, cur, -9.0, 1.0, 0.0, 0.0, 1.0);
        }
        // Heart separators every two points.
        cur = x1;
        for (int i = 0; static_cast<float>(i) < env->CallFloatMethod(e, g_api.m(3, 0x58)) * 0.5f;
             ++i) {
            if (i > 0) rect(cur, -11.0, cur + 0.5, -9.0, 0.0, 0.0, 0.0, 0.3);
            cur += step + step;
        }
        if (setAbsorbtion && env->CallFloatMethod(e, g_api.m(3, 0x50)) > 0.f) {
            const float abs = env->CallFloatMethod(e, g_api.m(3, 0x50));
            if (g_maxAbsorption < abs) g_maxAbsorption = abs;
            const double astep = (x2 - x1) / g_maxAbsorption;
            cur = x1;
            for (int i = 0; static_cast<float>(i) < env->CallFloatMethod(e, g_api.m(3, 0x50)); ++i) {
                rect(cur, -11.0, cur + astep, -9.0, 1.0, 0.84, 0.0, 1.0);
                cur += astep;
            }
            cur = x1;
            for (int i = 0; static_cast<float>(i) < g_maxAbsorption * 0.5f; ++i) {
                if (i > 0) rect(cur, -11.0, cur + 0.5, -9.0, 0.0, 0.0, 0.0, 0.3);
                cur += astep + astep;
            }
        }
    }

    if (g_api.version() >= 0x1a) glTranslated(static_cast<double>(-halfW), -7.0, 0.0);
    if (!modern) {
        // Background: red channel 0.45 while sneaking (acc 2 +0x138), else 0.1.
        const bool sneaking = env->CallBooleanMethod(e, g_api.m(2, 0x138)) != JNI_FALSE;
        rect(x1, -9.0, x2, 2.0, sneaking ? 0.45 : 0.1, 0.1, 0.1, 0.7);
        gsm(env, 0x58);
        drawString(env, font.get(), jstr.get(), -halfW, -7, colour);   // FUN_180103bd0
    }
    if (g_api.version() >= 0x1a) glTranslated(static_cast<double>(halfW), 7.0, 0.0);
    if (!modern) {
        gsm(env, 0x70);
        gsm(env, 0x28);
        gsmColor(env, 1.f, 1.f, 1.f, 1.f);
        itemLighting(env, 0x10);
        if (setEquipment) drawEquipment(env, mc, e, font.get());
        // LAB_1800d5ea4
        gsm(env, 0x68);
        gsmDepthMask(env, true);
        gsm(env, 0x28);
        gsm(env, 0x70);
        gsmColor(env, 1.f, 1.f, 1.f, 1.f);
        itemLighting(env, 0x10);
        glPopMatrix();
        // FUN_180160270 pops only on > 0x22: nothing here.
        lightmap(env, mc, true);
        return;
    }

    // ---- >= 0x23 (LAB_1800d22ec). No legacy push is outstanding here (see above). ----
    // The event's packedLight (acc 98 +0x28) is read before drawTag (0x1800cff2a) and not used.
    // RECON guard: the MatrixStack wrapper [rbp-0x40] is used untested (0x1800d22f2..).
    if (!ms) return;
    glPushMatrix();
    {
        JniRef mat(env, pushTagMatrix(env, mc, ms, e, -0.01, scale));
        // AbstractGui.fill(matrix, x1, -9, x2, 2, 0x70101010) (acc 103 +0x10, FUN_1800ed120)
        if (jclass gui = g_api.accClass(103))
            env->CallStaticVoidMethod(gui, g_api.m(103, 0x10), mat.get(), static_cast<jint>(x1),
                                      -9, static_cast<jint>(x2), 2,
                                      static_cast<jint>(0x70101010));
        env->CallVoidMethod(ms, g_api.m(96, 0x28));   // pop
    }
    glPopMatrix();
    glPushMatrix();
    {
        JniRef mat(env, pushTagMatrix(env, mc, ms, e, 0.0, scale));
        gsm(env, 0x40);   // FUN_1800ef4e0 disableDepth
        // The text draw is skipped for a null jstr (0x1800d24ce -> 0x1800d267e); the depth
        // enable, pop and glPopMatrix still run.
        if (!jstr.isNull()) {
            // new StringTextComponent(text) (acc 102); IRenderTypeBuffer.getImpl (acc 99 +0x10)
            // over Tessellator.getInstance().getBuffer() (acc 104 +0x10 / +0x18).
            JniRef comp(env, g_api.accClass(102)
                                 ? env->NewObject(g_api.accClass(102), g_api.m(102, 0x10), jstr.get())
                                 : nullptr);
            JniRef tess(env, g_api.accClass(104)
                                 ? env->CallStaticObjectMethod(g_api.accClass(104), g_api.m(104, 0x10))
                                 : nullptr);
            JniRef buf(env, tess.isNull() ? nullptr
                                          : env->CallObjectMethod(tess.get(), g_api.m(104, 0x18)));
            JniRef impl(env, g_api.accClass(99) ? env->CallStaticObjectMethod(
                                                      g_api.accClass(99), g_api.m(99, 0x10), buf.get())
                                                : nullptr);
            // FUN_180103dc0: FontRenderer acc 32 +0x28 (text, x, y, colour, dropShadow,
            // matrix, buffer, seeThrough, background, light) = (comp, -halfW, -7, 0xffffffff,
            // false, mat, impl, true, 0, 0xf000f0). x is (float)-halfW widened to double
            // (cvtdq2ps 0x1800d25e7, cvtss2sd 0x180103dfa).
            if (jmethodID draw = g_api.m(32, 0x28))
                env->CallIntMethod(font.get(), draw, comp.get(),
                                   static_cast<double>(static_cast<float>(-halfW)), -7.0,
                                   static_cast<jint>(0xffffffff), JNI_FALSE, mat.get(), impl.get(),
                                   JNI_TRUE, 0, static_cast<jint>(0xf000f0));
            if (!impl.isNull()) env->CallVoidMethod(impl.get(), g_api.m(105, 0x10));   // finish
        }
        gsm(env, 0x68);   // FUN_1800ef490 enableDepth
        env->CallVoidMethod(ms, g_api.m(96, 0x28));
    }
    glPopMatrix();
}

// Equipment block of FUN_1800d2c50 (0x1800d4823..0x1800d5ea4), < 0x23 only. Two passes
// over the same items at scale 1.1, x starting at -5: 10 left per armour piece present, +5
// before the held item, +5 after it, then +15 per armour piece walking the list backwards.
//   pass 1: the item icon of a FRESH ItemStack(stack.getItem()) (no count / damage / glint)
//           through FUN_1800eebd0 at y -26.
//   pass 2: the real stack's overlay (count / damage bar, FUN_1800eec60), then its
//           enchantment labels.
void Nametags::drawEquipment(JNIEnv* env, jobject mc, jobject e, jobject /*font*/) {
    glPushMatrix();
    jclass playerCls = g_api.cls(0x50);
    if (playerCls && env->IsInstanceOf(e, playerCls)) {
        // Per item the original re-reads getTextureManager, the font and the RenderItem from
        // the pass's Minecraft (FUN_180139c70 / FUN_180139610 / FUN_180139b50 at 0x1800d4bd9 /
        // bf3 / c0d, 0x1800d4d16.., 0x1800d511a.., 0x1800d577a..).
        struct Renderers { JniRef tm, font, ri; };
        auto renderers = [&](jobject pmc) {
            Renderers r;
            r.tm = JniRef(env, env->CallObjectMethod(pmc, g_api.m(0, 0xf8)));   // getTextureManager
            r.font = JniRef(env, env->GetObjectField(pmc, g_api.f(0, 0x68)));
            r.ri = JniRef(env, renderItemObj(env, pmc));
            return r;
        };
        glPushMatrix();
        if (g_api.version() > 0xd) {
            // FUN_1800eed10: RenderItem.zLevel (acc 58 +0x10); the RenderItem is read only here
            // (0x1800d48f8).
            JniRef ri(env, renderItemObj(env, mc));
            const float z = ri.isNull() ? 0.f : env->GetFloatField(ri.get(), g_api.f(58, 0x10));
            glTranslatef(0.f, 0.f, z != 0.f ? -110.f - (z + 20.f) : -110.f);
        }
        const double up = 1.1, down = 0.9090909090909091;   // literals

        // ---- pass 1 ----
        // getMinecraft (0x1800d4969) precedes the pass's glPushMatrix / glScaled (0x1800d49b7..).
        JniRef mc1(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
        glPushMatrix();
        glScaled(up, up, up);
        int x = -5;
        // The inventory is read twice: a null test (0x1800d49e8), then the list (0x1800d4a79).
        JniRef invChk(env, env->GetObjectField(e, g_api.f(4, 0x10)));   // FUN_180140a70
        if (!invChk.isNull()) {
            JniRef inv(env, env->GetObjectField(e, g_api.f(4, 0x10)));
            std::vector<JniRef> armour = armourList(env, inv.get());
            for (const JniRef& a : armour) if (!a.isNull()) x -= 10;
            gsm(env, 0x30);                                       // FUN_1800ef3f0
            JniRef held(env, env->CallObjectMethod(e, g_api.m(4, 0x58)));   // FUN_180140b10
            if (!held.isNull()) {
                x += 5;
                JniRef itemChk(env, itemOf(env, held.get()));    // null test, 0x1800d4b63
                if (!itemChk.isNull()) {
                    JniRef item(env, itemOf(env, held.get()));   // again, 0x1800d4ba5
                    JniRef st(env, newStack(env, item.get()));
                    Renderers r = renderers(mc1.get());
                    renderItemIntoGui(env, r.ri.get(), r.font.get(), r.tm.get(), st.get(), x, -26);
                    glEnable(GL_ALPHA_TEST);
                }
            }
            x += 5;
            for (size_t i = armour.size(); i-- > 0;) {
                if (armour[i].isNull()) continue;
                x += 15;
                glColor4f(1.f, 0.f, 0.f, 1.f);
                JniRef item(env, itemOf(env, armour[i].get()));
                JniRef st(env, newStack(env, item.get()));
                Renderers r = renderers(mc1.get());
                renderItemIntoGui(env, r.ri.get(), r.font.get(), r.tm.get(), st.get(), x, -26);
                glEnable(GL_ALPHA_TEST);
            }
            glScaled(down, down, down);
            glPopMatrix();
        }
        glPopMatrix();   // the zLevel translate

        // ---- pass 2 ----
        // getMinecraft (0x1800d4eec) precedes the pass's glPushMatrix / glScaled (0x1800d4f47..).
        JniRef mc2(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
        glPushMatrix();
        glScaled(up, up, up);
        x = -5;
        JniRef inv2Chk(env, env->GetObjectField(e, g_api.f(4, 0x10)));   // 0x1800d4f70
        if (!inv2Chk.isNull()) {
            JniRef inv2(env, env->GetObjectField(e, g_api.f(4, 0x10)));  // 0x1800d4fea
            std::vector<JniRef> armour = armourList(env, inv2.get());
            for (const JniRef& a : armour) if (!a.isNull()) x -= 10;
            gsm(env, 0x30);
            JniRef held(env, env->CallObjectMethod(e, g_api.m(4, 0x58)));
            if (!held.isNull()) {
                x += 5;
                JniRef item(env, itemOf(env, held.get()));
                if (!item.isNull()) {
                    Renderers r = renderers(mc2.get());
                    renderItemOverlays(env, r.ri.get(), r.font.get(), r.tm.get(), held.get(), x);
                    drawEnchantLabels(env, nullptr, held.get(), x);
                    glEnable(GL_ALPHA_TEST);
                }
            }
            x += 5;
            for (size_t i = armour.size(); i-- > 0;) {
                if (armour[i].isNull()) continue;
                x += 15;
                Renderers r = renderers(mc2.get());
                renderItemOverlays(env, r.ri.get(), r.font.get(), r.tm.get(), armour[i].get(), x);
                drawEnchantLabels(env, nullptr, armour[i].get(), x);
                glEnable(GL_ALPHA_TEST);
            }
            glScaled(down, down, down);
            glPopMatrix();
        }
    }
    glPopMatrix();
}

// Enchantment labels of one stack (pass 2): getEnchantmentTagList (acc 7 +0x38); for each
// tag, "id" and "lvl" shorts; when the enchantment exists and its id is in s_enchantIds,
// label = lower-cased first letter of its translated name + the level ("99+" from 100), at
// (x, y) with y from -28 in steps of 6 (one step per drawn label).
void Nametags::drawEnchantLabels(JNIEnv* env, jobject font, jobject stack, int x) {
    JniRef nbt(env, env->CallObjectMethod(stack, g_api.m(7, 0x38)));
    if (nbt.isNull()) return;
    // The tag count is re-read for every loop test (FUN_180157f30 at 0x1800d524d / 0x1800d5697).
    int y = -0x1c;
    std::vector<jobject> table;
    if (g_api.version() < 0x11) table = enchantTable(env);
    for (int i = 0; i < tagCount(env, nbt.get()); ++i) {
        const short id = tagShort(env, nbt.get(), i, "id");     // DAT_1801da8d8
        const short lvl = tagShort(env, nbt.get(), i, "lvl");   // DAT_1801da8dc
        JniRef ench(env, enchantmentById(env, id, table));
        if (ench.isNull()) continue;
        for (int want : s_enchantIds) {
            if (id != want) continue;
            std::string label(1, static_cast<char>(
                std::tolower(static_cast<unsigned char>(enchantInitial(env, ench.get(), lvl)))));
            label += lvl < 100 ? std::to_string(lvl) : std::string("99+");   // DAT_1801da8e0
            drawEnchantLabel(env, label, x, y);
            y += 6;
            break;
        }
    }
    for (jobject g : table) if (g) env->DeleteGlobalRef(g);
}

// slot 20 -- FUN_1800ce390. Only while the entry count +0x2a8 is non-zero:
//   first call: DAT_1802d6f95 = 0 and the gdi32 SwapBuffers detour (FUN_1801035c0 ->
//     FUN_18016df30, shared with the in-game GUI; recon: Hooks / InGameGui) is installed.
//   later, no ImGui context (DAT_1802d7328 == 0): the count is reset.
//   otherwise each 0x390-byte entry at +0x2b0 is projected to the screen (FUN_180166430),
//     the copies sorted by distance (FUN_1800d7580), and each drawn into the ImGui
//     foreground list by FUN_180167020(entry, screenHeight / 1080, Auto scale, Equipment,
//     Health, Absorbtion); the count is reset afterwards.
// NOTHING in the binary writes +0x2a8 except these resets (checked over every
// `[reg + 0x2a8]` store in .text: the others belong to other objects or stack frames), and
// slot 7 records Overlay-mode tags into +0x278 for the exe (message 1001), not here. The
// body is therefore unreachable and the ImGui draw is not rebuilt; m_overlayCount stays 0.
void Nametags::onRenderOverlay2D(JNIEnv*) {
    if (m_overlayCount == 0) return;
#ifdef VAPE_HAVE_IMGUI
    // Unreachable in the original build (see above); kept as the count reset only.
#endif
    m_overlayCount = 0;
}

} // namespace payload
