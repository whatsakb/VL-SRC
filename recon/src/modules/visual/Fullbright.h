#pragma once
#include "../../core/Module.h"

class Fullbright : public Module {
public:
    Fullbright();
    void onEnable() override;
    void onDisable() override;

private:
    BoolSetting* m_fade = nullptr;
};
