#pragma once
#include "../../core/Module.h"

class ChestSteal : public Module {
public:
    ChestSteal();
    void onUpdate() override;

private:
    // Settings mirror FUN_1401732e0
    BoolSetting*          m_checkInMenu;
    BoolSetting*          m_keepOpen;
    BoolSetting*          m_randomOrder;
    RangeSetting*         m_delay;
    ItemWhitelistSetting* m_blacklist;
};
