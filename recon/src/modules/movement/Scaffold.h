#pragma once
#include "../../core/Module.h"

class Scaffold : public Module {
public:
    Scaffold();
    void onUpdate() override;

private:
    // Settings mirror FUN_14017d490
    RangeSetting*         m_sneakDelay;
    ItemWhitelistSetting* m_whitelist;
    BoolSetting*          m_lookCheck;
    IntSetting*           m_degrees;
};
