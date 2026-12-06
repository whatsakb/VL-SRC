// The overlay's text renderer. The binary statically links FreeType 2.9.0 and freetype-gl
// (texture-atlas / texture-font); this file is a literal port of the parts it uses, built on
// the same FreeType release (third_party/freetype).
//
// FUN_14002cd90 init (atlas + coordinate size)      FUN_1402abf90 texture_atlas_new
// FUN_14002bf70 per-size font cache                 FUN_1402abc90 texture_atlas_get_region
// FUN_14002ce10 text width                          FUN_1402ac0a0 texture_atlas_set_region
// FUN_14002ceb0 / FUN_14002c7d0 draw                FUN_1402abb60 texture_font_new_from_memory
// FUN_14002d010 shadow + text                       FUN_1402aaee0 texture_font_init
//                                                   FUN_1402ab0a0 texture_font_load_face
//                                                   FUN_1402ab270 texture_font_load_glyph
//                                                   FUN_1402aae90 texture_font_get_glyph
#include "OverlayFont.h"
#include "../gui/Textures.h"
#include <windows.h>
#include <GL/gl.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <cstdlib>
#include <cstring>
#include <climits>
#include <map>
#include <vector>

namespace {

// ---------------------------------------------------------------------------------------
// texture_atlas_t (FUN_1402abf90): nodes (skyline, ivec3 x/y/z=width) +0x00, width +0x08,
// height +0x10, depth +0x18, used +0x20, id +0x28, data +0x30.
// ---------------------------------------------------------------------------------------
struct Node { int x, y, z; };
struct Atlas {
    std::vector<Node> nodes;
    size_t width = 0, height = 0, depth = 0;
    size_t used = 0;
    unsigned id = 0;
    unsigned char* data = nullptr;
};

// FUN_1402abf90(width, height, depth): one node {1, 1, width - 2}, zeroed data.
Atlas* atlasNew(size_t width, size_t height, size_t depth) {
    Atlas* a = new Atlas();
    a->width = width;
    a->height = height;
    a->depth = depth;
    a->nodes.push_back(Node{ 1, 1, (int)width - 2 });
    a->data = (unsigned char*)calloc(width * height * depth, 1);
    return a;
}

// FUN_1402abc90 -> texture_atlas_fit (inlined there): the y at which a w x h region fits
// starting at node `index`, or -1.
int atlasFit(Atlas* a, size_t index, size_t width, size_t height) {
    const Node& n = a->nodes[index];
    int x = n.x, y = n.y;
    int widthLeft = (int)width;
    size_t i = index;
    if ((size_t)(x + (long long)width) > a->width - 1) return -1;
    while (widthLeft > 0) {
        const Node& m = a->nodes[i];
        if (m.y > y) y = m.y;
        if ((size_t)(y + (long long)height) > a->height - 1) return -1;
        widthLeft -= m.z;
        ++i;
    }
    return y;
}

struct Region { int x, y, width, height; };

// FUN_1402abc90 texture_atlas_get_region: best-height (then narrowest node) skyline fit; the
// new node is inserted at the best index, nodes it overlaps are shrunk or removed, equal-
// height neighbours are merged.
Region atlasGetRegion(Atlas* a, size_t width, size_t height) {
    Region region = { 0, 0, (int)width, (int)height };
    size_t bestHeight = 0xffffffffu, bestWidth = 0xffffffffu;
    int bestIndex = -1;
    for (size_t i = 0; i < a->nodes.size(); ++i) {
        const int y = atlasFit(a, i, width, height);
        if (y >= 0) {
            const Node& n = a->nodes[i];
            const size_t yh = (size_t)(y + (long long)height);
            if (yh < bestHeight || (yh == bestHeight && n.z > 0 && (size_t)n.z < bestWidth)) {
                bestHeight = yh;
                bestIndex = (int)i;
                bestWidth = (size_t)n.z;
                region.x = n.x;
                region.y = y;
            }
        }
    }
    if (bestIndex == -1) return Region{ -1, -1, 0, 0 };

    a->nodes.insert(a->nodes.begin() + bestIndex, Node{ region.x, region.y + (int)height, (int)width });
    for (size_t i = (size_t)bestIndex + 1; i < a->nodes.size();) {
        Node& n = a->nodes[i];
        const Node& prev = a->nodes[(size_t)bestIndex];
        if (n.x >= prev.x + prev.z) break;
        const int shrink = prev.x + prev.z - n.x;
        n.x += shrink;
        n.z -= shrink;
        if (n.z > 0) break;
        a->nodes.erase(a->nodes.begin() + i);
    }
    for (size_t i = 0; i + 1 < a->nodes.size(); ++i) {
        if (a->nodes[i].y == a->nodes[i + 1].y) {
            a->nodes[i].z += a->nodes[i + 1].z;
            a->nodes.erase(a->nodes.begin() + i + 1);
            --i;
        }
    }
    a->used += width * height;
    return region;
}

// FUN_1402ac0a0 texture_atlas_set_region: copy `height` rows of width*depth bytes.
void atlasSetRegion(Atlas* a, size_t x, size_t y, size_t width, size_t height,
                    const unsigned char* src, size_t stride) {
    const size_t depth = a->depth;
    for (size_t i = 0; i < height; ++i) {
        memcpy(a->data + ((y + i) * a->width + x) * depth, src, width * depth);
        src += stride;
    }
}

// ---------------------------------------------------------------------------------------
// texture_glyph_t (FUN_1402abc10 alloc, 0x48 bytes): codepoint +0, width +8, height +0x10,
// offset_x +0x18, offset_y +0x1c, advance_x +0x20, advance_y +0x24, s0..t1 +0x28..+0x34,
// kerning vector +0x38, rendermode +0x40, outline_thickness +0x44.
// ---------------------------------------------------------------------------------------
struct Glyph {
    unsigned codepoint = 0xffffffffu;
    size_t width = 0, height = 0;
    int offset_x = 0, offset_y = 0;
    float advance_x = 0.0f, advance_y = 0.0f;
    float s0 = 0, t0 = 0, s1 = 0, t1 = 0;
    int rendermode = 0;
    float outline_thickness = 0.0f;
};

// texture_font_t (FUN_1402aaee0 defaults): hinting +0x2c = 1, rendermode +0x30 = 0 (normal),
// filtering +0x38 = 1, lcd_weights +0x3c = {0x10, 0x40, 0x70, 0x40, 0x10}, kerning +0x44 = 1,
// padding +0x60 = 0; location +0x10 = 1 (memory), memory base +0x18, size +0x20.
struct Font {
    std::vector<Glyph*> glyphs;
    Atlas* atlas = nullptr;
    const void* memBase = nullptr;
    size_t memSize = 0;
    float size = 0.0f;
    int hinting = 1;
    int rendermode = 0;
    float outline_thickness = 0.0f;
    int filtering = 1;
    unsigned char lcd_weights[5] = { 0x10, 0x40, 0x70, 0x40, 0x10 };
    int kerning = 1;
    int padding = 0;
};

// FUN_1402ab0a0 texture_font_load_face: FT_Init_FreeType, FT_New_Memory_Face(base, size, 0),
// FT_Select_Charmap(FT_ENCODING_UNICODE 'unic'), FT_Set_Char_Size(face, (int)(size * 64), 0,
// 72 * 64, 72), FT_Set_Transform(face, {xx 0x400, xy 0, yx 0, yy 0x10000}, NULL) -- freetype-gl's
// HRES = 64 horizontal resolution with the 1/64 matrix.
bool loadFace(Font* f, float size, FT_Library* lib, FT_Face* face) {
    FT_Matrix matrix = { (FT_Fixed)0x400, 0, 0, (FT_Fixed)0x10000 };
    if (FT_Init_FreeType(lib)) return false;
    if (FT_New_Memory_Face(*lib, (const FT_Byte*)f->memBase, (FT_Long)f->memSize, 0, face)) {
        FT_Done_FreeType(*lib);
        return false;
    }
    if (FT_Select_Charmap(*face, FT_ENCODING_UNICODE) ||
        FT_Set_Char_Size(*face, (FT_F26Dot6)(int)(size * 64.0f), 0, 72 * 64, 72)) {
        FT_Done_Face(*face);
        FT_Done_FreeType(*lib);
        return false;
    }
    FT_Set_Transform(*face, &matrix, nullptr);
    return true;
}

// FUN_1402aae00 texture_font_find_glyph: codepoint match (-1 = the null glyph).
Glyph* findGlyph(Font* f, unsigned cp) {
    for (Glyph* g : f->glyphs)
        if (g->codepoint == cp) return g;
    return nullptr;
}

const unsigned char kNullGlyphData[16] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
                                           0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };   // DAT_1404b8490

