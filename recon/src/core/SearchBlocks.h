#pragma once
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <random>
#include <cmath>
#include <map>
#include <cctype>
#include <stdexcept>

// One Search block (0x38-byte object, ctor FUN_14016f340(obj, name, id)).
struct SearchBlock {
    std::string id;              // +0x00 lookup key (FUN_14016e9b0 compares this)
    std::string name;            // +0x08
    bool  enabled = true;        // +0x10
    bool  flag11  = false;       // +0x11 (meaning not recovered)
    float hue = 0.f;             // +0x14 degrees; new blocks get a random 0..360 (FUN_14016fa80)
    float sat = 1.f;             // +0x18
    float val = 1.f;             // +0x1c
    float r = 0.f, g = 0.f, b = 0.f;   // +0x20/+0x24/+0x28 from FUN_140021cb0 (HSV → RGB)
    int   blockId = 0;           // +0x2c FUN_14016c840(lower-cased name), see blockIdFor()
    int   unk30   = 0;           // +0x30
};

// The "Search Blocks" feature (registry entry id 9, category -2 = hidden -- measured on the
// original exe's settings API, 2026-12-02; -6 is "Home"; the "Edit blocks" page,
// FUN_14016cb40). The bridge reaches it by name and subtracts 0x230 to get the owner of the
// block list at +0x730.
class SearchBlocks {
public:
    static SearchBlocks& get() { static SearchBlocks s; return s; }

    std::vector<std::unique_ptr<SearchBlock>>& list() { return m_list; }

    // FUN_14016e9b0
    SearchBlock* find(const std::string& id) {
        for (auto& b : m_list) if (b->id == id) return b.get();
        return nullptr;
    }

    // FUN_14016c840(name): one-time table build (FUN_14016bbd0, guarded by DAT_1404fe270),
    // then table[name] (FUN_14016f820 -> FUN_14016fac0 = std::map::try_emplace, so an unknown
    // name is inserted with 0); if that is 0 and the name is all digits (FUN_14016c740: !empty
    // and no char failing isdigit, FUN_14016c800) -> stoi(name, 0, 10) (FUN_14016bb00).
    static int blockIdFor(const std::string& name) {
        static std::map<std::string, int> table;                  // DAT_1404fde98
        static bool built = false;                                // DAT_1404fe270
        if (!built) {
            // FUN_14016bbd0 -- literal order and values (including its spellings).
            const std::pair<const char*, int> e[] = {
                {"stone", 1}, {"grass", 2}, {"dirt", 3}, {"cobblestone", 4}, {"plank", 5},
                {"bedrock", 7}, {"flowing water", 8}, {"still water", 9}, {"flowing lava", 10},
                {"still lava", 0xb}, {"sand", 0xc}, {"gravel", 0xd}, {"gold", 0xe}, {"gold ore", 0xe},
                {"iron", 0xf}, {"iron ore", 0xf}, {"coal", 0x10}, {"coal ore", 0x10}, {"log", 0x11},
                {"glass", 0x14}, {"lapis", 0x15}, {"lapis lazuli", 0x15}, {"lapis lazuli ore", 0x15},
                {"lapis block", 0x16}, {"lapis lazuli block", 0x16}, {"dispenser", 0x17},
                {"sandstone", 0x18}, {"noteblock", 0x19}, {"sticky piston", 0x1d}, {"cobweb", 0x1e},
                {"piston", 0x21}, {"wool", 0x23}, {"gold block", 0x29}, {"iron block", 0x2a},
                {"bricks", 0x2d}, {"tnt", 0x2e}, {"moss stone", 0x30}, {"obsidian", 0x31},
                {"chest", 0x36}, {"diamond", 0x38}, {"diamond ore", 0x38}, {"diamond block", 0x39},
                {"furnace", 0x3d}, {"redstone", 0x49}, {"redstone ore", 0x49}, {"quartz ore", 0x99},
                {"hopper", 0x9a}, {"dropper", 0x9e}, {"hardended clay", 0x9f},
            };
            for (auto& p : e) table[p.first] = p.second;
            built = true;
        }
        int v = table[name];
        if (v == 0) {
            bool num = !name.empty();
            for (char ch : name) if (!isdigit((unsigned char)ch)) { num = false; break; }
            if (num) {
                // RECON: the original's stoi throws out_of_range on an overlong number (uncaught;
                // the crash filter turns that into a hang); the recon keeps 0 instead.
                try { v = std::stoi(name, nullptr, 10); } catch (const std::out_of_range&) { v = 0; }
            }
        }
        return v;
    }

    // Both ctors (FUN_14016f340 / FUN_14016f5b0) pass the name (+0x08) lower-cased with
    // FUN_14002e200 (boost::to_lower) and store the result at +0x2c.
    static int blockIdForName(const std::string& name) {
        std::string s = name;
        for (char& ch : s) ch = (char)tolower((unsigned char)ch);
        return blockIdFor(s);
    }

    // FUN_14016f340
    SearchBlock* add(const std::string& name, const std::string& id) {
        auto b = std::make_unique<SearchBlock>();
        b->id   = id;
        b->name = name;
        b->blockId = blockIdForName(name);                        // +0x2c
        // FUN_14016fa80: uniform_int_distribution(0, 0x168) over a seeded engine. UNSURE: the engine
        // calls are not identified (FUN_1400026a0 at 0x14016fb7b/0x14016fb8d is a return-this
        // forwarder, not the RNG).
        static std::mt19937 rng{ std::random_device{}() };
        b->hue  = (float)std::uniform_int_distribution<int>(0, 0x168)(rng);
        hsvToRgb(b->hue, b->sat, b->val, b->r, b->g, b->b);
        SearchBlock* p = b.get();
        m_list.push_back(std::move(b));
        return p;
    }

    // FUN_14016f5b0 (profile loader): colour given as 0..255 ints, converted to HSV with
    // FUN_1400219a0 (Sync::rgbToHsv).
    SearchBlock* addLoaded(const std::string& name, const std::string& id, int r, int g, int b);

    // FUN_14016ea60 — no resync
    void remove(const std::string& id) {
        m_list.erase(std::remove_if(m_list.begin(), m_list.end(),
                                    [&](const std::unique_ptr<SearchBlock>& b) { return b->id == id; }),
                     m_list.end());
    }

    // FUN_140021cb0(r, g, b, h, s, v) — chroma/sector form, hue in degrees.
    static void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
        const float c  = v * s;
        const float hp = (float)fmod((double)h / 60.0, 6.0);
        const float x  = (float)((double)c * (1.0 - fabs(fmod(hp, 2.0) - 1.0)));
        const float m  = v - c;
        if      (hp >= 0.f && hp < 1.f) { r = c; g = x; b = 0; }
        else if (hp >= 1.f && hp < 2.f) { r = x; g = c; b = 0; }
        else if (hp >= 2.f && hp < 3.f) { r = 0; g = c; b = x; }
        else if (hp >= 3.f && hp < 4.f) { r = 0; g = x; b = c; }
        else if (hp >= 4.f && hp < 5.f) { r = x; g = 0; b = c; }
        else if (hp >= 5.f && hp < 6.f) { r = c; g = 0; b = x; }
        else                            { r = 0; g = 0; b = 0; }
        r += m; g += m; b += m;
    }

private:
    std::vector<std::unique_ptr<SearchBlock>> m_list;   // feature +0x730
};
