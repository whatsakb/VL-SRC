#include "../core/Bridge.h"
#include "OverlayFeeds.h"
#include "../core/MainSession.h"
#include "../core/TestLoader.h"
#include "../core/ModuleManager.h"
#include "../core/GameFinder.h"
#include "../gui/GUI.h"
#include "../gui/imgui/imgui.h"
#include <windows.h>
#include <GL/gl.h>
#include <cstring>

namespace {

BoolSetting* boolNamed(Module* m, const char* name) {
    if (!m) return nullptr;
    for (auto& s : m->getSettings())
        if (s->name == name)
            if (auto* b = dynamic_cast<BoolSetting*>(s.get())) return b;
    return nullptr;
}

EnumSetting* enumNamed(Module* m, const char* name) {
    if (!m) return nullptr;
    for (auto& s : m->getSettings())
        if (s->name == name)
            if (auto* e = dynamic_cast<EnumSetting*>(s.get())) return e;
    return nullptr;
}

// FUN_1400227f0(enum, option): is that option selected?
bool optionSelected(EnumSetting* e, const char* option) {
    return e && e->value >= 0 && e->value < (int)e->options.size() && e->options[e->value] == option;
}

// The binary's overlay font (FUN_14002cd90 / FUN_14002bf70) is its own GL bitmap font; the
// overlay ImGui font stands in for it. FUN_14002ce10 = width, FUN_14002ceb0 = draw.
int textWidth(const char* s, int size) {
    return (int)ImGui::GetFont()->CalcTextSizeA((float)size, FLT_MAX, 0.0f, s).x;
}
void drawText(const char* s, int x, int y, unsigned argb, int size) {
    ImU32 col = IM_COL32((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, (argb >> 24) & 0xff);
    ImGui::GetForegroundDrawList()->AddText(ImGui::GetFont(), (float)size,
                                            ImVec2((float)x, (float)y), col, s);
}

// FUN_1400bb750: gluProject over the game's matrices, except the perspective divide uses
// -eye.z instead of clip.w. Returns false when that is 0 (the result is then left unset).
bool project(float x, float y, float z, const double* mv, const double* pr, const int* vp,
             double* wx, double* wy, double* wz) {
    float ex = (float)(mv[0] * x + mv[4] * y + mv[8]  * z + mv[12]);
    float ey = (float)(mv[1] * x + mv[5] * y + mv[9]  * z + mv[13]);
    float ez = (float)(mv[2] * x + mv[6] * y + mv[10] * z + mv[14]);
    float ew = (float)(mv[3] * x + mv[7] * y + mv[11] * z + mv[15]);
    float w = -ez;
    if (w == 0.0f) return false;
    float inv = 1.0f / w;
    *wx = ((double)((float)(pr[0] * ex + pr[4] * ey + pr[8]  * ez + pr[12] * ew) * inv) * 0.5 + 0.5)
          * (double)vp[2] + (double)vp[0];
    *wy = ((double)((float)(pr[1] * ex + pr[5] * ey + pr[9]  * ez + pr[13] * ew) * inv) * 0.5 + 0.5)
          * (double)vp[3] + (double)vp[1];
    *wz = ((double)((float)(pr[2] * ex + pr[6] * ey + pr[10] * ez + pr[14] * ew) * inv) + 1.0) * 0.5;
    return true;
}

std::vector<std::unique_ptr<OverlayFeed>> g_feeds;   // DAT_1404fd948
TextGuiFeed* g_textGui = nullptr;                    // DAT_1404fcef0

} // namespace

// =======================================================================================
// Search
// =======================================================================================
SearchFeed::SearchFeed() {
    m_module = ModuleManager::get().getModuleByName("Search");
}

// FUN_14016baa0
bool SearchFeed::isActive() {
    BoolSetting* om = boolNamed(m_module, "Overlay mode");     // module +0x4f8
    return m_module && m_module->isEnabled() && om && om->value;
}

// FUN_14016b500: count, then 5 ints per block {x, y, behind, distance, 0xBBGGRR}.
void SearchFeed::fetch(Connection* c) {
    c->accept();
    c->sendInt(1000);
    const int* d = c->recvInts();
    m_entries.clear();
    if (!d) return;
    const int n = d[0];
    for (int i = 1; i < n * 5; i += 5) {
        Entry e;
        e.x      = d[i];
        e.y      = height - d[i + 1];
        e.behind = d[i + 2];
        e.dist   = d[i + 3];
        e.packed = (unsigned)d[i + 4];
        e.r = (float)(e.packed & 0xff) / 255.0f;
        e.g = (float)((int)e.packed >> 8 & 0xff) / 255.0f;
        e.b = (float)((int)e.packed >> 16 & 0xff) / 255.0f;
        if (m_entries.size() < 9999) m_entries.push_back(e);
    }
}

// FUN_14016b730: an X per block, black 4 px under a coloured 2 px one. Size 12, shrinking by
// distance/10 past 10 blocks, never under 3.
bool SearchFeed::draw(Connection* c) {
    BoolSetting* om = boolNamed(m_module, "Overlay mode");
    if (!om || !om->value) m_entries.clear();
    if (!m_module || !m_module->isEnabled()) return false;
    fetch(c);
    for (const Entry& e : m_entries) {
        if (e.behind >= 1) continue;
        int s = 12;
        if (e.dist > 10) s = 12 - e.dist / 10;
        if (s < 3) s = 3;
        glDisable(GL_TEXTURE_2D);
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 0) { glColor3f(0, 0, 0); glLineWidth(4.0f); }
            else           { glColor3f(e.r, e.g, e.b); glLineWidth(2.0f); }
            glBegin(GL_LINES);
            glVertex2d(e.x - s, e.y - s); glVertex2d(e.x + s, e.y + s);
            glEnd();
            glBegin(GL_LINES);
            glVertex2d(e.x + s, e.y - s); glVertex2d(e.x - s, e.y + s);
            glEnd();
        }
    }
    return true;
}

