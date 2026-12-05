#pragma once
// Payload-side Tracers — see Tracers.cpp for provenance.
//
// Settings live in GLOBALS (a different block from Velocity's DAT_1802d72xx):
//   DAT_1802f5fb0  bool  idx 0  TRUE   Invisibles
//   DAT_1802f5fb8  bool  idx 1  TRUE   Players
//   DAT_1802f5fc0  bool  idx 2  false  Mobs
//   DAT_1802f5fc8  bool  idx 3  false  Animals
//   DAT_1802f5fd0  bool  idx 4  false  Highlight if focusing   (exe recon corrected to false)
//   DAT_1802f5fd8  color idx 5         Players Color
//   DAT_1802f5fe0  color idx 6         Mobs Color
//   DAT_1802f5fe8  color idx 7         Animals Color

#include "../PayloadModule.h"
#include "EntityClassify.h"

namespace payload {

class Tracers : public PayloadModule {
public:
    Tracers();
    void onRender3D(JNIEnv* env, void* ctx) override;   // slot 7, FUN_1800e9b90

private:
    Setting m_invisibles, m_players, m_mobs, m_animals, m_highlightFocusing;
    Setting m_playersColor, m_mobsColor, m_animalsColor;
};

} // namespace payload