// FUN_1402ab270 texture_font_load_glyph. `nullCp` = freetype-gl's NULL codepoint string.
bool loadGlyph(Font* f, bool nullCp, unsigned cp) {
    FT_Library lib;
    FT_Face face;
    if (!loadFace(f, f->size, &lib, &face)) return false;
    if (findGlyph(f, nullCp ? 0xffffffffu : cp)) {
        FT_Done_Face(face);
        FT_Done_FreeType(lib);
        return true;
    }
    if (nullCp) {
        // The null glyph: a 5x5 region, 4x4 of 0xff at its corner, texcoords on the centre
        // texel (x + 2 .. x + 3).
        Region r = atlasGetRegion(f->atlas, 5, 5);
        Glyph* g = new Glyph();
        if (r.x < 0) {
            delete g;
            FT_Done_Face(face);
            FT_Done_FreeType(lib);
            return false;
        }
        atlasSetRegion(f->atlas, (size_t)r.x, (size_t)r.y, 4, 4, kNullGlyphData, 0);
        g->codepoint = 0xffffffffu;
        g->s0 = (float)(r.x + 2) / (float)f->atlas->width;
        g->t0 = (float)(r.y + 2) / (float)f->atlas->height;
        g->s1 = (float)(r.x + 3) / (float)f->atlas->width;
        g->t1 = (float)(r.y + 3) / (float)f->atlas->height;
        f->glyphs.push_back(g);
        FT_Done_Face(face);
        FT_Done_FreeType(lib);
        return true;
    }

    const FT_UInt index = FT_Get_Char_Index(face, cp);
    // (rendermode & ~4) == 0 (normal / SDF): FT_LOAD_RENDER | FT_LOAD_NO_HINTING |
    // FT_LOAD_NO_AUTOHINT (0x8006), with hinting FT_LOAD_RENDER | FT_LOAD_FORCE_AUTOHINT (0x24).
    // Depth 1, so no LCD filter / FT_LOAD_TARGET_LCD.
    FT_Int32 flags = (f->rendermode & ~4) == 0 ? 0x8006 : 0x800a;
    if (f->hinting) flags = (f->rendermode & ~4) == 0 ? 0x24 : 0x28;
    if (FT_Load_Glyph(face, index, flags)) {
        FT_Done_Face(face);
        FT_Done_FreeType(lib);
        return false;
    }
    // Normal render mode: the slot's bitmap (the outline/stroker path is not used).
    FT_GlyphSlot slot = face->glyph;
    const FT_Bitmap bm = slot->bitmap;
    const int top = slot->bitmap_top;
    const int left = slot->bitmap_left;

    // padding 0: one blank column right and one blank row below (pad 1), no left/top pad.
    const int padTop = f->padding + (f->rendermode == 4 ? 1 : 0);   // 0
    const int padRight = f->padding ? f->padding + 1 : 1;            // 1
    const size_t srcW = bm.width / f->atlas->depth;
    const size_t tgtW = (size_t)padTop + srcW + (size_t)padRight;
    const size_t tgtH = (size_t)padTop + bm.rows + (size_t)padRight;
    Region r = atlasGetRegion(f->atlas, tgtW, tgtH);
    if (r.x < 0) {
        FT_Done_Face(face);
        FT_Done_FreeType(lib);
        return false;
    }
    unsigned char* buffer = (unsigned char*)calloc(f->atlas->depth * tgtW * tgtH, 1);
    unsigned char* dst = buffer + ((size_t)padTop * tgtW + (size_t)padTop) * f->atlas->depth;
    const unsigned char* src = bm.buffer;
    for (unsigned i = 0; i < bm.rows; ++i) {
        memcpy(dst, src, bm.width);
        src += bm.pitch;
        dst += tgtW * f->atlas->depth;
    }
    atlasSetRegion(f->atlas, (size_t)r.x, (size_t)r.y, tgtW, tgtH, buffer, tgtW * f->atlas->depth);
    free(buffer);

    Glyph* g = new Glyph();
    g->codepoint = cp;
    g->width = tgtW;
    g->height = tgtH;
    g->rendermode = f->rendermode;
    g->outline_thickness = f->outline_thickness;
    g->offset_x = left;
    g->offset_y = top;
    g->s0 = (float)r.x / (float)f->atlas->width;
    g->t0 = (float)r.y / (float)f->atlas->height;
    g->s1 = (float)(r.x + (long long)g->width) / (float)f->atlas->width;
    g->t1 = (float)(r.y + (long long)g->height) / (float)f->atlas->height;

    // Discard hinting to get the advance: FT_LOAD_RENDER | FT_LOAD_NO_HINTING (6), / 64.
    FT_Load_Glyph(face, index, 6);
    g->advance_x = (float)face->glyph->advance.x * 0.015625f;
    g->advance_y = (float)face->glyph->advance.y * 0.015625f;
    f->glyphs.push_back(g);
    // The kerning tables (FT_Get_Kerning over every glyph pair) are generated here too; the
    // draw path never reads them, so they are not reproduced.
    FT_Done_Face(face);
    FT_Done_FreeType(lib);
    return true;
}

