#pragma once
#include "../../core/Module.h"

class Blink : public Module {
public:
    Blink();
    void onUpdate() override;

private:
    EnumSetting* m_direction = nullptr;
};
