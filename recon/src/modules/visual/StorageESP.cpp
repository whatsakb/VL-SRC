#include "StorageESP.h"
#include <GL/gl.h>

StorageESP::StorageESP() : Module("StorageESP", Category::Visual) {
    // Settings from FUN_14017eae0 — exact names/indices/defaults/order
    m_chests             = addBool( "Chests",              true,  "", 0);
    m_chestColor         = addColor("Chest Color",         1, 154.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_chestColor,        m_chests);
    m_trappedChests      = addBool( "Trapped Chests",      false, "", 2);
    m_trappedChestColor  = addColor("Trapped Chest Color", 3, 0.0f,   0.5f, 1.0f, 1.0f);
    setChild(m_trappedChestColor, m_trappedChests);
    m_enderChests        = addBool( "Ender Chests",        false, "", 4);
    m_enderChestColor    = addColor("Ender Chest Color",   5, 286.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_enderChestColor,   m_enderChests);
    m_hoppers            = addBool( "Hoppers",             false, "", 6);
    m_hoppersColor       = addColor("Hoppers Color",       7, 200.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_hoppersColor,      m_hoppers);
    m_furnaces           = addBool( "Furnaces",            false, "", 8);
    m_furnaceColor       = addColor("Furnace Color",       9, 215.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_furnaceColor,      m_furnaces);
    m_dispensers         = addBool( "Dispensers",          false, "", 10);
    m_dispenserColor     = addColor("Dispenser Color",     11, 230.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_dispenserColor,    m_dispensers);
    m_droppers           = addBool( "Droppers",            false, "", 12);
    m_dropperColor       = addColor("Dropper Color",       13, 245.0f, 0.5f, 1.0f, 1.0f);
    setChild(m_dropperColor,      m_droppers);
}

void StorageESP::onRender() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