// =======================================================================================
// Nametags
// =======================================================================================
NametagsFeed::NametagsFeed() {
    m_module = ModuleManager::get().getModuleByName("Nametags");
}

// FUN_1400bc630
bool NametagsFeed::isActive() {
    BoolSetting* om = boolNamed(m_module, "Overlay mode");     // module +0x4f8
    return m_module && m_module->isEnabled() && om && om->value;
}

// FUN_1400bc150: the game answers 1002 with the address of its matrix block (one int).
void NametagsFeed::fetchMatrices(Connection* c) {
    if (!c) return;
    c->accept();
    c->sendInt(1002);
    const int* d = c->recvInts();
    m_matrixAddr   = d ? d[0] : 0;
    m_haveMatrices = true;
}

// FUN_1400bbe80: first int is the total int count; per entity: id, x*1000, y*1000, z*1000,
// distance, name length, then one int per name character. The id is not kept.
void NametagsFeed::fetch(Connection* c) {
    m_entries.clear();
    if (!isActive()) return;
    c->accept();
    c->sendInt(1001);
    const int* d = c->recvInts();
    if (!d) return;
    const int total = d[0];
    int i = 1;
    while (i < total) {
        Entry e = {};
        e.x    = (double)d[i + 1] / 1000.0;
        e.y    = (double)d[i + 2] / 1000.0;
        e.z    = (double)d[i + 3] / 1000.0;
        e.dist = (double)d[i + 4];
        int len = d[i + 5];
        i += 6;
        for (int k = 0; k < len; ++k) e.name[k] = (char)d[i++];
        e.name[len] = 0;
        if (m_entries.size() < 999) m_entries.push_back(e);
    }
}

