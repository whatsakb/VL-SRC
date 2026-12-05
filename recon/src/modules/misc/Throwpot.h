#pragma once
#include "../../core/Module.h"

class Throwpot : public Module {
public:
    Throwpot();
    void onUpdate() override;

private:
    BoolSetting*  m_random;
    BoolSetting*  m_scroll;
    IntSetting*   m_scrollDelay;
    IntSetting*   m_delay;
    EnumSetting*  m_type;
    EnumSetting*  m_mode;
};
