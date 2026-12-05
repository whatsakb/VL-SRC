#pragma once
#include "../../core/Module.h"

class WTap : public Module {
public:
    WTap();
    void onUpdate() override;

private:
    IntSetting*   m_pressDelay     = nullptr;   // int   idx 0
    RangeSetting* m_activeDistance = nullptr;   // range idx 1
    IntSetting*   m_postDelay      = nullptr;   // int   idx 2
};
