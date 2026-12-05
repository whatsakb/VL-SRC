#pragma once
#include "../../core/Module.h"

class AutoArmor : public Module {
public:
    AutoArmor();
    void onUpdate() override;
};
