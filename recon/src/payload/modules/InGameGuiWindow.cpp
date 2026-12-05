// Feature -8's windows and settings-API traffic -- see InGameGuiWindow.h. §35.
//
// Windows drawn by FUN_18016eea0 each frame while the GUI is open:
//   FUN_18016f100 x3  "Combat" (cat 0, x 400) / "Render" (cat 1, x 575) / "Utility" (cat 2,
//                     x 750): one button per module, "+"/"-" expander, the module's settings
//   "Side"            the open whitelist's editor (DAT_1802e1c50, the setting's vtable[1])
//   FUN_18016f630     "Macros"        (x 150, y 10)
//   FUN_1801702f0     "Search Blocks" (x 150, y 100)
//   FUN_180170a80     "Friends"       (x 150, y 200)
//   FUN_1801711d0     "Vape Lite"     (x 10,  y 10): GuiSettings (-4) settings, Sync Settings
// Window positions are SetNextWindowPos(..., ImGuiCond_FirstUseEver) (NextWindowData +0x1a00
// = 4); the saved layout (bridge 110 / settings-API 20) overrides them.
//
// Setting widgets (per vtable; slot 0 draw -> returns "changed", slot 2 sync, slot 3 commit):
//   Bool      0x1801d73a8  draw FUN_18000f7f0  sync FUN_18000f900 (4)  commit FUN_18000fb40 (6)
//   Int       0x1801d9b80  draw FUN_180163910  sync FUN_180163ac0 (5)  commit FUN_180163db0 (7)
//   Range     0x1801de948  draw FUN_180164740  sync FUN_1801648c0      commit FUN_180164910
//   Range half 0x1801de968 draw (none)         sync / commit as Int; setter FUN_180164960
//   Enum      0x1801db7f8  draw FUN_1800f0cf0  sync FUN_1800f0ef0 (23) commit FUN_1800f11d0 (24)
//   Colour    0x1801d9f48  draw FUN_180163f60  sync FUN_180164070 (26) commit FUN_180164350 (27)
//   Whitelist 0x1801dba30  draw FUN_1800ff3c0  side FUN_1800ff610  sync FUN_1800ffca0 (21)
//                          commit FUN_1800fff00 (22)
// The draw loops call commit(env, conn) whenever draw returns true.
//
// The original's custom widgets (FUN_180119a60 sized slider whose label is not drawn,
// FUN_18011a510 two-handle range slider, FUN_18011a070 HSV strip, FUN_180119680 collapsing
// header with a separate ID, FUN_180116fa0 button with a separate ID) and the list child
// (FUN_180110640 / FUN_1801106c0) are translated against ImGui's internal API (see the
// widget section). With ImGui older than 1.91 they fall back to stock widgets.
#include "InGameGuiWindow.h"
#include "InGameGui.h"
#include "Search.h"
#include "../Api.h"
#include "../Bridge.h"
#include "../Helpers.h"
#include "../ImGuiHost.h"
#include "../PayloadModule.h"
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <string>
#include <vector>

#ifdef VAPE_HAVE_IMGUI
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif
#include <imgui.h>
#include <imgui_internal.h>
#endif
#include <cmath>

