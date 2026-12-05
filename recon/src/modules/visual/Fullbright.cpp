#include "Fullbright.h"

// CORRECTED 2026-12-02: Fullbright is NOT a pure toggle. The exe ctor FUN_140173ed0 builds
// one setting:
//   FUN_14001c340(obj, ctx, 0, "Fade", "Brightness fades when toggling", 1)
// -> bool idx 0, default TRUE (the trailing 1). The module description "Brightens up your
// day" is also in the binary.
// Cross-checked payload-side: LiteDLL.dll module id 0xd builds exactly one bool at idx 0
// defaulting true, and stamps a millisecond timestamp (_Xtime_get_ticks()/10000) into the
// module at construction -- the clock a brightness fade needs. So 0xd = Fullbright.
Fullbright::Fullbright() : Module("Fullbright", Category::Visual) {
    m_fade = addBool("Fade", true, "Brightness fades when toggling", 0);
}

void Fullbright::onEnable() {
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}

void Fullbright::onDisable() {
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
