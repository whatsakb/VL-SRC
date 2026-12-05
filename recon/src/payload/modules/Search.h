#pragma once
#include "../PayloadModule.h"
#include <atomic>
#include <list>
#include <string>
#include <vector>

namespace payload {

// Module id 0x8, vtable 0x1801dadb8, ctor FUN_1800e3ef0 (§14.4). Block search.
// Settings (ctor order):
//   bool idx 0  false  Overlay mode  (DAT_1802d7288)
//   bool idx 1  false  Only caves    (DAT_1802d7278)
//   int  idx 0  50     Range         (DAT_1802d7270)
// The block list itself (ids, colours, enabled) comes from the exe: g_searchBlocks
// (messages 107/113). Found blocks live in a std::list at +0x278 (size +0x280).
class Search : public PayloadModule {
public:
    Search();
    void onEnableJni(JNIEnv* env) override;          // slot 1, FUN_1800e5450
    void onDisableJni(JNIEnv* env) override;         // slot 3, FUN_1800e54c0
    void onRender3D(JNIEnv* env, void* ctx) override; // slot 7, FUN_1800e4210
    // The in-game GUI empties +0x278 after a block is removed or recoloured.
    void clearFound() { m_found.clear(); }
    // Overlay message 1000 (FUN_18015bfd0): the module is found by id 8 on first use
    // (DAT_18a2f8ec8); entries with +0x40 set are copied out first, then
    // {n, per entry: (int)sx, (int)sy, (int)sz, (int)dist, argb}.
    static std::vector<int> overlayWords();

    struct Found {                    // 0x48-byte entry
        int x, y, z;                  // +0x00
        int r, g, b;                  // +0x0c
        int blockId;                  // +0x18
        unsigned argb;                // +0x1c  0xFF<<24 | b<<16 | g<<8 | r
        double dist;                  // +0x20
        double sx, sy, sz;            // +0x28 / +0x30 / +0x38 projected (overlay mode)
        bool visible;                 // +0x40
    };

private:
    static unsigned long __stdcall maintainThunk(void* self);   // FUN_1800e5350
    static unsigned long __stdcall scanThunk(void* self);       // FUN_1800e52e0
    void maintain(JNIEnv* env);                                 // FUN_1800e4a00
    void scan(JNIEnv* env);                                     // FUN_1800e4520
    bool exposed(JNIEnv* env, jobject world, int x, int y, int z) const;  // FUN_1800e4160
    bool listed(int x, int y, int z);

    Setting m_overlay, m_onlyCaves, m_range;
    std::atomic<bool> m_running{false};   // +0x288
    std::list<Found> m_found;             // +0x278
    std::string m_worldName;              // DAT_1802d7170
    bool m_lastOnlyCaves = false;         // DAT_18a2f8f5c
};

} // namespace payload