namespace payload {

namespace {

// ---------------------------------------------------------------------------------------
// MD5 (FUN_18016cee0 update / FUN_18016cfb0 final, digest printed "%02x"). The GUI names new
// macros and search blocks with md5(decimal time(nullptr)).
struct Md5 {
    uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
    static uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t K[64] = {
            0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
            0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
            0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
            0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
            0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
            0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
            0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
            0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
        static const int R[64] = {7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
                                   5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
                                   4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
                                   6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
        uint32_t w[16];
        for (int i = 0; i < 16; ++i)
            w[i] = p[i * 4] | (p[i * 4 + 1] << 8) | (p[i * 4 + 2] << 16) | (uint32_t(p[i * 4 + 3]) << 24);
        uint32_t A = a, B = b, C = c, D = d;
        for (int i = 0; i < 64; ++i) {
            uint32_t f; int g;
            if (i < 16)      { f = (B & C) | (~B & D); g = i; }
            else if (i < 32) { f = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = B ^ C ^ D;          g = (3 * i + 5) % 16; }
            else             { f = C ^ (B | ~D);       g = (7 * i) % 16; }
            const uint32_t t = D; D = C; C = B;
            B = B + rotl(A + f + K[i] + w[g], R[i]); A = t;
        }
        a += A; b += B; c += C; d += D;
    }
};

std::string md5Hex(const std::string& s) {
    Md5 m;
    std::vector<uint8_t> buf(s.begin(), s.end());
    const uint64_t bits = uint64_t(s.size()) * 8;
    buf.push_back(0x80);
    while (buf.size() % 64 != 56) buf.push_back(0);
    for (int i = 0; i < 8; ++i) buf.push_back(static_cast<uint8_t>(bits >> (8 * i)));
    for (size_t i = 0; i < buf.size(); i += 64) m.block(&buf[i]);
    char out[33];
    const uint32_t v[4] = {m.a, m.b, m.c, m.d};
    for (int i = 0; i < 16; ++i)
        std::snprintf(out + i * 2, 3, "%02x", (v[i / 4] >> (8 * (i % 4))) & 0xff);
    return std::string(out, 32);
}

std::string timeId() {   // md5(std::to_string((int)_time64(nullptr)))
    return md5Hex(std::to_string(static_cast<int>(std::time(nullptr))));
}

PayloadModule* moduleById(int id) {
    for (PayloadModule* m : g_modules) if (m->id() == id) return m;
    return nullptr;
}

Connection* out() { return g_outbound; }

// ---------------------------------------------------------------------------------------
// Settings: sync (vtable slot 2) and commit (slot 3). `mod` is the owning module's id (the
// setting's +0x210, written by FUN_180017590).

void syncInt(Setting* s, int mod, Connection& c) {          // FUN_180163ac0
    c.sendInt(5); c.sendInt(mod); c.sendInt(s->idx);
    s->name = c.recvLine();
    s->key = c.recvLine();
    s->minV = c.recvInt();                                   // +0x228
    s->maxV = c.recvInt();                                   // +0x22c
    s->floatFlag = c.recvInt() != 0;                         // +0x230
    s->setIntValue(c.recvInt());                             // vtable +0x28
}

void syncSetting(Setting* s, int mod, Connection& c) {
    switch (s->type) {
    case Setting::Bool:                                      // FUN_18000f900
        c.sendInt(4); c.sendInt(mod); c.sendInt(s->idx);
        s->name = c.recvLine();
        s->key = c.recvLine();
        s->bValue = c.recvInt() != 0;                        // +0x240
        break;
    case Setting::Int:
        syncInt(s, mod, c);
        break;
    case Setting::Range:                                     // FUN_1801648c0: both halves
        if (s->rangeLo) syncInt(s->rangeLo, mod, c);
        if (s->rangeHi) syncInt(s->rangeHi, mod, c);
        break;
    case Setting::Enum: {                                    // FUN_1800f0ef0
        c.sendInt(23); c.sendInt(mod); c.sendInt(s->idx);
        s->name = c.recvLine();
        s->key = c.recvLine();
        s->selected = c.recvInt();                           // +0x264
        const int n = c.recvInt();                           // +0x260
        s->options.clear();
        for (int i = 0; i < n; ++i) s->options.push_back(c.recvLine());   // +0x258
        break;
    }
    case Setting::Color:                                     // FUN_180164070
        c.sendInt(26); c.sendInt(mod); c.sendInt(s->idx);
        s->name = c.recvLine();
        s->key = c.recvLine();
        // (float)((double)int / 100.0): cvtdq2pd / divsd / cvtpd2ps (0x180164204,
        // 0x180164244, 0x180164294).
        s->h = static_cast<float>(c.recvInt() / 100.0);      // +0x22c
        s->s = static_cast<float>(c.recvInt() / 100.0);      // +0x230
        s->v = static_cast<float>(c.recvInt() / 100.0);      // +0x234
        break;
    case Setting::Whitelist:                                 // FUN_1800ffca0
        c.sendInt(21); c.sendInt(mod); c.sendInt(s->idx);
        s->name = c.recvLine();
        // ...then it formats its widget IDs: "input%s", "add%s", "%s filter", "Use %s",
        // "Use%s%i" (idx), "Configure %s", "Configure%s%i" (built on use here).
        break;
    default:
        break;   // Type4: no payload setting carries this tag after the ESP fix
    }
}

void commitInt(const Setting* s, int mod, Connection& c) {   // FUN_180163db0
    c.sendInt(7); c.sendInt(mod); c.sendInt(s->idx); c.sendInt(s->iValue);
}

void commitSetting(const Setting* s, int mod) {
    Connection* cp = out();
    if (!cp) return;
    Connection& c = *cp;
    switch (s->type) {
    case Setting::Bool:                                      // FUN_18000fb40
        c.sendInt(6); c.sendInt(mod); c.sendInt(s->idx); c.sendInt(s->bValue ? 1 : 0);
        break;
    case Setting::Int:
        commitInt(s, mod, c);
        break;
    case Setting::Range:                                     // FUN_180164910
        if (s->rangeLo) commitInt(s->rangeLo, mod, c);
        if (s->rangeHi) commitInt(s->rangeHi, mod, c);
        break;
    case Setting::Enum:                                      // FUN_1800f11d0
        c.sendInt(24); c.sendInt(mod); c.sendInt(s->idx); c.sendInt(s->selected);
        break;
    case Setting::Color:                                     // FUN_180164350
        c.sendInt(27); c.sendInt(mod); c.sendInt(s->idx);
        c.sendInt(static_cast<int>(s->h * 100.0f));
        c.sendInt(static_cast<int>(s->s * 100.0f));
        c.sendInt(static_cast<int>(s->v * 100.0f));
        break;
    case Setting::Whitelist:                                 // FUN_1800fff00
        c.sendInt(22); c.sendInt(mod); c.sendInt(s->idx); c.sendInt(s->wlEnabled ? 1 : 0);
        c.sendInt(static_cast<int>(s->items.size()));
        for (const std::string& it : s->items) c.sendLine(it);
        break;
    default:
        break;
    }
}

// FUN_180027850(module, env, conn).
void syncModule(PayloadModule* m, Connection& c) {
    c.sendInt(2); c.sendInt(m->id());
    m->setName(c.recvLine());                                // +0x00a
    c.sendInt(3); c.sendInt(m->id());
    m->setDescription(c.recvLine());                         // +0x10a
    // +0x260 holds every setting in registration order, and FUN_180017590 appends a
    // Range's two halves right after it, so each half syncs twice (once through the Range,
    // once on its own). The recon's list holds the Range only; replay the second pass.
    for (Setting* s : m->settings()) {
        syncSetting(s, m->id(), c);
        if (s->type == Setting::Range) {
            if (s->rangeLo) syncInt(s->rangeLo, m->id(), c);
            if (s->rangeHi) syncInt(s->rangeHi, m->id(), c);
        }
    }
    c.sendInt(25); c.sendInt(m->id());
    m->setCategory(c.recvInt());                             // +0x214
}

// FUN_18016e0e0: per macro "8", id -> key name, then three widget IDs.
void syncMacros(Connection& c) {
    for (Macro& m : g_macros) {
        c.sendInt(8); c.sendLine(m.id);
        m.keyName = c.recvLine();                            // +0x000
        m.delayId = c.recvLine();                            // +0x100
        m.dcId = c.recvLine();                               // +0x200
        m.dcDelayId = c.recvLine();                          // +0x300
    }
}

// FUN_18016e350: per block "12", id -> name, block id, hue, sat, value (x100); r/g/b are
// recomputed (FUN_1800f0a90 HSV -> RGB, then (int)(c * 255.0f)).
// FUN_1800f0a90(&r, &g, &b, &h, &s, &v): h in DEGREES. chroma = v * s;
// hp = (float)fmod((double)h / 60.0, 6.0); x = (float)((1 - |fmod((double)hp, 2.0) - 1|) *
// (double)chroma); sector k when k <= hp < k + 1 (outside [0, 6): all three 0); then each
// component += v - chroma (0x1800f0a9f..0x1800f0c25).
void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    const float chroma = v * s;
    const float hp = static_cast<float>(std::fmod(double(h) / 60.0, 6.0));
    const float x = static_cast<float>((1.0 - std::fabs(std::fmod(double(hp), 2.0) - 1.0)) *
                                       double(chroma));
    const float m = v - chroma;
    r = 0.f; g = 0.f; b = 0.f;
    if (0.0f <= hp && hp < 1.0f)      { r = chroma; g = x; }
    else if (1.0f <= hp && hp < 2.0f) { r = x; g = chroma; }
    else if (2.0f <= hp && hp < 3.0f) { g = chroma; b = x; }
    else if (3.0f <= hp && hp < 4.0f) { g = x; b = chroma; }
    else if (4.0f <= hp && hp < 5.0f) { r = x; b = chroma; }
    else if (5.0f <= hp && hp < 6.0f) { r = chroma; b = x; }
    r = m + r; g = m + g; b = m + b;
}

void syncSearchBlocks(Connection& c) {
    for (SearchBlock& b : g_searchBlocks) {
        c.sendInt(12); c.sendLine(b.id);
        b.name = c.recvLine();                               // +0x004
        b.blockId = c.recvInt();                             // +0x000
        // (float)((double)int / 100.0): 0x18016e49b, 0x18016e4e4, 0x18016e518.
        b.h = static_cast<float>(c.recvInt() / 100.0);       // +0x11c
        b.s = static_cast<float>(c.recvInt() / 100.0);       // +0x120
        b.v = static_cast<float>(c.recvInt() / 100.0);       // +0x124
        float r, g, bl;
        hsvToRgb(b.h, b.s, b.v, r, g, bl);
        b.r = static_cast<int>(r * 255.0f);                  // +0x110
        b.g = static_cast<int>(g * 255.0f);                  // +0x114
        b.b = static_cast<int>(bl * 255.0f);                 // +0x118
    }
}

void sendMacroUpdate(const Macro& m) {   // FUN_18016d3b0: 11, id, delay, dc, dc delay
    if (Connection* c = out()) {
        c->sendInt(11); c->sendLine(m.id); c->sendInt(m.delay);
        c->sendInt(m.doubleClick ? 1 : 0); c->sendInt(m.dcDelay);
    }
}

void clearSearchCache() {   // Search (DAT_1802e1c58) +0x278 list emptied
    if (Search* s = dynamic_cast<Search*>(moduleById(8))) s->clearFound();
}

} // namespace

void guiSendToggle(int id, int on) {    // FUN_18016d240
    if (Connection* c = out()) { c->sendInt(1); c->sendInt(id); c->sendInt(on); }
}

std::string guiInitialSync(Connection& c) {   // FUN_18016e640
    for (PayloadModule* m : g_modules) syncModule(m, c);
    syncMacros(c);
    syncSearchBlocks(c);
    c.sendInt(20);
    const int len = c.recvInt();
    if (len == 0) return {};
    // One recv(len) (no loop on a short read), NUL-terminated; " " means "no layout".
    const std::string blob = c.recvRaw(len);
    if (blob == " ") return {};
    return blob;
}

// ---------------------------------------------------------------------------------------
// FUN_18016dc50 -- LWJGL event queues -> GUI input. Keyboard = accessor 39 (+0x18 next,
// +0x28 getEventKey, +0x20 getEventKeyState, +0x30 getEventCharacter); Mouse = accessor 36
// (+0x20 next, +0x28 getEventButton, +0x30 getEventButtonState).
void guiFeedLwjglInput(JNIEnv* env) {
    if (!g_guiOpen) return;
    jclass kb = g_api.accClass(39);
    jclass ms = g_api.accClass(36);
    // RECON guard (kb / ms): the original calls the static methods on the class unchecked.
    if (kb) {
        while (env->CallStaticBooleanMethod(kb, g_api.m(39, 0x18))) {
            const int key = env->CallStaticIntMethod(kb, g_api.m(39, 0x28));
            const bool down = env->CallStaticBooleanMethod(kb, g_api.m(39, 0x20)) != JNI_FALSE;
            if (down) {
                if (key == 1) { guiSendToggle(-8, 0); return; }   // ESC
                const jchar ch = env->CallStaticCharMethod(kb, g_api.m(39, 0x30));
                // (signed char)ch > 0 -> io.InputCharacters (16 max)
                if (static_cast<signed char>(ch) > 0) guiCharEvent(static_cast<unsigned short>(static_cast<signed char>(ch)));
            }
            guiKeyEvent(key, down);   // io.KeysDown[key]; Ctrl/Shift/Alt from 0x1d|0x9d,
                                      // 0x2a|0x36, 0xb8|0x38
        }
    }
    if (ms) {
        while (env->CallStaticBooleanMethod(ms, g_api.m(36, 0x20))) {
            const int b = env->CallStaticIntMethod(ms, g_api.m(36, 0x28));
            const bool down = env->CallStaticBooleanMethod(ms, g_api.m(36, 0x30)) != JNI_FALSE;
            if (static_cast<unsigned>(b) < 3) guiMouseButton(b, down);
        }
    }
    // (no exception check here: the original never calls ExceptionCheck/Clear on this path)
}

#ifndef VAPE_HAVE_IMGUI

void drawGuiWindows() {}

#else

namespace {

// --- small helpers ------------------------------------------------------------------------
// ImGui 1.92 made PushFont take a size; push each font at the size it was added with.
void pushFont(ImFont* f) {
#if IMGUI_VERSION_NUM >= 19200
    ImGui::PushFont(f, f ? f->LegacySize : 0.0f);
#else
    ImGui::PushFont(f);
#endif
}

std::string withId(const std::string& label, const std::string& id) { return label + "###" + id; }

// ---------------------------------------------------------------------------------------
// The original's custom widgets, written against Dear ImGui's internal API (1.91+, compile-
// tested on 1.93). The bundled library is ~1.60/1.61; the internals they call map as:
//   FUN_1801077e0 ImHash (window->GetID; KeepAliveID inline)      FUN_180108a60 ItemSize
//   FUN_180109050 ItemAdd          FUN_1801092e0 ItemHoverable (SetHoveredID inlined after)
//   FUN_180109400 FocusableItemRegister -> modern ImGuiItemFlags_Inputable + NavActivateId
//   FUN_180108900 SetActiveID      FUN_180115790 FocusWindow     FUN_1801094f0 CalcItemSize
//   FUN_1801168d0 ButtonBehavior   FUN_180118a70 TreeNodeBehavior FUN_180117b20 CloseButton
//   FUN_18010f040 RenderFrame      FUN_18010f880 RenderNavHighlight
//   FUN_18010eb00 RenderTextClipped FUN_18010e960 RenderText     FUN_180107760 ImFormatString
//   FUN_180124cd0 SliderBehavior (1.6x: draws frame + grab)      FUN_1801172f0 slider ratio
//   FUN_18011e4e0 / FUN_180120dc0 InputTextEx (InputScalarAsWidgetReplacement, "%f",
//                 flags 0x11 CharsDecimal|AutoSelectAll) -> modern TempInputScalar (whose
//                 float flags are library-level: CharsScientific)
//   FUN_180119910 DataTypeApplyOpFromText                         FUN_1801301c0 RoundScalar
//   FUN_18012f170 ImDrawList::AddRectFilled    FUN_180107c20 ColorConvertFloat4ToU32
//   FUN_1801103b0 BeginChildEx     FUN_1801106c0 EndChild        FUN_180107f30 ImGuiTextFilter::Draw
// Every caller passes power 1.0, so the non-linear (power != 1) branches of the original
// slider maths are dead code and are not reproduced. Older ImGui builds fall back to stock
// widgets (VAPE_GUI_LITERAL off).
#if IMGUI_VERSION_NUM >= 19100
#define VAPE_GUI_LITERAL 1
#endif

#ifdef VAPE_GUI_LITERAL
void navCursor(const ImRect& bb, ImGuiID id) {
#if IMGUI_VERSION_NUM >= 19140
    ImGui::RenderNavCursor(bb, id);
#else
    ImGui::RenderNavHighlight(bb, id);
#endif
}

// FUN_1801301c0 RoundScalar(value, decimal_precision).
float roundScalar(float value, int precision) {
    static const float kMinSteps[10] = {1.0f, 0.1f, 0.01f, 0.001f, 0.0001f, 0.00001f,
                                        0.000001f, 0.0000001f, 0.00000001f, 0.000000001f};
    const float step = precision < 10 ? kMinSteps[precision] : std::pow(10.0f, float(-precision));
    const bool negative = value < 0.0f;
    value = std::fabs(value);
    const float rem = std::fmod(value, step);
    value = step * 0.5f < rem ? value + (step - rem) : value - rem;
    return negative ? -value : value;
}

// FUN_1801172f0 with power 1.0: clamped linear ratio.
float ratioFromValue(float v, float mn, float mx) {
    if (mn == mx) return 0.0f;
    const float c = mn < mx ? ImClamp(v, mn, mx) : ImClamp(v, mx, mn);
    return (c - mn) / (mx - mn);
}

// FUN_180116fa0(label, str_id, &size): ButtonEx with the ID taken from `str_id` and the
// label drawn with "##" hiding. Sizes: 28x18 "Add", 15x15 list "X", 15x20 "+"/"-",
// 0x0 "Configure ...".
bool idButton(const char* label, const std::string& strId, float w, float h) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const ImVec2 labelSize = ImGui::CalcTextSize(label, nullptr, true);
    const ImVec2 pos = window->DC.CursorPos;
    const ImVec2 size = ImGui::CalcItemSize(ImVec2(w, h), labelSize.x + style.FramePadding.x * 2.0f,
                                            labelSize.y + style.FramePadding.y * 2.0f);
    const ImRect bb(pos, pos + size);
    ImGui::ItemSize(size, style.FramePadding.y);
    if (!ImGui::ItemAdd(bb, id)) return false;
    bool hovered = false, held = false;
    // The original passes ImGuiButtonFlags_Repeat when the ButtonRepeat item flag is set;
    // modern ButtonBehavior reads that item flag itself.
    const bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held, ImGuiButtonFlags_None);
    const ImU32 col = ImGui::GetColorU32((held && hovered) ? ImGuiCol_ButtonActive
                                         : hovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button);
    navCursor(bb, id);
    ImGui::RenderFrame(bb.Min, bb.Max, col, true, style.FrameRounding);
    ImGui::RenderTextClipped(bb.Min + style.FramePadding, bb.Max - style.FramePadding, label,
                             nullptr, &labelSize, style.ButtonTextAlign, &bb);
    return pressed;
}

