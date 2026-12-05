#pragma once
#include "../../core/Module.h"

class Velocity : public Module {
public:
    Velocity();

    void onEnable() override;
    void onDisable() override;
    void onUpdate() override;

private:
    // Knockback reduction settings (from decompilation of 0x140174d10 / 0x1401802e0)
    BoolSetting* m_kiteMode;
    IntSetting*  m_kiteHorizontal;
    IntSetting*  m_kiteVertical;
    BoolSetting* m_onlyWhileTargeting;
    IntSetting*  m_horizontal;
    IntSetting*  m_vertical;
    IntSetting*  m_chance;
    IntSetting*  m_tickDelay;
};