// FUN_1400bc200
bool NametagsFeed::draw(Connection* c) {
    if (!m_haveMatrices) fetchMatrices(c);
    fetch(c);
    for (const Entry& e : m_entries) {
        // modelview (16 doubles), projection (16 doubles), viewport (4 ints) = 0x110 bytes
        unsigned char buf[0x110] = {};
        if (!m_haveMatrices) return false;
        SIZE_T got = 0;
        ReadProcessMemory(GameFinder::get().getProcess(),            // FUN_1400ab730
                          (LPCVOID)(intptr_t)m_matrixAddr, buf, sizeof(buf), &got);
        { static int t = 0; if (t < 400 && (t++ % 80) == 0)
            TestLoader::log("nametags feed: entries=%zu matrixAddr=0x%08x rpm=%zu err=%lu", m_entries.size(),
                            (unsigned)m_matrixAddr, (size_t)got, got ? 0ul : GetLastError()); }
        const double* mv = reinterpret_cast<const double*>(buf);
        const double* pr = reinterpret_cast<const double*>(buf + 0x80);
        const int*    vp = reinterpret_cast<const int*>(buf + 0x100);
        double wx = 0, wy = 0, wz = 0;
        project((float)e.x, (float)e.y, (float)e.z, mv, pr, vp, &wx, &wy, &wz);
        const double y = (double)height - wy;

        // 12 - dist/10 past 10 blocks, then clamped *up* to 12: always 12 in practice.
        int size = 12;
        if (e.dist > 10.0) size = (int)(12.0 - e.dist / 10.0);
        if (size < 12) size = 12;

        const int w  = textWidth(e.name, size);
        const int x0 = (int)(wx - (double)(w / 2));
        glDisable(GL_TEXTURE_2D);
        glColor4d(0, 0, 0, 0.4);
        glBegin(GL_QUADS);
        glVertex2d(x0 - 2, y);
        glVertex2d(x0 + 4 + w, y);
        glVertex2d(x0 + 4 + w, y + (size + 4));
        glVertex2d(x0 - 2, y + (size + 4));
        glEnd();
        drawText(e.name, x0, (int)y, 0xffffffff, size);
    }
    return true;
}

// =======================================================================================
// Text GUI
// =======================================================================================
// FUN_140152d10: the "Text GUI" toggle (GUI feature +0x508).
bool TextGuiFeed::isActive() { return GUI::get().m_textGui; }

// FUN_140152500: "External" draws locally (FUN_140152560 = GUI::renderHUD, run from
// GUI::renderOverlay); "Internal" hands the list to the game instead.
bool TextGuiFeed::draw(Connection* c) {
    const bool external = GUI::get().m_textGuiMode == 0;
    if (!external) sendInternal(c);
    return external;
}

// FUN_140152be0: only while dirty (set at construction). Position = feed +0x18/+0x1c.
void TextGuiFeed::sendInternal(Connection* c) {
    if (!dirty) return;
    c->sendInt(1003);
    c->sendInt(x);
    c->sendInt(y);
    if (c->recvInt() == 1) {
        // the whole registry vector FUN_14000ac10(main): the features (Home .. Search Blocks)
        // first, then the modules -- count and entries alike
        auto& feats = ModuleManager::get().getFeatures();
        auto& mods  = ModuleManager::get().getModules();
        c->sendInt((int)(feats.size() + mods.size()));
        for (auto* list : { &feats, &mods }) {
            for (auto& m : *list) {
                c->sendInt(m->getId());           // +0x08
                c->sendInt((int)m->regColor);     // +0x0c: text colour (registrar FUN_1400b9780;
                                                  // UNSURE for the features: recon default)
                c->sendString(m->getName());      // +0x16
            }
        }
    }
    dirty = false;
}

// =======================================================================================
// ESP 2D boxes
// =======================================================================================
// FUN_140027bf0: FUN_1400b9890(mm, 0xf)
EspBoxFeed::EspBoxFeed() {
    for (auto& m : ModuleManager::get().getModules())
        if (m->getId() == 0xf) { m_module = m.get(); break; }
}

// FUN_140028050: enabled and Mode (+0x4f8) == "2D External" (+0x500).
bool EspBoxFeed::isActive() {
    return m_module && m_module->isEnabled() && optionSelected(enumNamed(m_module, "Mode"), "2D External");
}

