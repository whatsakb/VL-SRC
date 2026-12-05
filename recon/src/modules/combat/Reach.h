#pragma once
#include "../../core/Module.h"

class Reach : public Module {
public:
    Reach();

    void onEnable() override;
    void onDisable() override;
    void onUpdate() override;

private:
    RangeSetting* m_reach;
    BoolSetting*  m_onlyWhileSprinting;
    BoolSetting*  m_comboMode;
    BoolSetting*  m_verticalCheck;
    BoolSetting*  m_misplace;
    BoolSetting*  m_disadvantageMode;
};
