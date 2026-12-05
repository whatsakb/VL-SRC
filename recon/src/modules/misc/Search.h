#pragma once
#include "../../core/Module.h"

class Search : public Module {
public:
    Search();
    void onRender() override;

private:
    // Settings mirror FUN_14017d7b0
    BoolSetting*          m_overlayMode;
    BoolSetting*          m_onlyCaves;
    IntSetting*           m_range;
    BlockListSetting*     m_blocks;
};
