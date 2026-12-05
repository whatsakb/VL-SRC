#pragma once
#include "../../core/Module.h"

class Refill : public Module {
public:
    Refill();
    void onUpdate() override;

private:
    IntSetting*  m_delay        = nullptr;
    EnumSetting* m_type         = nullptr;
    EnumSetting* m_mode         = nullptr;
    BoolSetting* m_mouseControl = nullptr;
};
