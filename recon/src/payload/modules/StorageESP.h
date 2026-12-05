#pragma once
// Payload-side StorageESP -- module id 0x12. See StorageESP.cpp for provenance.
//
// Settings (ctor FUN_1800e5920). Each colour is the child of the bool before it (+0x218).
// Colours: HSVA at +0x22c h, +0x230 s, +0x234 v, +0x238 a.
//   +0x278 [0x4f] bool  idx 0  Chests           TRUE
//   +0x288 [0x51] color idx 1  Chest Color         h 154  s 1  v 1  a 0.5
//   +0x280 [0x50] bool  idx 2  Trapped Chests   false
//   +0x290 [0x52] color idx 3  Trapped Chest Color h   0  s 1  v 1  a 0.5
//   +0x298 [0x53] bool  idx 4  Ender Chests     false
//   +0x2a0 [0x54] color idx 5  Ender Chest Color   h 286  s 1  v 1  a 0.5
//   +0x2a8 [0x55] bool  idx 6  Hoppers          false
//   +0x2b0 [0x56] color idx 7  Hoppers Color       h 200  s 1  v 1  a 0.5
//   +0x2b8 [0x57] bool  idx 8  Furnaces         false
//   +0x2c0 [0x58] color idx 9  Furnace Color       h 215  s 1  v 1  a 0.5
//   +0x2c8 [0x59] bool  idx 10 Dispensers       false
//   +0x2d0 [0x5a] color idx 11 Dispenser Color     h 230  s 1  v 1  a 0.5
//   +0x2d8 [0x5b] bool  idx 12 Droppers         false
//   +0x2e0 [0x5c] color idx 13 Dropper Color       h 245  s 1  v 1  a 0.5
#include "../PayloadModule.h"

namespace payload {

class StorageESP : public PayloadModule {
public:
    StorageESP();
    void onRender3D(JNIEnv* env, void* ctx) override;  // slot 7, FUN_1800e64b0
    // slot 25 FUN_1800e6470 = scalar deleting destructor -> ~PayloadModule

private:
    const Setting* colorFor(JNIEnv* env, jobject te) const;

    Setting m_chests, m_chestColor, m_trapped, m_trappedColor, m_ender, m_enderColor,
            m_hoppers, m_hoppersColor, m_furnaces, m_furnaceColor, m_dispensers,
            m_dispenserColor, m_droppers, m_dropperColor;
};

} // namespace payload
