#pragma once
#include "../../core/Module.h"

class Tracers : public Module {
public:
    Tracers();
    void onRender() override;

private:
    // Settings from FUN_14017fd10 — registration order matches FUN_1400b7f20 calls
    BoolSetting*  m_invisibles;      // idx=0, typo description preserved from binary
    BoolSetting*  m_players;         // idx=1, default=true
    BoolSetting*  m_mobs;            // idx=2
    BoolSetting*  m_animals;         // idx=3
    ColorSetting* m_playersColor;    // idx=5, hue 0
    ColorSetting* m_mobsColor;       // idx=6, hue 100
    ColorSetting* m_animalsColor;    // idx=7, hue 200
    BoolSetting*  m_highlightFocusing; // idx=4
};