// FUN_1402aae90 texture_font_get_glyph: find, else load and find.
Glyph* getGlyph(Font* f, unsigned cp) {
    if (Glyph* g = findGlyph(f, cp)) return g;
    if (loadGlyph(f, false, cp)) return findGlyph(f, cp);
    return nullptr;
}

// FUN_1402abb60 texture_font_new_from_memory + FUN_1402aaee0 init: load the face at size * 100
// for the metrics (not used by the overlay) and preload the null glyph.
Font* fontNewFromMemory(Atlas* atlas, float ptSize, const void* base, size_t size) {
    Font* f = new Font();
    f->atlas = atlas;
    f->size = ptSize;
    f->memBase = base;
    f->memSize = size;
    if (!findGlyph(f, 0xffffffffu)) loadGlyph(f, true, 0);
    return f;
}

// ---------------------------------------------------------------------------------------
// The per-size object of FUN_14002bf70 (0x1d4d0 bytes): font +0, advance table (float per
// char, +8), glyph pointer cache per char (+0x9c48), GL texture name (+0x1d4c8).
// ---------------------------------------------------------------------------------------
struct SizedFont {
    Font* font = nullptr;
    float advance[256] = {};
    Glyph* glyph[256] = {};
    GLuint tex = 0;
};

Atlas* g_atlas = nullptr;              // DAT_1404fcf30
int g_width = 0, g_height = 0;         // DAT_1404fcf3c / DAT_1404fcf38
std::map<int, SizedFont*> g_fonts;     // DAT_1404fd960

