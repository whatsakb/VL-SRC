#pragma once
#include "../../core/Module.h"

class Hitboxes : public Module {
public:
    Hitboxes();
    void onRender() override;

private:
    IntSetting* m_expand;  // idx=2, [0,100], default=35
};
