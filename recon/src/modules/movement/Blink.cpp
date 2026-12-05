#include "Blink.h"

// Settings recovered 2026-12-02 from the exe ctor FUN_1401730e0 (devirtualized build), which
// builds exactly one setting:
//   FUN_140022030(obj, "Direction", ctx, 0, {"Outgoing only", "Bi-Directional"})
// i.e. enum idx 0 with options in that order. The ctor passes no explicit default, so 0
// ("Outgoing only") is assumed -- the same convention every other enum ctor here follows.
// Cross-checked payload-side: LiteDLL.dll module id 0x14 builds exactly one enum at idx 0
// with two option holders (values 0, 1). Shape match is exact; that pairing (0x14 = Blink)
// rests on this shape plus the setting's meaning, not on a recovered id table.
Blink::Blink() : Module("Blink", Category::Movement) {
    m_direction = addEnum("Direction", {"Outgoing only", "Bi-Directional"}, 0, "", 0);
}

void Blink::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
