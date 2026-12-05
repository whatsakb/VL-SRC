#pragma once
#include "../../core/Module.h"

class Nametags : public Module {
public:
    Nametags();
    void onRender() override;

private:
    // Settings from FUN_1401798c0 — registration order matches FUN_1400b7f20 calls
    BoolSetting*  m_invisibles;    // idx=0
    BoolSetting*  m_health;        // idx=1
    EnumSetting*  m_display;       // idx=9, sub-setting of Health
    BoolSetting*  m_absorbtion;    // idx=8, sub-setting of Health (typo from binary)
    BoolSetting*  m_distance;      // idx=2
    BoolSetting*  m_equipment;     // idx=6
    BoolSetting*  m_players;       // idx=3, default=true
    BoolSetting*  m_mobs;          // idx=4
    BoolSetting*  m_animals;       // idx=5
    BoolSetting*  m_overlayMode;   // idx=7
    IntSetting*   m_size;          // idx=0, min=10,max=200,def=100,step=1
    BoolSetting*  m_autoScale;     // idx=10, default=true
};