// FUN_140027c60: count, then 7 ints per box {x1, y1, x2, y2, r, g, b}.
bool EspBoxFeed::draw(Connection* c) {
    c->accept();
    c->sendInt(1004);
    const int* d = c->recvInts();
    m_boxes.clear();
    if (d) {
        const int n = d[0];
        for (int i = 1; i < n * 7; i += 7) {
            Box b;
            b.x1 = (double)d[i];
            b.y1 = (double)(height - d[i + 1]);
            b.x2 = (double)d[i + 2];
            b.y2 = (double)(height - d[i + 3]);
            b.r = d[i + 4]; b.g = d[i + 5]; b.b = d[i + 6];
            if (m_boxes.size() < 999) m_boxes.push_back(b);
        }
    }
    { static int t = 0; if (t < 400 && (t++ % 80) == 0) TestLoader::log("esp feed: boxes=%zu", m_boxes.size()); }
    for (const Box& b : m_boxes) {
        glColor3d(b.r / 255.0, b.g / 255.0, b.b / 255.0);
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glLineWidth(1.5f);
        glEnable(GL_LINE_SMOOTH);
        glBegin(GL_LINE_LOOP);
        glVertex2d(b.x1, b.y2);
        glVertex2d(b.x2, b.y2);
        glVertex2d(b.x2, b.y1);
        glVertex2d(b.x1, b.y1);
        glEnd();
        glDisable(GL_LINE_SMOOTH);
        glEnable(GL_TEXTURE_2D);
    }
    glColor3d(1.0, 1.0, 1.0);
    m_boxes.clear();
    return true;
}

// =======================================================================================
namespace OverlayFeeds {

void init() {
    g_feeds.clear();
    g_feeds.push_back(std::make_unique<SearchFeed>());
    g_feeds.push_back(std::make_unique<NametagsFeed>());
    auto tg = std::make_unique<TextGuiFeed>();
    g_textGui = tg.get();
    g_feeds.push_back(std::move(tg));
    g_feeds.push_back(std::make_unique<EspBoxFeed>());
}

// The loop of FUN_140026fe0: every feed's vtable+8 is called (no early exit).
bool anyActive() {
    bool any = false;
    for (auto& f : g_feeds) if (f->isActive()) any = true;
    return any;
}

void setHeight(int h) {
    for (auto& f : g_feeds) f->height = h;
}

TextGuiFeed* textGui() { return g_textGui; }

// The per-frame part of FUN_140027430. The binary's overlay sets glOrtho(0, W, H, 0) with a
// 30 px translate on a viewport 30 px taller than the window (FUN_140027120); that maps 1:1
// onto overlay pixels from the top-left, which is what is set up here.
bool frame(int overlayW, int overlayH) {
    Connection* c = Bridge::overlay();
    if (!c || g_feeds.empty()) return false;
    // Counterpart of the original's overlay thread FUN_140027430, which first waits for the
    // main object's connected flag (main+0x30, FUN_140026f40) and then accepts the overlay
    // connection. RECON: here the check runs per frame on the render thread and returns
    // instead of waiting (without a payload the accept would hang the render thread).
    if (!MainSession::established()) return false;
    // FUN_140027430: FUN_14017e3a0(DAT_1404fced8) -- accept the overlay connection once,
    // before any feed runs (Connection::accept is a no-op once connected). Without it the
    // Text GUI's 1003 (FUN_140152be0 has no accept of its own) went to an unconnected
    // socket whenever no Search / Nametags / ESP feed had accepted first. (Fixed 2026-12-05.)
    c->accept();
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, overlayW, overlayH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    { static int t = 0; if (t < 400 && (t++ % 120) == 0) {
        int act = 0; for (auto& f : g_feeds) act += f->isActive() ? 1 : 0;
        TestLoader::log("overlay frame %dx%d active feeds=%d", overlayW, overlayH, act); } }
    bool drew = false;
    for (auto& f : g_feeds)
        if (f->isActive() && f->draw(c) && !drew) drew = true;

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    return drew;
}

} // namespace OverlayFeeds