// FUN_180119a60(fmt, str_id, &size, &v, min, max, fmt, 1.0): SliderFloat with an empty label
// (nothing drawn beside it), an explicit frame size, and the ID from `str_id`.
// Ctrl+click or tab focus turns it into a "%f" text field; the original's (older ImGui)
// InputTextEx FUN_18011e4e0 makes the ItemSize itself (FUN_180108a60, FUN_18011e4e0.c:223), so
// the row stays reserved. 1.93's TempInputText restores the cursor, hence the explicit ItemSize
// below. It returns true only on the frame the field closes.
bool sizedSlider(const std::string& strId, const ImVec2& size, float* v, float mn, float mx,
                 const char* format) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const ImRect frame(window->DC.CursorPos, window->DC.CursorPos + size);
    if (!ImGui::ItemAdd(frame, id, &frame, ImGuiItemFlags_Inputable)) {
        ImGui::ItemSize(frame, style.FramePadding.y);
        return false;
    }
    const bool hovered = ImGui::ItemHoverable(frame, id, g.LastItemData.ItemFlags);
    if (!format) format = "%f";                                          // DAT_1801dcd80 = "%f"
    const bool focusRequested = g.NavActivateId == id;
    bool textInput = ImGui::TempInputIsActive(id);
    if (!textInput && (focusRequested || (hovered && g.IO.MouseClicked[0]))) {
        ImGui::SetActiveID(id, window);
        ImGui::FocusWindow(window);
        if (focusRequested || g.IO.KeyCtrl) textInput = true;
    }
    if (!textInput) {
        ImGui::ItemSize(frame, style.FramePadding.y);
        // FUN_180124cd0: frame (FrameBg by state, border on) then grab.
        const ImU32 frameCol = ImGui::GetColorU32(g.ActiveId == id ? ImGuiCol_FrameBgActive
                                                  : g.HoveredId == id ? ImGuiCol_FrameBgHovered
                                                                      : ImGuiCol_FrameBg);
        navCursor(frame, id);
        ImGui::RenderFrame(frame.Min, frame.Max, frameCol, true, style.FrameRounding);
        ImRect grab;
        const bool changed = ImGui::SliderBehavior(frame, id, ImGuiDataType_Float, v, &mn, &mx,
                                                   format, ImGuiSliderFlags_None, &grab);
        if (grab.Max.x > grab.Min.x)
            window->DrawList->AddRectFilled(grab.Min, grab.Max,
                ImGui::GetColorU32(g.ActiveId == id ? ImGuiCol_SliderGrabActive
                                                    : ImGuiCol_SliderGrab), style.GrabRounding);
        char buf[64];
        const int n = ImFormatString(buf, sizeof buf, format, *v);
        ImGui::RenderTextClipped(frame.Min, frame.Max, buf, buf + n, nullptr, ImVec2(0.5f, 0.5f));
        return changed;
    }
    ImGui::ItemSize(frame, style.FramePadding.y);   // made inside FUN_18011e4e0 in the original
    ImGui::TempInputScalar(frame, id, "", ImGuiDataType_Float, v, "%f");   // 0x180119f22 "%f"
    return !(g.TempInputId == id && g.ActiveId == id);
}

// FUN_180117e50 state (one range slider in text-input mode at a time).
ImGuiID g_rangeLockedId = 0;   // DAT_18a2f8a78
bool g_rangeLocked = false;    // DAT_18a2f8a74
int g_rangeHandle = 0;         // DAT_18a2f8a70: 0 none, 1 low, 2 high

// FUN_180117e50(bb, id, &lo, &hi, min, max, power 1.0, precision 1). Returns 0 / 1 (changed)
// after drawing, 2 = text input finished, 3 = text input running (nothing drawn). Note the
// original enters text input with no handle chosen (handle 0) and then returns 3 every frame
// until a drag picks one: kept.
int rangeBehavior(const ImRect& bb, ImGuiID id, float* lo, float* hi, float mn, float mx) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    const ImGuiStyle& style = g.Style;
    const bool otherId = id != g_rangeLockedId;
    ImGui::RenderFrame(bb.Min, bb.Max, ImGui::GetColorU32(ImGuiCol_FrameBg), true,
                       style.FrameRounding);
    float sliderSz = (bb.Max.x - bb.Min.x) - 4.0f;
    const float grabSz = ImMin(style.GrabMinSize, sliderSz);
    sliderSz -= grabSz;
    const float half = grabSz * 0.5f;
    const float usableMin = bb.Min.x + 2.0f + half;
    const bool hovered = ImGui::ItemHoverable(bb, id, g.LastItemData.ItemFlags);
    const bool focusRequested = g.NavActivateId == id;
    bool startText = false;
    if (focusRequested || (hovered && g.IO.MouseClicked[0])) {
        ImGui::SetActiveID(id, window);
        ImGui::FocusWindow(window);
        if (focusRequested || g.IO.KeyCtrl) startText = true;
    }
    const bool locked = g_rangeLocked;
    int handle = g_rangeHandle;
    bool changed = false;
    float newValue = 0.0f;
    bool toDraw = false;      // LAB_1801182d1
    bool cleared = false;
    if (g.ActiveId == id && (otherId || !locked || handle == 0)) {
        if (g.IO.MouseDown[0]) {
            float t = 0.0f;
            if (sliderSz > 0.0f) {
                t = (g.IO.MousePos.x - usableMin) / sliderSz;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            }
            newValue = roundScalar((mx - mn) * t + mn, 1);
            if (!(*lo == newValue && *hi == newValue)) {
                changed = true;
                // 0x18011823e comiss |hi-nv|, |lo-nv|; setbe: an unordered compare picks 2.
                handle = !(std::fabs(*hi - newValue) > std::fabs(*lo - newValue)) + 1;
                g_rangeHandle = handle;
            }
        } else if (!locked && !startText) {
            ImGui::ClearActiveID();
            cleared = true;
        }
    }
    toDraw = cleared || !startText;
    if (toDraw && !(g.ActiveId == id && g.TempInputId == id)) {
        if (!locked || !otherId) {
            if (!changed) { handle = 0; g_rangeHandle = 0; }
        }
        if (changed) {
            if (handle == 1) *lo = newValue;
            else if (handle == 2) *hi = newValue;
        }
        const float span = ((bb.Max.x - 2.0f) - half) - usableMin;
        const float x1 = span * ratioFromValue(*lo, mn, mx) + usableMin;
        window->DrawList->AddRectFilled(ImVec2(x1 - half, bb.Min.y + 2.0f),
            ImVec2(half + x1, bb.Max.y - 2.0f),
            ImGui::GetColorU32(handle == 1 ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab),
            style.GrabRounding);
        const float x2 = span * ratioFromValue(*hi, mn, mx) + usableMin;
        window->DrawList->AddRectFilled(ImVec2(x2 - half, bb.Min.y + 2.0f),
            ImVec2(half + x2, bb.Max.y - 2.0f),
            ImGui::GetColorU32(g_rangeHandle == 2 ? ImGuiCol_SliderGrabActive
                                                  : ImGuiCol_SliderGrab), style.GrabRounding);
        const ImVec2 a(grabSz + (x1 - half), bb.Min.y + 2.0f + grabSz * 0.3f);
        const ImVec2 b((half + x2) - grabSz, (bb.Max.y - 2.0f) - grabSz * 0.3f);
        if (!(b.x - a.x > 2.0f)) return changed;   // 0x180118559 comiss; jbe (NaN skips)
        window->DrawList->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_SliderGrab),
                                        style.GrabRounding);
        return changed;
    }
    if (!locked) { g_rangeLocked = true; g_rangeLockedId = id; }
    if (handle != 0) {
        float* v = handle == 1 ? lo : hi;
        // The original's InputTextEx FUN_180120dc0 (called at 0x18011871e) makes the ItemSize
        // itself (FUN_180120dc0.c:166); 1.93's TempInputText restores the cursor instead.
        ImGui::ItemSize(bb, g.Style.FramePadding.y);
        ImGui::TempInputScalar(bb, id, "", ImGuiDataType_Float, v, "%f");   // 0x1801186aa "%f"
        if (!(g.TempInputId == id && g.ActiveId == id)) {
            g_rangeLocked = false; g_rangeLockedId = 0;
            return 2;
        }
    }
    return 3;
}

