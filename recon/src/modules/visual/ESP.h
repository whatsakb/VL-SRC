#pragma once
#include "../../core/Module.h"

class ESP : public Module {
public:
    ESP();
    void onRender() override;

private:
    EnumSetting*  m_renderMode;
    BoolSetting*  m_invisibles;
    BoolSetting*  m_players;
    ColorSetting* m_playersOutlineColor;
    ColorSetting* m_playersFillColor;
    BoolSetting*  m_mobs;
    ColorSetting* m_mobsColor;
    BoolSetting*  m_animals;
    ColorSetting* m_animalsColor;
};
