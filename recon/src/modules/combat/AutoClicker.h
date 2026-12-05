#pragma once
#include "../../core/Module.h"

class AutoClicker : public Module {
public:
    AutoClicker();
    void onEnable() override;
    void onDisable() override;
    void onUpdate() override;
private:
    RangeSetting*         m_cps;
    EnumSetting*          m_randomization;
    BoolSetting*          m_holdToClick;
    BoolSetting*          m_blockhit;
    EnumSetting*          m_blockhitMode;
    BoolSetting*          m_inventoryFill;
    BoolSetting*          m_breakBlocks;
    BoolSetting*          m_trigger;
    BoolSetting*          m_comboAssist;
    ItemWhitelistSetting* m_whitelist;
    BoolSetting*          m_jitter;
};