// FUN_18011a510(fmt, str_id, &size, &lo, &hi, min, max, fmt, 1.0): two-handle slider.
// When the behaviour is in text-input mode (2 / 3) the caller makes no ItemSize that frame;
// with a handle chosen, the text field's own ItemSize (see rangeBehavior) reserves the row.
bool rangeSlider(const std::string& strId, const ImVec2& size, float* lo, float* hi, float mn,
                 float mx, const char* format) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const ImRect frame(window->DC.CursorPos, window->DC.CursorPos + size);
    if (!ImGui::ItemAdd(frame, id, nullptr, ImGuiItemFlags_Inputable)) {
        ImGui::ItemSize(frame, style.FramePadding.y);
        return false;
    }
    const int r = rangeBehavior(frame, id, lo, hi, mn, mx);
    if (r == 2) return true;
    if (r == 3) return false;
    ImGui::ItemSize(frame, style.FramePadding.y);
    char buf[64];
    const int n = ImFormatString(buf, sizeof buf, format ? format : "(%.3f, %.3f)", *lo, *hi);
    ImGui::RenderTextClipped(frame.Min, frame.Max, buf, buf + n, nullptr, ImVec2(0.5f, 0.5f));
    return r != 0;
}

// FUN_1801173f0(bar, id, &v, 0, max, 1.0, round, mode, h, s, v): the HSV strip. A 0x0FF22020
// backdrop, then one 1-px column per x showing the colour with the edited component swept
// 0..max, then a 3-px grey (0xFF848484) grab. Dragging sets the value (hue rounded to 0.1);
// Shift or a double click while dragging releases it and reports "changed" (the callers use
// Shift to step the edited component instead).
bool hsvBarBehavior(const ImRect& bb, ImGuiID id, float* v, float mx, bool round, int mode,
                    float h, float s, float val) {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* window = g.CurrentWindow;
    ImDrawList* dl = window->DrawList;
    const int w = int((bb.Max.x - bb.Min.x) - 1.0f);
    dl->AddRectFilled(bb.Min, bb.Max, 0x0ff22020u);
    for (int i = 1; i < w; ++i) {
        float c[3] = {h, s, val};
        if (mode == 0) c[0] = 0.0f;
        float* p = &c[mode == 0 ? 0 : (mode == 1 ? 1 : 2)];
        if (0.0f < float(w) / float(i)) *p = mx / (float(w) / float(i));
        const float chroma = c[2] * c[1];
        const float hp = float(std::fmod(double(c[0]) / 60.0, 6.0));
        const float x = float((1.0 - std::fabs(std::fmod(double(hp), 2.0) - 1.0)) * chroma);
        const float m = c[2] - chroma;
        float r = 0, gg = 0, b = 0;
        if (0.0f <= hp && hp < 1.0f)      { r = chroma; gg = x; }
        else if (1.0f <= hp && hp < 2.0f) { r = x; gg = chroma; }
        else if (2.0f <= hp && hp < 3.0f) { gg = chroma; b = x; }
        else if (3.0f <= hp && hp < 4.0f) { gg = x; b = chroma; }
        else if (4.0f <= hp && hp < 5.0f) { r = x; b = chroma; }
        else if (5.0f <= hp && hp < 6.0f) { r = chroma; b = x; }
        const float x0 = float(i) + bb.Min.x;
        dl->AddRectFilled(ImVec2(x0, bb.Min.y), ImVec2(x0 + 1.0f, bb.Max.y),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(m + r, m + gg, m + b, 1.0f)));
    }
    const float right = bb.Max.x;
    const float sliderSz = ((right - bb.Min.x) - 4.0f) - 3.0f;
    const float usableMin = bb.Min.x + 2.0f + 1.5f;
    bool changed = false;
    if (g.ActiveId == id) {
        if (!g.IO.MouseDown[0]) {
            ImGui::ClearActiveID();
        } else {
            float t = 0.0f;
            if (sliderSz > 0.0f) {
                t = (g.IO.MousePos.x - usableMin) / sliderSz;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            }
            float nv = (mx - 0.0f) * t + 0.0f;
            if (round) nv = roundScalar(nv, 1);
            changed = *v != nv;
            if (changed) *v = nv;
            if (g.IO.KeyShift || g.IO.MouseDoubleClicked[0]) {
                changed = true;
                ImGui::ClearActiveID();
            }
        }
    }
    const float t = ratioFromValue(*v, 0.0f, mx);
    const float gx = (((right - 2.0f) - 1.5f) - usableMin) * t + usableMin;
    dl->AddRectFilled(ImVec2(gx - 1.5f, bb.Min.y), ImVec2(gx + 1.5f, bb.Max.y), 0xff848484u,
                      g.Style.GrabRounding);
    return changed;
}

// FUN_18011a070(label, str_id, size, &v, mode, h, s, v): the label is drawn at the top-left
// (ItemInnerSpacing.x in); the strip spans the item's width from y + label height to
// y + size.y + 0.2 * label height (sic: it overhangs the item's ItemSize by that much).
bool hsvBar(const std::string& label, const std::string& strId, const ImVec2& size, float* v,
            int mode, float h, float s, float val) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const ImVec2 pos = window->DC.CursorPos;
    const ImVec2 labelSize = ImGui::CalcTextSize(label.c_str(), nullptr, true);
    const ImRect frame(pos, pos + size);
    if (!ImGui::ItemAdd(frame, id)) {
        ImGui::ItemSize(frame, style.FramePadding.y);
        return false;
    }
    ImGui::ItemSize(frame, style.FramePadding.y);
    const float lh = labelSize.y;
    // Double math (0x18011a2cf..0x18011a331): a = (float)(lh * 0.4); min.y = (float)((a + min.y)
    // + lh * 0.6); max.y = (float)((max.y - a) + lh * 0.6).
    const float a04 = static_cast<float>(double(lh) * 0.4);
    const ImRect bar(ImVec2(frame.Min.x + 0.0f,
                            static_cast<float>(double(a04 + frame.Min.y) + double(lh) * 0.6)),
                     ImVec2(frame.Max.x - 0.0f,
                            static_cast<float>(double(frame.Max.y - a04) + double(lh) * 0.6)));
    const bool hovered = ImGui::ItemHoverable(bar, id, g.LastItemData.ItemFlags);
    if (g.NavActivateId == id || (hovered && g.IO.MouseClicked[0])) {
        // The original also clears ScalarAsInputTextId on focus / Ctrl; no text input follows.
        ImGui::SetActiveID(id, window);
        ImGui::FocusWindow(window);
    }
    const bool changed = hsvBarBehavior(bar, id, v, mode == 0 ? 360.0f : 1.0f, mode == 0, mode,
                                        h, s, val);
    if (0.0f < labelSize.x)
        ImGui::RenderText(ImVec2(style.ItemInnerSpacing.x + pos.x, pos.y), label.c_str(), nullptr,
                          true);
    return changed;
}

// FUN_180119680(label, str_id, &open): CollapsingHeader with the ID from `str_id`; the label
// is padded with 8 spaces (room for the close button). TreeNodeBehavior flags 0x1a
// (Framed | NoTreePushOnOpen | NoAutoOpenOnLog), + AllowItemOverlap with p_open. The close
// button's ID is GetID((void*)(id + 1)); centre (min(item max.x, clip max.x) - FramePadding.x
// - r, item min.y + FramePadding.y + r), r = FontSize / 2. Modern CloseButton takes the
// top-left of that square; its drawing is the library's.
bool idHeader(const std::string& label, const std::string& strId, bool* open) {
    char buf[0x108];
    std::snprintf(buf, sizeof buf, "%s        ", label.c_str());
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems || (open && !*open)) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiID id = window->GetID(strId.c_str());
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_CollapsingHeader;
    if (open) flags |= ImGuiTreeNodeFlags_AllowOverlap;
    const bool isOpen = ImGui::TreeNodeBehavior(id, flags, buf);
    if (open) {
        const ImGuiID closeId = window->GetID(reinterpret_cast<void*>(intptr_t(id + 1)));
        const float r = g.FontSize * 0.5f;
        const float cx = ImMin(g.LastItemData.Rect.Max.x, window->ClipRect.Max.x) -
                         g.Style.FramePadding.x - r;
        const float cy = g.Style.FramePadding.y + g.LastItemData.Rect.Min.y + r;
        if (ImGui::CloseButton(closeId, ImVec2(cx - r, cy - r))) *open = false;
    }
    return isOpen;
}

// FUN_180110640(window, &size) = BeginChild("frsub", size) (no border, no flags);
// FUN_1801106c0 = EndChild. The width is window->ContentsRegionRect's (+0x240..+0x248).
void beginListChild(float height) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImGui::BeginChild("frsub", ImVec2(window->ContentRegionRect.GetWidth(), height));
}
void endListChild() { ImGui::EndChild(); }

