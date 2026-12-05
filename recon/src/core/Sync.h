#pragma once
#include <string>
#include <vector>

class Module;
struct EnumSetting;
struct IntSetting;
struct BoolSetting;
struct ColorSetting;
struct ItemWhitelistSetting;
struct RangeSetting;

// Messages VapeLite.exe pushes to the in-game component over the main connection
// (Bridge::main(), main object +8). Every function is a no-op while that connection is not
// established — and nothing in this reconstruction establishes it, because the code that
// creates it (and the in-game component itself) is not in VapeLite.exe.
//
// Message 101 (module toggle) lives in Module::processToggles (FUN_1400b37e0).
// The exe-side senders for bool and int setting changes (FUN_14001c430, FUN_140180f30) are
// virtualized. Their ids and payloads were recovered instead from the RECEIVER in the
// payload DLL (handler factory FUN_18015d6b0): 102 = int, 103 = bool. Exactly when the exe
// sends them (every slider frame, or on release) is not known.
namespace Sync {
    // 104, FUN_14002db00: count, key (random 10..20), then every name XOR key.
    void friends();
    // 105, FUN_1400acc80: count, then per macro: item (lower-cased, each byte ^ 0x0B), id,
    // delay (+0x31c), dc (+0x318), dcdelay (+0x314).
    void macros();
    // 106, FUN_1400aceb0 (via FUN_1400afab0): ids of macros queued at Macros+0x510; skipped
    // (queue just cleared) while main+0x31 is set.
    void fireMacros(std::vector<std::string>& queue);
    // 108, FUN_14002d5d0 ("Middleclick friends"): asks the game for the name under the
    // crosshair, decodes it (^ 9) and adds or removes it as a friend.
    void middleClickFriend();
    // 111, FUN_140029550: ctx, idx, "1"/"0" enabled (+0x4d0), count, items (+0x4b8).
    void whitelist(const Module* owner, const ItemWhitelistSetting* w);
    // 102, payload receiver FUN_18015ca50: ctx, idx, value.
    void intValue(const Module* owner, const IntSetting* i);
    // 102 for both halves of a range: idx / idx+500, bound x1000 (recovered from the original's
    // initial push, 2026-12-02).
    void rangeValue(const Module* owner, const RangeSetting* r);
    void rangeHalf(const Module* owner, const RangeSetting* r, bool hi);
    // 103, payload receiver FUN_18015acf0: ctx, idx, 1/0.
    void boolValue(const Module* owner, const BoolSetting* b);
    // 112, FUN_140022840: ctx, idx, selected option (+0x26c).
    void enumValue(const Module* owner, const EnumSetting* e);
    // 113, FUN_14016c960: count, then per block: block id, id, name, enabled, r, g, b (*255).
    void searchBlocks();
    // 114, FUN_14001ec70: ctx, idx, hue, saturation, vibrance, opacity (each *100), rainbow.
    void color(const Module* owner, const ColorSetting* c);

    // FUN_1400219a0: RGB → HSV, hue in degrees (search blocks loaded from a profile).
    void rgbToHsv(float r, float g, float b, float& h, float& s, float& v);
}
