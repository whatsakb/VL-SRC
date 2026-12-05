#pragma once
#include "../../core/Module.h"

class AimAssist : public Module {
public:
    AimAssist();

    void onEnable() override;
    void onDisable() override;
    void onUpdate() override;

private:
    BoolSetting*          m_vertical;
    IntSetting*           m_verticalSpeed;
    IntSetting*           m_horizontalSpeed;
    RangeSetting*         m_distance;
    IntSetting*           m_maxAngle;
    BoolSetting*          m_clickAim;
    BoolSetting*          m_breakBlocks;
    ItemWhitelistSetting* m_whitelist;
    EnumSetting*          m_targetPriority;
    BoolSetting*          m_invisibles;
    BoolSetting*          m_throughWalls;
    BoolSetting*          m_teamsByColor;
    ChatColorSetting*     m_teamColor;
    BoolSetting*          m_autoDetectTeam;
    BoolSetting*          m_teamsByServer;
    BoolSetting*          m_aimWhileOnTarget;
    GroupSetting*         m_targetingOptions;
};
