#include "Bridge.h"
#include "Sync.h"
#include "Module.h"
#include "Friends.h"
#include "SearchBlocks.h"
#include "../modules/misc/Macros.h"
#include <random>
#include <cctype>
#include <cstring>
#include <cmath>

void Friends::syncToGame() { Sync::friends(); }

SearchBlock* SearchBlocks::addLoaded(const std::string& name, const std::string& id,
                                     int r, int g, int b) {
    auto blk = std::make_unique<SearchBlock>();
    blk->id   = id;
    blk->name = name;
    blk->r = (float)((double)(float)r / 255.0);                   // (float)param_4 / 255.0 (double)
    blk->g = (float)((double)(float)g / 255.0);
    blk->b = (float)((double)(float)b / 255.0);
    Sync::rgbToHsv(blk->r, blk->g, blk->b, blk->hue, blk->sat, blk->val);
    blk->blockId = SearchBlocks::blockIdForName(name);           // FUN_14016c840 -> +0x2c
    SearchBlock* p = blk.get();
    m_list.push_back(std::move(blk));
    return p;
}

namespace Sync {

// FUN_14002db00
void friends() {
    Connection* c = Bridge::main();
    if (!c) return;
    // A local engine per call: std::random_device ctor (FUN_1400026a0, empty -- returns this),
    // its operator() FUN_14002d470 (-> 0x1402af680), engine seeded by FUN_14002dd40.
    std::mt19937 rng{ std::random_device{}() };
    const int key = std::uniform_int_distribution<int>(10, 0x14)(rng);
    auto& names = Friends::get().list();
    c->sendInt(104);
    c->sendInt((int)names.size());
    c->sendInt(key);
    for (const std::string& n : names) {
        std::string enc;
        for (char ch : n) enc.push_back((char)(((int)ch ^ key) & 0xff));
        c->sendString(enc);
    }
}

// FUN_1400acc80
void macros() {
    Connection* c = Bridge::main();
    if (!c) return;
    auto& list = Macros::get().list();
    // RECON: the binary encodes into a 256-byte buffer first and then aborts the process
    // (FUN_1402d1880, range check) when strlen(item) > 0xff; the recon sends nothing instead.
    // Checked up front so a 105 is never left half-sent (fixed 2026-12-05: the old in-loop
    // return desynced the main stream).
    for (auto& m : list) if (m->item.size() > 0xff) return;
    c->sendInt(105);
    c->sendInt((int)list.size());
    for (auto& m : list) {
        std::string enc;
        for (char ch : m->item) enc.push_back((char)((unsigned char)tolower(ch) ^ 0x0b));
        c->sendString(enc);
        c->sendString(m->id);
        c->sendInt(m->delay);                       // FUN_1400ac860 → +0x31c
        c->sendInt(m->doubleClick ? 1 : 0);         // +0x318
        c->sendInt(m->dcDelay);                     // +0x314
    }
}

// FUN_1400aceb0. main+0x31 (FUN_14019bc60) is a flag set by unrecovered code; when it is
// set the queue is only cleared. It is treated as clear here.
void fireMacros(std::vector<std::string>& queue) {
    Connection* c = Bridge::main();
    if (c) {
        c->sendInt(106);
        c->sendInt((int)queue.size());
        for (const std::string& id : queue) c->sendString(id);
    }
    queue.clear();
}

// FUN_14002d5d0
void middleClickFriend() {
    Connection* c = Bridge::main();
    if (!c) return;
    c->sendInt(108);
    // No lock around the main connection: the original calls this from the mouse hook
    // (FUN_1400bb340) and neither it nor FUN_1400b37e0 (101 + recvInt) serializes access.
    std::string raw = c->recvLine();                                // FUN_14017e9d0
    // FUN_14002e250 = boost::algorithm::trim(raw, is_space()) in place: FUN_14002e590 runs
    // trim_right (FUN_14002f330) then trim_left (FUN_14002f410) with the ctype mask 0x48
    // (_SPACE|_BLANK, FUN_14002d4f0). It does NOT lower-case (was mis-cited before).
    {
        auto sp = [](char ch) { return isspace((unsigned char)ch) != 0; };
        while (!raw.empty() && sp(raw.back())) raw.pop_back();
        size_t b = 0;
        while (b < raw.size() && sp(raw[b])) ++b;
        raw.erase(0, b);
    }
    // _strdup, then ^9 while i < strlen: a byte that XORs to 0 (a tab) ends the loop and the
    // name, since strlen is re-evaluated every pass.
    std::string dup = raw.c_str();
    for (size_t i = 0; i < strlen(dup.c_str()); ++i) dup[i] = (char)(dup[i] ^ 9);
    dup.resize(strlen(dup.c_str()));
    std::string name = dup;
    for (char& ch : name) ch = (char)tolower((unsigned char)ch);   // FUN_14002e200
    if (raw.size() <= 1) return;                                     // size of the line read
    // FUN_14002e290 (exact compare) over the list; match -> FUN_14002d8f0(list, name, 1);
    // none -> FUN_14002d550(list, string(dup), 1) (which lower-cases it itself).
    if (Friends::get().isFriend(name)) Friends::get().remove(name, true);
    else                               Friends::get().add(dup, true);
}

// FUN_140029550
// The id a setting is addressed by: its ctor's ctx, which is the module id for every setting
// but Tracers' "Invisibles" (ctx 0) -- the original pushes it as "103 0 0 v"
// (dumps/original_probe/push_original.txt, 2026-12-02).
static int ctxOf(const Module* owner, const Setting* s) {
    return s->keyCtx >= 0 ? s->keyCtx : owner->getId();
}

// 102 twice: a range's halves are int settings "<name>" idx and "<name>max" idx+500 holding
// the bound x1000 (original push: "102 3 0 3100", "102 3 500 3200" for Reach 3.10-3.20).
void rangeValue(const Module* owner, const RangeSetting* r) {
    rangeHalf(owner, r, false);
    rangeHalf(owner, r, true);
}

// One inner half's 102 echo (the inner int setting's sync FUN_140180f30; idx, idx + 500).
void rangeHalf(const Module* owner, const RangeSetting* r, bool hi) {
    Connection* c = Bridge::main();
    if (!c) return;
    c->sendInt(102); c->sendInt(ctxOf(owner, r)); c->sendInt(hi ? r->index + 500 : r->index);
    c->sendInt((int)lroundf((hi ? r->hi : r->lo) * 1000.0f));
}

void whitelist(const Module* owner, const ItemWhitelistSetting* w) {
    Connection* c = Bridge::main();
    if (!c || !owner || !w) return;
    c->sendInt(111);
    c->sendInt(ctxOf(owner, w));
    c->sendInt(w->index);
    c->sendLine(w->enabled ? "1" : "0");
    c->sendInt((int)w->items.size());
    for (const std::string& it : w->items) c->sendString(it);
}

// 102 -- format from the payload receiver FUN_18015ca50 (exe sender virtualized)
void intValue(const Module* owner, const IntSetting* i) {
    Connection* c = Bridge::main();
    if (!c || !owner || !i) return;
    c->sendInt(102);
    c->sendInt(ctxOf(owner, i));
    c->sendInt(i->index);
    c->sendInt(i->value);
}

// 103 -- format from the payload receiver FUN_18015acf0 (exe sender virtualized)
void boolValue(const Module* owner, const BoolSetting* b) {
    Connection* c = Bridge::main();
    if (!c || !owner || !b) return;
    c->sendInt(103);
    c->sendInt(ctxOf(owner, b));
    c->sendInt(b->index);
    c->sendInt(b->value ? 1 : 0);
}

// FUN_140022840
void enumValue(const Module* owner, const EnumSetting* e) {
    Connection* c = Bridge::main();
    if (!c || !owner || !e) return;
    c->sendInt(112);
    c->sendInt(ctxOf(owner, e));
    c->sendInt(e->index);
    c->sendInt(e->value);
}

// FUN_14016c960
void searchBlocks() {
    Connection* c = Bridge::main();
    if (!c) return;
    auto& list = SearchBlocks::get().list();
    c->sendInt(113);
    c->sendInt((int)list.size());
    for (auto& b : list) {
        c->sendInt(b->blockId);
        c->sendString(b->id);
        c->sendString(b->name);
        c->sendInt(b->enabled ? 1 : 0);
        c->sendInt((int)(b->r * 255.0f));
        c->sendInt((int)(b->g * 255.0f));
        c->sendInt((int)(b->b * 255.0f));
    }
}

// FUN_14001ec70: hue (+0x230), saturation (+0x234), vibrance (+0x238), opacity (+0x23c),
// each ×100, then rainbow (+0x644).
void color(const Module* owner, const ColorSetting* col) {
    Connection* c = Bridge::main();
    if (!c || !owner || !col) return;
    c->sendInt(114);
    c->sendInt(ctxOf(owner, col));
    c->sendInt(col->index);
    c->sendInt((int)(col->hue * 100.0f));
    c->sendInt((int)(col->sat * 100.0f));
    c->sendInt((int)(col->vib * 100.0f));
    c->sendInt((int)(col->alpha * 100.0f));
    c->sendInt(col->rainbow ? 1 : 0);
}

// FUN_1400219a0 (hue in degrees)
void rgbToHsv(float r, float g, float b, float& h, float& s, float& v) {
    float mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    float mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    float d = mx - mn;
    v = mx;
    s = mx > 0.f ? d / mx : 0.f;
    if (d <= 0.f)      h = 0.f;
    else if (mx == r)  h = 60.f * (float)fmod((g - b) / d, 6.0f);
    else if (mx == g)  h = 60.f * ((b - r) / d + 2.f);
    else               h = 60.f * ((r - g) / d + 4.f);
    if (h < 0.f) h += 360.f;
}

} // namespace Sync
