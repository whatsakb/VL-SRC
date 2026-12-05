#pragma once
// Payload-side ESP — see ESP.cpp for provenance.
//
// Module object layout (FUN_18001e150, obj allocated 0x268 + settings):
//   +0x278  param_1[0x4f]  Mode enum setting
//   +0x280  param_1[0x50]  int option holder, value 0  ("3D")
//   +0x288  param_1[0x51]  int option holder, value 1  ("2D Internal")
//   +0x290  param_1[0x52]  int option holder, value 2  ("2D External")
//   +0x298  param_1[0x53]  Invisibles  (bool, idx 6)
//   +0x2a0  param_1[0x54]  Players     (bool, idx 0, default TRUE)
//   +0x2a8  param_1[0x55]  Mobs        (bool, idx 1)
//   +0x2b0  param_1[0x56]  Animals     (bool, idx 2)
//   +0x2b8  param_1[0x57]  Players Outline Color (idx 3)
//   +0x2c0  param_1[0x58]  Players Fill Color    (idx 9)
//   +0x2c8  param_1[0x59]  Mobs Color            (idx 4)
//   +0x2d0  param_1[0x5a]  Animals Color         (idx 5)
//   +0x2d8  int  2D box count (cleared by onClientTick when there is no player)
//   +0x2e0  2D boxes, 999 x 0x48 bytes, filled by slot 7 in the two 2D modes:
//           +0x00..+0x0c outline r,g,b,a (ints 0..255)   +0x10..+0x1c fill r,g,b,a
//           +0x20 byte rainbow (outline colour +0x23c)   +0x24 float hue (outline +0x22c)
//           +0x28 x1  +0x30 y1  +0x38 x2  +0x40 y2 (doubles)

#include "../PayloadModule.h"
#include <vector>

namespace payload {

class ESP : public PayloadModule {
public:
    ESP();

    void onRender3D(JNIEnv* env, void* ctx) override;      // slot 7  FUN_18001f3c0
    void onClientTick(JNIEnv* env) override;               // slot 10 FUN_180021610
    void onRenderOverlay2D(JNIEnv* env) override;          // slot 20 FUN_18001e8d0

    // One +0x2e0 entry.
    struct Box {
        int   outline[4] = {};      // +0x00
        int   fill[4] = {};         // +0x10
        bool  rainbow = false;      // +0x20
        float hue = 0.f;            // +0x24
        double x1 = 0, y1 = 0, x2 = 0, y2 = 0;   // +0x28 +0x30 +0x38 +0x40
    };
    static constexpr int kMaxBoxes = 999;

    // Overlay message 1004 (FUN_18015b030): {n, per box: (int)x1, (int)y1, (int)x2, (int)y2,
    // outline r, g, b}. Install as g_overlay[4]; reads the live ESP instance.
    friend std::vector<int> espOverlayWords();

private:
    // FUN_1800217d0: classify + colours. Returns false to skip the entity.
    bool classify(JNIEnv* env, jobject entity, jobject player, Box& out) const;

    static ESP* s_instance;
    int m_cachedCount = 0;          // +0x2d8
    Box m_boxes[kMaxBoxes];         // +0x2e0

    Setting m_mode;                 // enum idx 7 {3D, 2D Internal, 2D External}, default 3D
    int     m_optThreeD    = 0;     // +0x280
    int     m_opt2DInternal = 1;    // +0x288
    int     m_opt2DExternal = 2;    // +0x290

    Setting m_invisibles;           // bool idx 6  false
    Setting m_players;              // bool idx 0  TRUE
    Setting m_mobs;                 // bool idx 1  false
    Setting m_animals;              // bool idx 2  false
    Setting m_playersOutlineColor;  // color idx 3
    Setting m_playersFillColor;     // color idx 9
    Setting m_mobsColor;            // color idx 4
    Setting m_animalsColor;         // color idx 5
};

std::vector<int> espOverlayWords();

} // namespace payload