// FUN_14002bf70: per pixel size; new sizes load the embedded font (DAT_1404ce550, 0xa8e8 bytes =
// the recon's FONT_REGULAR resource, byte-identical), preload chars 0..126 into the shared atlas
// (recording each advance), then upload a snapshot of the whole atlas into a texture of their
// own (GL_ALPHA, GL_CLAMP, GL_LINEAR).
SizedFont* sizedFont(int size) {
    auto it = g_fonts.find(size);
    if (it != g_fonts.end()) return it->second;
    const void* data = nullptr;
    unsigned long dataSize = 0;
    loadRcData("FONT_REGULAR", &data, &dataSize);
    SizedFont* sf = new SizedFont();
    sf->font = fontNewFromMemory(g_atlas, (float)size, data, dataSize);
    g_fonts[size] = sf;
    for (char c = 0; c < 0x7f; ++c) {
        loadGlyph(sf->font, false, (unsigned)(unsigned char)c);
        Glyph* g = getGlyph(sf->font, (unsigned)(unsigned char)c);
        sf->advance[(unsigned char)c] = g ? g->advance_x : 0.0f;
    }
    glGenTextures(1, &sf->tex);
    glBindTexture(GL_TEXTURE_2D, sf->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, (GLsizei)g_atlas->width, (GLsizei)g_atlas->height, 0,
                 GL_ALPHA, GL_UNSIGNED_BYTE, g_atlas->data);
    glBindTexture(GL_TEXTURE_2D, sf->tex);
    return sf;
}

