#pragma once
#include "../../core/Module.h"

class JumpReset : public Module {
public:
    JumpReset();
    void onUpdate() override;

private:
    IntSetting*  m_chance             = nullptr;
    BoolSetting* m_onlyWhileTargeting = nullptr;
};