// FUN_18011a8d0(label, str_id, &v): the bundled ImGui 1.60 Checkbox with the ID taken from
// `str_id` (FUN_1801077e0 = window->GetID(str_id)) instead of the label. Used by every bool
// setting (FUN_18000f7f0), the whitelist "Use" toggle (FUN_1800ff3c0) and the macro
// "Double click" option (FUN_18016f630). Literal:
//   label size = CalcTextSize(label, hide after "##"); square = label h + FramePadding.y * 2
//   ItemSize(square, FramePadding.y); if label: SameLine(0, ItemInnerSpacing.x), text box at
//   cursor + (0, FramePadding.y), ItemSize(text w, square h, FramePadding.y), union bb;
//   ItemAdd(total, id); ButtonBehavior(total, id, &hovered, &held, 0); pressed -> *v = !*v;
//   RenderNavHighlight(total, id, TypeDefault); RenderFrame(square, FrameBgActive if
//   held && hovered, else FrameBgHovered if hovered, else FrameBg (style colours 9/8/7, alpha
//   * style.Alpha), border, FrameRounding); if *v: pad = max(1, (int)(min(w, h) / 6)),
//   RenderCheckMark(min + pad, CheckMark (colour 18), w - 2 * pad); log "[x]" / "[ ]";
//   RenderText(text min, label, hide after "##"). Returns `pressed`.
bool idCheckbox(const char* label, const std::string& strId, bool* v) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const ImVec2 labelSize = ImGui::CalcTextSize(label, nullptr, true);
    const float sq = labelSize.y + style.FramePadding.y * 2.0f;
    const ImRect checkBb(window->DC.CursorPos, window->DC.CursorPos + ImVec2(sq, sq));
    ImGui::ItemSize(checkBb.GetSize(), style.FramePadding.y);
    ImRect totalBb = checkBb;
    if (labelSize.x > 0.0f) ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
    const ImVec2 textMin = window->DC.CursorPos + ImVec2(0.0f, style.FramePadding.y);
    const ImRect textBb(textMin, textMin + labelSize);
    if (labelSize.x > 0.0f) {
        ImGui::ItemSize(ImVec2(textBb.GetWidth(), checkBb.GetHeight()), style.FramePadding.y);
        totalBb = ImRect(ImMin(checkBb.Min, textBb.Min), ImMax(checkBb.Max, textBb.Max));
    }
    if (!ImGui::ItemAdd(totalBb, id)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(totalBb, id, &hovered, &held);
    if (pressed) *v = !*v;
    navCursor(totalBb, id);
    ImGui::RenderFrame(checkBb.Min, checkBb.Max,
                       ImGui::GetColorU32((held && hovered) ? ImGuiCol_FrameBgActive
                                          : hovered          ? ImGuiCol_FrameBgHovered
                                                             : ImGuiCol_FrameBg),
                       true, style.FrameRounding);
    if (*v) {
        const float checkSz = ImMin(checkBb.GetWidth(), checkBb.GetHeight());
        const float pad = ImMax(1.0f, static_cast<float>(static_cast<int>(checkSz / 6.0f)));
        ImGui::RenderCheckMark(window->DrawList, checkBb.Min + ImVec2(pad, pad),
                               ImGui::GetColorU32(ImGuiCol_CheckMark),
                               checkBb.GetWidth() - pad * 2.0f);
    }
    if (g.LogEnabled) ImGui::LogRenderedText(&textBb.Min, *v ? "[x]" : "[ ]");
    if (labelSize.x > 0.0f) ImGui::RenderText(textBb.Min, label);
    return pressed;
}

// FUN_180122770(label, str_id, preview, width): the bundled 1.61 BeginCombo with the ID from
// `str_id`, an explicit frame width and NO label drawn (the label only sizes the height).
// Literal order (0x18012280c..0x180122cb8): GetID(str_id); arrow = FramePadding.y * 2 +
// FontSize; frame = (cursor, cursor + (w, FramePadding.y * 2 + label h)); ItemSize; ItemAdd;
// ButtonBehavior(flags 0); popup_open; value_x2 = frame.Max.x - arrow (no ImMax);
// RenderTextClipped(preview) FIRST, then RenderNavHighlight, FrameBg / FrameBgHovered (by
// hovered) rect, corners 5 (left); Button / ButtonHovered (popup_open || hovered) rect,
// corners 0xf if arrow >= w else 0xa; RenderArrow(down, Text); RenderFrameBorder. Then
// (pressed || NavActivateId == id) && !popup_open -> OpenPopupEx; closed -> false; else the
// "##Combo_%02d" popup (flags 0x4000143, 0x180122fd0) -- modern BeginComboPopup.
bool idCombo(const char* label, const std::string& strId, const char* preview, float w) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;
    const ImGuiID id = window->GetID(strId.c_str());
    const float arrowSz = style.FramePadding.y * 2.0f + g.FontSize;
    const ImVec2 labelSize = ImGui::CalcTextSize(label, nullptr, true);
    const ImRect frame(window->DC.CursorPos,
                       window->DC.CursorPos +
                           ImVec2(w, style.FramePadding.y * 2.0f + labelSize.y));
    ImGui::ItemSize(frame.GetSize(), style.FramePadding.y);
    if (!ImGui::ItemAdd(frame, id, &frame)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(frame, id, &hovered, &held, 0);
    bool popupOpen = ImGui::IsPopupOpen(id, ImGuiPopupFlags_None);
    const float valueX2 = frame.Max.x - arrowSz;
    const ImU32 frameCol = ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg);
    if (preview)
        ImGui::RenderTextClipped(frame.Min + style.FramePadding, ImVec2(valueX2, frame.Max.y),
                                 preview, nullptr, nullptr, ImVec2(0.0f, 0.0f));
    navCursor(frame, id);
    window->DrawList->AddRectFilled(frame.Min, ImVec2(valueX2, frame.Max.y), frameCol,
                                    style.FrameRounding, ImDrawFlags_RoundCornersLeft);
    window->DrawList->AddRectFilled(ImVec2(valueX2, frame.Min.y), frame.Max,
        ImGui::GetColorU32((popupOpen || hovered) ? ImGuiCol_ButtonHovered : ImGuiCol_Button),
        style.FrameRounding,
        arrowSz >= w ? ImDrawFlags_RoundCornersAll : ImDrawFlags_RoundCornersRight);
    ImGui::RenderArrow(window->DrawList,
                       ImVec2(valueX2 + style.FramePadding.y, frame.Min.y + style.FramePadding.y),
                       ImGui::GetColorU32(ImGuiCol_Text), ImGuiDir_Down, 1.0f);
    ImGui::RenderFrameBorder(frame.Min, frame.Max, style.FrameRounding);
    if ((pressed || g.NavActivateId == id) && !popupOpen) {
        ImGui::OpenPopupEx(id);
        popupOpen = true;
    }
    if (!popupOpen) return false;
    return ImGui::BeginComboPopup(id, frame, ImGuiComboFlags_None);
}

// FUN_18011cb40 InputTextEx(label, buf, size, &size_arg, flags 0) / FUN_18011e4e0 (the same
// with a separate str_id and an empty label): an explicit frame size instead of the item width.
bool sizedInput(const char* label, char* buf, int bufSize, const ImVec2& size) {
    return ImGui::InputTextEx(label, nullptr, buf, bufSize, size, 0);
}

#else  // stock fallbacks for older ImGui builds (approximate look)

bool idCombo(const char*, const std::string& id, const char* preview, float w) {
    ImGui::PushItemWidth(w);
    const bool r = ImGui::BeginCombo(("##" + id).c_str(), preview);
    ImGui::PopItemWidth();
    return r;
}
bool sizedInput(const char* label, char* buf, int bufSize, const ImVec2& size) {
    ImGui::PushItemWidth(size.x);
    const bool r = ImGui::InputText(label, buf, bufSize);
    ImGui::PopItemWidth();
    return r;
}

bool idCheckbox(const char* label, const std::string& id, bool* v) {
    return ImGui::Checkbox(withId(label, id).c_str(), v);
}

bool idButton(const char* label, const std::string& id, float w, float h) {
    return ImGui::Button(withId(label, id).c_str(), ImVec2(w, h));
}
bool sizedSlider(const std::string& id, const ImVec2& size, float* v, float mn, float mx,
                 const char* fmt) {
    ImGui::PushItemWidth(size.x);
    const bool r = ImGui::SliderFloat(("##" + id).c_str(), v, mn, mx, fmt);
    ImGui::PopItemWidth();
    return r;
}
bool rangeSlider(const std::string& id, const ImVec2& size, float* lo, float* hi, float mn,
                 float mx, const char* fmt) {
    ImGui::PushItemWidth(size.x);
    const bool ch = ImGui::DragFloatRange2(("##" + id).c_str(), lo, hi, 1.0f, mn, mx, fmt);
    ImGui::PopItemWidth();
    return ch;
}
bool hsvBar(const std::string& label, const std::string& id, const ImVec2& size, float* v,
            int mode, float, float, float) {
    ImGui::PushItemWidth(size.x);
    const bool ch = ImGui::SliderFloat(withId(label, id).c_str(), v, 0.f,
                                       mode == 0 ? 360.f : 1.f, "");
    ImGui::PopItemWidth();
    return ch;
}
bool idHeader(const std::string& label, const std::string& id, bool* open) {
    return ImGui::CollapsingHeader(withId(label, id).c_str(), open);
}
void beginListChild(float height) {
    ImGui::BeginChild("frsub", ImVec2(ImGui::GetContentRegionAvail().x, height));
}
void endListChild() { ImGui::EndChild(); }

#endif // VAPE_GUI_LITERAL

// Button colours as stored (0x18016f1ed / 0x1800ff4a3): "on" = (0, 0x3ed6d6d7, 0x3f56d6d7, 1)
// = (0, 107/255, 214/255, 1); "off" = (0x3e428f5c, 0x3e6147ae, 0x3e851eb8, 1) = (.19, .22, .26, 1).
const ImVec4 kBtnOn(0.0f, 0x1.adadaep-2f, 0x1.adadaep-1f, 1.0f);
const ImVec4 kBtnOff(0.19f, 0.22f, 0.26f, 1.0f);

PayloadModule* g_wlOwner = nullptr;   // module of the open "Side" editor
Setting* g_sidePopup = nullptr;       // DAT_1802e1c50
int g_sideOffsetY = 0;                // DAT_1802e1c14
int g_lastWinX = 0, g_lastWinY = 0, g_lastWinW = 0;   // DAT_1802e1c98 / c90 / c94

bool drawSetting(Setting* s, PayloadModule* m);

// Children of `p` in list order (the original keeps a +0x228 child vector, in setChild
// order; the recon derives it from the +0x218 links).
std::vector<Setting*> childrenOf(PayloadModule* m, Setting* p) {
    std::vector<Setting*> r;
    for (Setting* s : m->settings()) if (s->parent == p) r.push_back(s);
    return r;
}