// GLEW pointers used by FUN_14002c7d0 (names from the GLEW init strings: DAT_1404fa280
// glBlendEquation, DAT_1404fa288 glBlendFuncSeparate, DAT_1404faa08 glBlendEquationSeparate).
typedef void (APIENTRY* PFN_BlendEquation)(GLenum);
typedef void (APIENTRY* PFN_BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
typedef void (APIENTRY* PFN_BlendEquationSeparate)(GLenum, GLenum);
PFN_BlendEquation         p_glBlendEquation = nullptr;
PFN_BlendFuncSeparate     p_glBlendFuncSeparate = nullptr;
PFN_BlendEquationSeparate p_glBlendEquationSeparate = nullptr;

// FUN_14002c7d0: draw `s` with the pen at `pen` (bottom-up overlay coordinates); advances it.
void renderText(SizedFont* sf, const char* s, const float color[4], float pen[2]) {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sf->tex);
    glLoadIdentity();
    glOrtho(0.0, (double)g_width, 0.0, (double)g_height, 0.0, 1.0);
    if (p_glBlendFuncSeparate) p_glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (p_glBlendEquation) p_glBlendEquation(0x104);   // as in the binary (not a valid enum: no effect)
    glEnable(GL_BLEND);
    if (p_glBlendEquationSeparate) p_glBlendEquationSeparate(0x8006 /*GL_FUNC_ADD*/, 0x8008 /*GL_MAX*/);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    float col[4] = { color[0], color[1], color[2], color[3] };
    const size_t n = strlen(s);
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        if ((unsigned char)c == 0xa7) {
            // UNSURE: FUN_14002c250(code, colour) sets the colour for a chat-style code; not
            // reconstructed. 'r' restores the passed colour.
            ++i;
            if (i < n && s[i] == 'r') { col[0] = color[0]; col[1] = color[1]; col[2] = color[2]; col[3] = color[3]; }
            continue;
        }
        if (!sf->glyph[(unsigned char)c]) sf->glyph[(unsigned char)c] = getGlyph(sf->font, (unsigned)(unsigned char)c);
        const Glyph* g = sf->glyph[(unsigned char)c];
        if (!g) continue;
        glColor4f(col[0], col[1], col[2], col[3]);
        const int x0 = (int)(pen[0] + (float)g->offset_x);
        const int y0 = (int)(pen[1] + (float)g->offset_y);
        const int w = (int)g->width;
        const int h = (int)g->height;
        glBegin(GL_TRIANGLES);
        glTexCoord2f(g->s0, g->t0); glVertex2i(x0, y0);
        glTexCoord2f(g->s0, g->t1); glVertex2i(x0, y0 - h);
        glTexCoord2f(g->s1, g->t1); glVertex2i(x0 + w, y0 - h);
        glTexCoord2f(g->s0, g->t0); glVertex2i(x0, y0);
        glTexCoord2f(g->s1, g->t1); glVertex2i(x0 + w, y0 - h);
        glTexCoord2f(g->s1, g->t0); glVertex2i(x0 + w, y0);
        glEnd();
        pen[0] += g->advance_x;
        pen[1] += g->advance_y;
    }
    // The binary then multiplies glOrtho(0, W, H, 0, 0, 1) onto the projection and pops it;
    // the pop restores the projection either way.
    if (p_glBlendEquation) p_glBlendEquation(0x8006 /*GL_FUNC_ADD*/);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);   // RECON: the binary leaves GL_PROJECTION current
}

} // namespace

namespace OverlayFont {

void init(int width, int height) {
    g_height = height;
    g_width = width;
    g_atlas = atlasNew(0x200, 0x200, 1);
    glGenTextures(1, &g_atlas->id);
    p_glBlendEquation = (PFN_BlendEquation)wglGetProcAddress("glBlendEquation");
    p_glBlendFuncSeparate = (PFN_BlendFuncSeparate)wglGetProcAddress("glBlendFuncSeparate");
    p_glBlendEquationSeparate = (PFN_BlendEquationSeparate)wglGetProcAddress("glBlendEquationSeparate");
}

void setSize(int width, int height) {
    g_width = width;
    g_height = height;
}

int textWidth(const char* s, int size) {
    if (!g_atlas) return 0;
    SizedFont* sf = sizedFont(size);
    float w = 0.0f;
    for (const char* p = s; *p; ++p) {
        if ((unsigned char)*p == 0xa7) {
            ++p;
            if (!*p) break;   // RECON: the binary would read past the terminator here
        } else {
            w += sf->advance[(unsigned char)*p];
        }
    }
    return (int)w;
}

// FUN_14002ceb0: colour from ARGB; pen (x, H - size - 30 - y) in the binary, whose
// coordinate height H is the viewport height = overlay height + 30 (FUN_140027120). The
// recon's viewport is the overlay itself, so H here is the overlay height and the 30 drops
// out: the baseline lands `size` px below y in both.
int drawText(const char* s, int x, int y, unsigned argb, int size) {
    if (!g_atlas) return 0;
    const float color[4] = { (float)((argb >> 16) & 0xff) / 255.0f, (float)((argb >> 8) & 0xff) / 255.0f,
                             (float)(argb & 0xff) / 255.0f, (float)((argb >> 24) & 0xff) / 255.0f };
    float pen[2] = { (float)x, (float)((g_height - size) - y) };
    SizedFont* sf = sizedFont(size);
    renderText(sf, s, color, pen);
    return (int)(pen[0] - (float)x);
}

int drawTextShadow(const char* s, int x, int y, unsigned argb, int size) {
    drawText(s, x + 1, y + 1, 0xcc000000u, size);
    return drawText(s, x, y, argb, size);
}

} // namespace OverlayFont
