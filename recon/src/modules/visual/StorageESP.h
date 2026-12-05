#pragma once
#include "../../core/Module.h"

class StorageESP : public Module {
public:
    StorageESP();
    void onRender() override;

private:
    // Settings from FUN_14017eae0 — registration order: bool+color pairs interleaved
    BoolSetting*  m_chests;           // idx=0, default=true
    ColorSetting* m_chestColor;       // idx=1, hue 154, opacity 0.5
    BoolSetting*  m_trappedChests;    // idx=2
    ColorSetting* m_trappedChestColor;// idx=3
    BoolSetting*  m_enderChests;      // idx=4
    ColorSetting* m_enderChestColor;  // idx=5
    BoolSetting*  m_hoppers;          // idx=6
    ColorSetting* m_hoppersColor;     // idx=7
    BoolSetting*  m_furnaces;         // idx=8
    ColorSetting* m_furnaceColor;     // idx=9
    BoolSetting*  m_dispensers;       // idx=10
    ColorSetting* m_dispenserColor;   // idx=11
    BoolSetting*  m_droppers;         // idx=12
    ColorSetting* m_dropperColor;     // idx=13
};