// Bool -- FUN_18000f7f0: Checkbox(name, id key, +0x240); while on, its children are drawn
// (and committed when changed) right below.
bool drawBool(Setting* s, PayloadModule* m) {
    const bool changed = idCheckbox(s->name.c_str(), s->key, &s->bValue);   // FUN_18011a8d0
    if (s->bValue)
        for (Setting* ch : childrenOf(m, s))
            if (drawSetting(ch, m)) commitSetting(ch, m->id());
    return changed;
}

// Int -- FUN_180163910. Int mode: "<name>: %.0f", value +0x238, min/max as stored.
// Float mode: "<name>: %.2f", value +0x234, min/max / 100. Width 125. Changed -> slot 4
// (FUN_180163880): float mode +0x23c = (int)(v * 100) and +0x234 = v / 100 (sic: the display
// value shrinks until the exe pushes the setting back); int mode +0x23c = +0x238.
bool drawInt(Setting* s) {
    char fmt[0x100];
    if (!s->floatFlag) {
        std::snprintf(fmt, sizeof fmt, "%s: %%.0f", s->name.c_str());
        float v = static_cast<float>(s->iDisp);
        const bool ch = sizedSlider(s->key, ImVec2(125.f, 20.f), &v, float(s->minV), float(s->maxV), fmt);
        s->iDisp = static_cast<int>(v);
        if (!ch) return false;
        s->iValue = s->iDisp;
    } else {
        std::snprintf(fmt, sizeof fmt, "%s: %%.2f", s->name.c_str());
        if (!sizedSlider(s->key, ImVec2(125.f, 20.f), &s->fDisp,
                         static_cast<float>(s->minV / 100.0),   // 0x18016396e..0x1801639ba:
                         static_cast<float>(s->maxV / 100.0),   // cvtdq2pd / divsd / cvtpd2ps
                         fmt))
            return false;
        s->iValue = static_cast<int>(s->fDisp * 100.0f);
        s->fDisp = static_cast<float>(s->fDisp / 100.0);
    }
    return true;
}

// Range -- FUN_180164740: one two-handle slider over the halves' +0x234 floats, format
// "<lo name> %.0f-%.0f" (flag 0, bounds = lo's min/max) or "%.2f-%.2f" (flag set,
// bounds / 100), ID = lo's key, width 125. Changed -> each half's +0x23c = (int)(f * 1000).
bool drawRange(Setting* s) {
    Setting* lo = s->rangeLo; Setting* hi = s->rangeHi;
    if (!lo || !hi) return false;
    char fmt[0x100];
    float mn, mx;
    if (!s->floatFlag) {
        std::snprintf(fmt, sizeof fmt, "%s %%.0f-%%.0f", lo->name.c_str());
        mn = float(lo->minV); mx = float(lo->maxV);
    } else {
        std::snprintf(fmt, sizeof fmt, "%s %%.2f-%%.2f", lo->name.c_str());
        mn = float(lo->minV / 100); mx = float(lo->maxV / 100);
    }
    // FUN_18011a510(fmt, lo key, (125, 18), &lo +0x234, &hi +0x234, min, max, fmt, 1.0).
    const bool ch = rangeSlider(lo->key, ImVec2(125.f, 18.f), &lo->fDisp, &hi->fDisp, mn, mx, fmt);
    if (ch) {
        lo->iValue = static_cast<int>(lo->fDisp * 1000.0f);
        hi->iValue = static_cast<int>(hi->fDisp * 1000.0f);
    }
    return ch;
}

