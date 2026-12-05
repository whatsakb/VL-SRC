#pragma once
#include "../../core/Module.h"

class RightClicker : public Module {
public:
    RightClicker();

    void onEnable() override;
    void onDisable() override;
    void onUpdate() override;

private:
    EnumSetting*          m_clickType;
    EnumSetting*          m_randomization;
    BoolSetting*          m_holdToClick;
    RangeSetting*         m_cps;
    ItemWhitelistSetting* m_whitelist;
    IntSetting*           m_startDelay;
    BoolSetting*          m_jitter;
    IntSetting*           m_blockPlaceDelay;
};