// Enum -- FUN_1800f0cf0: combo (label name, ID key, preview "<name>: <current>", width 125);
// Selectable per option; then children whose required option (+0x240 map) is selected.
bool drawEnum(Setting* s, PayloadModule* m) {
    bool changed = false;
    char preview[0x100];
    // The original formats the cached pointer +0x250 (0x1800f0d37). Every writer keeps it equal
    // to options[selected] once options exist (sync 0x1800f1123, click 0x1800f0dc7, msg 112
    // 0x18015d161 when +0x258 != null); before the first sync it is null (the ctor
    // FUN_1800f0c30 skips it, the object is zero-filled at allocation, e.g. 0x180017963) and
    // the UCRT sprintf (FUN_18000f5f0) prints "(null)".
    // Out-of-range index with options present: the original reads past the array (RECON guard).
    const char* cur = (s->selected >= 0 && s->selected < int(s->options.size()))
                          ? s->options[s->selected].c_str() : "(null)";
    std::snprintf(preview, sizeof preview, "%s: %s", s->name.c_str(), cur);
    if (idCombo(s->name.c_str(), s->key, preview, 125.f)) {   // FUN_180122770
        for (int i = 0; i < int(s->options.size()); ++i) {
            const bool sel = i == s->selected;
            if (ImGui::Selectable(s->options[i].c_str(), sel)) { changed = true; s->selected = i; }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    for (Setting* ch : childrenOf(m, s))
        if (ch->parentOption == s->selected && drawSetting(ch, m)) commitSetting(ch, m->id());
    return changed;
}

// Colour -- FUN_180163f60: one bar editing h (mode 0, range 0..360), s (1) or v (2)
// (range 0..1), label name, ID key, size (125, 20). A change made with Shift held instead
// steps the mode (0 -> 1 -> 2 -> 0) and restores the value; it still reports "changed".
bool drawColor(Setting* s) {
    float* comp = s->colorMode == 0 ? &s->h : (s->colorMode == 1 ? &s->s : &s->v);
    const float before = *comp;
    // FUN_18011a070(name, key, (125, 20), comp, mode, h, s, v).
    const bool ch = hsvBar(s->name, s->key, ImVec2(125.f, 20.f), comp, s->colorMode, s->h, s->s,
                           s->v);
    if (!ch) return false;
    if (ImGui::GetIO().KeyShift) {
        if (++s->colorMode > 2) s->colorMode = 0;
        *comp = before;
    }
    return true;
}

// Whitelist -- FUN_1800ff3c0: Checkbox("Use <name>", ID "Use<name><idx>", +0x228). Turning it
// off closes the open Side editor. While on: a "Configure <name>" button (ID
// "Configure<name><idx>"), blue (0, .42, .84) while this setting's editor is open, grey
// (.19, .22, .26) otherwise; it toggles DAT_1802e1c50 to this setting, remembering the
// button's window-relative y in DAT_1802e1c14.
bool drawWhitelist(Setting* s, PayloadModule* m) {
    char idx[16]; std::snprintf(idx, sizeof idx, "%d", s->idx);
    const std::string useLabel = "Use " + s->name;
    const bool changed = idCheckbox(useLabel.c_str(), "Use" + s->name + idx,       // FUN_18011a8d0
                                    &s->wlEnabled);
    if (changed && !s->wlEnabled && g_sidePopup) {
        g_sidePopup->wlPopupOpen = false; g_sidePopup = nullptr;
    }
    if (!s->wlEnabled) return false;   // 0x1800ff41d..0x1800ff426: xor al, al (no commit)
    const float y = ImGui::GetCursorPosY();
    const bool open = s->wlPopupOpen;
    ImGui::PushStyleColor(ImGuiCol_Button, open ? kBtnOn : kBtnOff);
    if (idButton(("Configure " + s->name).c_str(), "Configure" + s->name + idx, 0, 0)) {
        if (g_sidePopup) { g_sidePopup->wlPopupOpen = false; }
        if (!open) {
            g_sideOffsetY = static_cast<int>(y);
            g_sidePopup = s; g_wlOwner = m; s->wlPopupOpen = true;
        } else {
            g_sidePopup = nullptr;
        }
    }
    ImGui::PopStyleColor();
    return changed;
}

bool drawSetting(Setting* s, PayloadModule* m) {   // vtable slot 0
    switch (s->type) {
    case Setting::Bool:      return drawBool(s, m);
    case Setting::Int:       return s->rangeInner ? false : drawInt(s);
    case Setting::Range:     return drawRange(s);
    case Setting::Enum:      return drawEnum(s, m);
    case Setting::Color:     return drawColor(s);
    case Setting::Whitelist: return drawWhitelist(s, m);
    default:                 return false;
    }
}

// FUN_1800ffbb0(setting, item, resync): skip an exact duplicate, lower-case, append; with
// resync, commit (22).
void whitelistAdd(Setting* s, PayloadModule* m, std::string item) {
    for (const std::string& have : s->items) if (have == item) return;
    for (char& c : item) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    s->items.push_back(item);
    commitSetting(s, m->id());
}

// Shared list body of the whitelist editor and the Friends window. With > 10 items the rows
// sit in a child window: FUN_180110640 = BeginChild("frsub", (content width, height + 1)),
// FUN_1801106c0 = EndChild. `height` is the per-list state (whitelist setting +0x380,
// Friends DAT_18a2f8ef8) written after the rows from the item count (count * 20, or 200 from
// 11 items), so the child always uses last frame's value. Each shown row: PushStyleVar
// FramePadding (0, 0), "X" button (ID "<item><n>", n = rows shown so far, 15x15), pop; a
// click ends the loop at once (the rest of the rows are not drawn that frame); otherwise
// SameLine and the text. Returns the clicked index or -1; the caller removes it and then
// calls endItemList(). `many` is the caller's count > 10 taken at the START of its function,
// before its Add (whitelist r14 at 0x1800ff65f, Friends rbx at 0x180170b49): an Add that
// crosses 10 items only switches to the child / filter on the next frame.
int itemList(const std::vector<std::string>& items, ImGuiTextFilter* filter, int height,
             bool many) {
    if (many) beginListChild(float(height + 1));
    int shown = 0;
    for (int i = 0; i < int(items.size()); ++i) {
        if (many && filter && filter->IsActive() && !filter->PassFilter(items[i].c_str())) continue;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
        char id[0x140]; std::snprintf(id, sizeof id, "%s%i", items[i].c_str(), shown);
        const bool hit = idButton("X", id, 15.f, 15.f);
        ImGui::PopStyleVar();
        if (hit) return i;
        ImGui::SameLine(0.f, -1.f);
        // NOTE: the original passes the item as Text()'s format string (FUN_1801160e0 =
        // ImGui::Text); "%s" here so a '%' in a name cannot read varargs.
        ImGui::Text("%s", items[i].c_str());
        ++shown;
    }
    return -1;
}

// After the rows (and any removal): store the next frame's child height and close the child
// when one was opened (`wasMany` = the count before removal, as in the original).
void endItemList(bool wasMany, size_t count, int& height) {
    height = count < 11 ? int(count) * 20 : 200;
    if (wasMany) endListChild();
}

// FUN_1800ff610 -- the whitelist editor ("Side" window body, vtable slot 1).
void drawWhitelistSide(Setting* s, PayloadModule* m) {
    const bool many = s->items.size() > 10;   // r14, taken before the Add (0x1800ff65f)
    // window FocusIdxAllRequestNext = counter + 1, FocusIdxTabRequestNext = INT_MAX:
    // SetKeyboardFocusHere() -- the input box keeps focus after an add.
    if (s->wlRefocus) { ImGui::SetKeyboardFocusHere(); s->wlRefocus = false; }
    ImGui::Text("%s", s->name.c_str());
    // FUN_18011e4e0("", "input<name>", +0x248, 0x14, &(100, 18), 0) at 0x1800ff715.
    sizedInput(("##input" + s->name).c_str(), s->wlInput, 0x14, ImVec2(100.f, 18.f));
    ImGui::SameLine(0.f, -1.f);
    // PushStyleColor(Border, 0) at 0x1800ff75a is NEVER popped by the original: the
    // transparent border stays for the rest of this window and every later window of the
    // frame (see drawGuiWindows). Modern End() would undo / assert on an unbalanced push, so
    // it is popped at the end of this body and re-pushed by the caller after End().
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    // "Add" or LWJGL key 13 pressed this frame (ctx+0x4b4 = KeysDownDuration[13] == 0: the
    // original tests Win32 VK_RETURN's number against LWJGL-indexed keys, so it is '=').
    if (idButton("Add", "add" + s->name, 28.f, 18.f) || guiKeyPressedNow(13)) {
        if (s->wlInput[0]) {
            whitelistAdd(s, m, s->wlInput);
            std::memset(s->wlInput, 0, sizeof s->wlInput);
        }
        s->wlRefocus = true;   // +0x229 = 1 even for an empty input (0x1800ff7c0 -> 0x1800ff7e5)
    }
    // Per-setting filter (+0x268) and list height (+0x380).
    static std::map<Setting*, ImGuiTextFilter> filters;
    static std::map<Setting*, int> heights;
    ImGuiTextFilter& filter = filters[s];
    int& height = heights[s];
    if (many) {
        ImGui::Text("%s filter", s->name.c_str());
        filter.Draw("", 100.f);
    }
    const int hit = itemList(s->items, &filter, height, many);
    if (hit >= 0) {
        // 0x1800ffa06..0x1800ffaf6: every entry equal to the clicked one is dropped (and
        // freed), then commit (vtable +0x18). (The original compares against the clicked
        // entry's own buffer after freeing it: not reproduced.)
        const std::string gone = s->items[hit];
        s->items.erase(std::remove(s->items.begin(), s->items.end(), gone), s->items.end());
        commitSetting(s, m->id());
    }
    endItemList(many, s->items.size(), height);   // EndChild keyed on r14 (0x1800ffb63)
    ImGui::PopStyleColor();                       // recon: see the note at the push
}

// FUN_18016f100(name, category, x).
void categoryWindow(const char* title, int category, int x) {
    ImGui::SetNextWindowPos(ImVec2(float(x), 10.f), ImGuiCond_FirstUseEver);
    pushFont(guiFontLarge());
    ImGui::Begin(title, nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
    pushFont(guiFontMedium());
    for (PayloadModule* m : g_modules) {
        if (m->id() < 0 || m->category() != category) continue;
        ImGui::PushStyleColor(ImGuiCol_Button, m->enabled() ? kBtnOn : kBtnOff);
        bool toggleExpand = false;                                    // DAT_18a2f8f20
        if (ImGui::Button(m->name().c_str(), ImVec2(125.f, 20.f))) {
            // ctx+0x409 = io.MouseClicked[1]: a right click expands instead of toggling.
            if (!ImGui::GetIO().MouseClicked[1]) guiSendToggle(m->id(), m->enabled() ? 0 : 1);
            else toggleExpand = true;
        }
        ImGui::PopStyleColor();
        ImGui::SameLine(0.f, -1.f);
        if (idButton(m->expanded() ? "-" : "+", m->description(), 15.f, 20.f)) toggleExpand = true;
        if (m->expanded()) {
            pushFont(guiFontSmall());
            ImGui::Indent(10.f);
            for (Setting* s : m->settings())
                if (!s->parent && drawSetting(s, m)) commitSetting(s, m->id());
            ImGui::PopFont();          // the original pops the font, then Unindent(10)
            ImGui::Unindent(10.f);
        }
        if (toggleExpand) m->setExpanded(!m->expanded());
    }
    ImGui::PopFont();
    const ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    g_lastWinX = int(pos.x); g_lastWinY = int(pos.y); g_lastWinW = int(size.x);
    ImGui::End();
    ImGui::PopFont();
}

// --- FUN_18016f630 "Macros" ---------------------------------------------------------------
char g_macroItem[0x20];          // DAT_18a2f8f28
char g_macroPending[0x20];       // DAT_18a2f8ff0
bool g_macroCapturing = false;   // DAT_18a2f8f48

void macrosWindow() {
    if (g_macrosDirty.exchange(false) && out()) syncMacros(*out());
    ImGui::SetNextWindowPos(ImVec2(150.f, 10.f), ImGuiCond_FirstUseEver);
    pushFont(guiFontLarge());
    ImGui::Begin("Macros", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                    ImGuiWindowFlags_AlwaysAutoResize);
    pushFont(guiFontMedium());
    if (!g_macroCapturing)   // FUN_18011cb40 InputTextEx(.., &(75, 20), 0) at 0x18016f735
        sizedInput("Item name", g_macroItem, 0x20, ImVec2(75.f, 20.f));
    ImGui::SameLine();
    if (!g_macroCapturing) {
        if (ImGui::Button("Add")) {
            g_macroCapturing = true;
            std::memcpy(g_macroPending, g_macroItem, sizeof g_macroPending);
            std::memset(g_macroItem, 0, sizeof g_macroItem);
        }
    } else {
        ImGui::Button("Press a key");
        // First LWJGL key with IsKeyPressed(repeat) semantics; then a held mouse button
        // (MouseDownDuration >= 0) overrides it: 0 -> -100, 1 -> -99, 2 -> -98,
        // 3 -> 0x20000, 4 -> 0x10000.
        int code = guiFirstKeyPressed();
        static const int kMouse[5] = {-100, -99, -98, 0x20000, 0x10000};
        for (int b = 0; b < 5; ++b)
            if (ImGui::GetIO().MouseDownDuration[b] >= 0.f) { code = kMouse[b]; break; }
        if (code != 0) {
            Macro mc;
            mc.id = timeId();
            mc.delay = 50; mc.doubleClick = false; mc.dcDelay = 0;   // +0x500/+0x504/+0x508
            mc.item = g_macroPending;                                 // +0x400
            g_macros.push_back(mc);
            // Versions < 0x24 send the LWJGL code through DAT_1802d7340 (LWJGL -> VK). The
            // original indexes the table with the mouse codes too (out of range); skipped.
            // UNSURE: 0x18016fa49 -- for the mouse codes the original sends whatever .bss dword
            // sits at DAT_1802d7340 + code * 4 (-100 -> 0x1802d71b0, 0x20000 -> 0x180357340);
            // that runtime value cannot be settled statically, the raw code is sent here.
            int sent = code;
            if (g_api.version() < 0x24 && code >= 0 && code < 256) sent = int(kLwjglToVk[code]);
            if (Connection* c = out()) {
                c->sendInt(9); c->sendLine(mc.id); c->sendLine(mc.item); c->sendInt(sent);
                syncMacros(*c);
            }
            g_macroCapturing = false;
            std::memset(g_macroPending, 0, sizeof g_macroPending);
        }
    }
    // Literal iteration (0x180170048..0x18017017e): the loop walks the pointer array up to
    // the end cached before it started; a closed header rebuilds the vector IN PLACE at once,
    // so the entry shifted into the removed slot is skipped this frame and the stale tail
    // slot(s) (still pointing at the old last entry) are drawn again (the repeat header has
    // a duplicate ID for that frame). `slots` mirrors that pointer array. A stale slot whose
    // entry was itself removed points at freed memory in the original: skipped here.
    std::vector<std::string> slots;
    for (const Macro& x : g_macros) slots.push_back(x.id);
    for (size_t i = 0; i < slots.size(); ++i) {
        auto it = std::find_if(g_macros.begin(), g_macros.end(),
                               [&](const Macro& x) { return x.id == slots[i]; });
        if (it == g_macros.end()) continue;
        Macro& mc = *it;
        bool open = true;
        char label[0x100];
        std::snprintf(label, sizeof label, "[%s] %s", mc.keyName.c_str(), mc.item.c_str());
        if (idHeader(label, mc.id, &open)) {   // FUN_180119680
            pushFont(guiFontSmall());
            float v = float(mc.delay);
            const bool c1 = sizedSlider(mc.delayId, ImVec2(100.f, 20.f), &v, 0.f, 1000.f, "Delay: %.0f");
            mc.delay = int(v);
            if (c1) sendMacroUpdate(mc);
            if (idCheckbox("Double click", mc.dcId, &mc.doubleClick))   // FUN_18011a8d0
                sendMacroUpdate(mc);
            if (mc.doubleClick) {
                float d = float(mc.dcDelay);
                const bool c2 = sizedSlider(mc.dcDelayId, ImVec2(100.f, 20.f), &d, 0.f, 1000.f,
                                            "Double click Delay: %.0f");
                mc.dcDelay = int(d);
                if (c2) sendMacroUpdate(mc);
            }
            ImGui::PopFont();
        }
        if (!open) {
            const std::string gone = mc.id;
            if (Connection* c = out()) { c->sendInt(10); c->sendLine(gone); }
            // The in-place rebuild after message 10 drops only the entry whose POINTER equals
            // this one (decomp `local_2c0 == ppppplVar5`), not every entry with an equal id.
            g_macros.erase(it);
            for (size_t k = 0; k < g_macros.size(); ++k) slots[k] = g_macros[k].id;
        }
    }
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopFont();
}

// --- FUN_1801702f0 "Search Blocks" --------------------------------------------------------
char g_blockInput[0x20];   // DAT_18a2f8ed8

void searchBlocksWindow() {
    ImGui::SetNextWindowPos(ImVec2(150.f, 100.f), ImGuiCond_FirstUseEver);
    pushFont(guiFontLarge());
    ImGui::Begin("Search Blocks", nullptr, ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
    pushFont(guiFontMedium());
    // FUN_18011cb40 InputTextEx(.., &(75, 20), 0) at 0x1801703da.
    sizedInput("Block name/ID", g_blockInput, 0x20, ImVec2(75.f, 20.f));
    ImGui::SameLine(0.f, -1.f);
    if (ImGui::Button("Add")) {
        // FUN_18016d790: "15", md5 id, the input; a new entry (enabled, colour 0) appended.
        SearchBlock b;
        b.id = timeId(); b.enabled = true;
        g_searchBlocks.push_back(b);
        if (Connection* c = out()) { c->sendInt(15); c->sendLine(b.id); c->sendLine(g_blockInput); }
        std::memset(g_blockInput, 0, sizeof g_blockInput);
        if (out()) syncSearchBlocks(*out());
    }
    if (g_searchBlocksDirty.exchange(false) && out()) syncSearchBlocks(*out());
    // Same in-place removal as the Macros loop (FUN_1801623c0 rebuilds the vector mid-loop):
    // see the note there. The original also runs the "shown" branch on the just-removed
    // (freed) entry (0x18017077a); skipped here.
    std::vector<std::string> slots;
    for (const SearchBlock& x : g_searchBlocks) slots.push_back(x.id);
    for (size_t i = 0; i < slots.size(); ++i) {
        auto it = std::find_if(g_searchBlocks.begin(), g_searchBlocks.end(),
                               [&](const SearchBlock& x) { return x.id == slots[i]; });
        if (it == g_searchBlocks.end()) continue;
        SearchBlock& b = *it;
        // Header / HeaderHovered = the block colour (alpha 255.0, clamped), Text black.
        const ImVec4 col(b.r / 255.f, b.g / 255.f, b.b / 255.f, 255.f);
        ImGui::PushStyleColor(ImGuiCol_Header, col);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, col);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 1));
        bool open = true;
        const bool shown = idHeader(b.name, b.id, &open);   // FUN_180119680
        ImGui::PopStyleColor(3);
        if (!open) {
            const std::string gone = b.id;
            if (Connection* c = out()) { c->sendInt(14); c->sendLine(gone); }
            // FUN_1801623c0 drops only the entry whose POINTER equals this one, not every
            // entry with an equal id.
            g_searchBlocks.erase(it);
            for (size_t k = 0; k < g_searchBlocks.size(); ++k) slots[k] = g_searchBlocks[k].id;
            clearSearchCache();
            continue;
        }
        if (shown) {
            pushFont(guiFontSmall());
            float* comp = b.colorMode == 0 ? &b.h : (b.colorMode == 1 ? &b.s : &b.v);
            const float before = *comp;
            // FUN_18011a070("Color", name, (130, 20), comp, mode, h, s, v).
            const bool ch = hsvBar("Color", b.name, ImVec2(130.f, 20.f), comp, b.colorMode, b.h,
                                   b.s, b.v);
            if (ch) {
                if (!ImGui::GetIO().KeyShift) {
                    // FUN_18016d590: "13", id, h, s, v (x100); then re-sync and clear Search's
                    // found-block cache.
                    if (Connection* c = out()) {
                        c->sendInt(13); c->sendLine(b.id);
                        c->sendInt(int(b.h * 100.f)); c->sendInt(int(b.s * 100.f));
                        c->sendInt(int(b.v * 100.f));
                        syncSearchBlocks(*c);
                    }
                    clearSearchCache();
                } else {
                    if (++b.colorMode > 2) b.colorMode = 0;
                    *comp = before;
                }
            }
            ImGui::PopFont();
        }
    }
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopFont();
}

// --- FUN_180170a80 "Friends" --------------------------------------------------------------
char g_friendInput[0x20];        // DAT_18a2f8f00
bool g_friendsRefocus = false;   // DAT_18a2f9138
ImGuiTextFilter g_friendFilter;  // DAT_18a2f9020

// FUN_1801032e0(list, name): XORs a copy of `name` with 9, then rebuilds the list keeping
// every entry EXCEPT the first one that differs (strcmp != 0) from that XORed copy
// (0x180103420..0x1801034ce). The list holds plain lower-case names, so in practice the
// first friend (not the clicked one) is dropped. Literal.
void friendRemove(const char* name) {
    std::string key(name);
    for (char& c : key) c = static_cast<char>(c ^ 9);
    std::vector<std::string> kept;
    bool dropped = false;
    for (const std::string& f : g_friends) {
        if (std::strcmp(key.c_str(), f.c_str()) != 0 && !dropped) { dropped = true; continue; }
        kept.push_back(f);
    }
    g_friends = kept;
}

void friendsWindow() {
    ImGui::SetNextWindowPos(ImVec2(150.f, 200.f), ImGuiCond_FirstUseEver);
    pushFont(guiFontLarge());
    ImGui::Begin("Friends", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                     ImGuiWindowFlags_AlwaysAutoResize);
    pushFont(guiFontMedium());
    const bool many = g_friends.size() > 10;   // rbx, taken before the Add (0x180170b49)
    if (g_friendsRefocus) { g_friendsRefocus = false; ImGui::SetKeyboardFocusHere(); }
    // FUN_18011cb40 InputTextEx(.., &(75, 20), 0) at 0x180170c36.
    sizedInput("Friend name", g_friendInput, 0x20, ImVec2(75.f, 20.f));
    ImGui::SameLine();
    if (ImGui::Button("Add") || guiKeyPressedNow(13)) {
        if (g_friendInput[0]) {
            // a lower-cased strdup copy is appended; "16" sends the ORIGINAL input buffer
            // (rsi at 0x180170dad), not the lower-cased copy.
            std::string n(g_friendInput);
            for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            g_friends.push_back(n);
            if (Connection* c = out()) { c->sendInt(16); c->sendLine(g_friendInput); }
            std::memset(g_friendInput, 0, sizeof g_friendInput);
        }
        g_friendsRefocus = true;   // set even for an empty input (0x180170c9e -> 0x180170dcd)
    }
    static int height = 0;           // DAT_18a2f8ef8
    if (many) g_friendFilter.Draw("Filter", 75.f);
    const int hit = itemList(g_friends, &g_friendFilter, height, many);
    if (hit >= 0) {
        // FUN_1801032e0 (above); "17" with the clicked name (r15, 0x180171077).
        const std::string n = g_friends[hit];
        friendRemove(n.c_str());
        if (Connection* c = out()) { c->sendInt(17); c->sendLine(n); }
    }
    endItemList(many, g_friends.size(), height);
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopFont();
}

// --- FUN_1801711d0 "Vape Lite" ------------------------------------------------------------
void vapeLiteWindow() {
    ImGui::SetNextWindowPos(ImVec2(10.f, 10.f), ImGuiCond_FirstUseEver);
    pushFont(guiFontLarge());
    ImGui::Begin("Vape Lite", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_AlwaysAutoResize);
    pushFont(guiFontMedium());
    // FUN_180119600: CollapsingHeader("Options") (TreeNodeBehavior flags 0x1a). The
    // GuiSettings (-4, DAT_1802e1c60) settings, skipping key "-" (no exe counterpart).
    if (ImGui::CollapsingHeader("Options")) {
        pushFont(guiFontSmall());
        if (PayloadModule* gs = moduleById(-4))
            for (Setting* s : gs->settings())
                if (s->key != "-" && !s->parent && drawSetting(s, gs)) commitSetting(s, gs->id());
        ImGui::PopFont();
    }
    pushFont(guiFontSmall());
    if (ImGui::Button("Sync Settings", ImVec2(120.f, 20.f))) guiSendToggle(0, 0);
    ImGui::PopFont();
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopFont();
}

} // namespace

// FUN_18016eea0.
void drawGuiWindows() {
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.1f, 0.12f, 0.16f, 0.8f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.15f, 0.19f, 1.0f));
    categoryWindow("Combat", 0, 400);
    categoryWindow("Render", 1, 0x23f);
    categoryWindow("Utility", 2, 0x2ee);
    bool sideDrawn = false;
    if (g_sidePopup && g_wlOwner) {
        // "Side": no title, no move, no collapse, auto-resize; placed right of the last
        // category window drawn, at that window's y + the Configure button's offset.
        ImGui::Begin("Side", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::SetWindowPos(ImVec2(float(g_lastWinX + g_lastWinW),
                                   float(g_lastWinY + g_sideOffsetY)));
        pushFont(guiFontSmall());
        drawWhitelistSide(g_sidePopup, g_wlOwner);
        ImGui::PopFont();
        ImGui::End();
        // The Side body's PushStyleColor(Border, 0) (0x1800ff75a) is never popped in the
        // original: re-push it so Macros / Search Blocks / Friends / Vape Lite get the
        // transparent border, as there.
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        sideDrawn = true;
    }
    macrosWindow();
    searchBlocksWindow();
    friendsWindow();
    vapeLiteWindow();
    if (!sideDrawn) {
        ImGui::PopStyleColor(2);
    } else {
        // The original's PopStyleColor(2) pops the leaked Border(0) and WindowBg entries,
        // leaving the Border (0.1, 0.12, 0.16, 0.8) entry on the stack: the style keeps that
        // border colour after the frame (and the stack grows by one entry per such frame --
        // not reproduced). Pop all three and leave the style value the original leaves.
        ImGui::PopStyleColor(3);
        ImGui::GetStyle().Colors[ImGuiCol_Border] = ImVec4(0.1f, 0.12f, 0.16f, 0.8f);
    }
}

#endif // VAPE_HAVE_IMGUI

} // namespace payload
