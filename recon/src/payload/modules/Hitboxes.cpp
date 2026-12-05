// Payload-side Hitboxes -- reconstructed from LiteDLL.dll (disassembly; the hooks have no
// Ghidra decompile of their own apart from FUN_180022b40 / FUN_180022bf0).
//
//   slot 5  FUN_180022be0: `jmp FUN_180022b40`
//   FUN_180022b40(this, env):
//     reachMod = the container module with id 3 (Reach)  [no null check in the original]
//     reach    = (reachMod enabled && !Misplace) ? DAT_1801f0338 (Reach's last roll) : 3.0
//     expand   = this enabled ? Expand / 100.0f : 0
//     FUN_1800f5530(env, reach, expand)          -- the shared getMouseOver rewrite
//   slot 18 FUN_180022bf0: strcmp(section, "gameMode") == 0 -> FUN_180022b40
//
// Setting: int idx 0 = 35 (Expand), global DAT_1802d70e8, read as +0x23c / 100.0f.
#include "../Bridge.h"   // first: winsock2 before windows.h
#include "Hitboxes.h"
#include "Raytrace.h"
#include "Reach.h"
#include <cstring>

namespace payload {

Hitboxes::Hitboxes() : PayloadModule(0x11) {
    m_expand.type = Setting::Int;
    m_expand.idx = 0;
    m_expand.iValue = 35;
    addSetting(&m_expand);
}

void Hitboxes::onMouseEvent(JNIEnv* env) { apply(env); }

void Hitboxes::onProfilerSection(JNIEnv* env, const char* section) {
    if (std::strcmp(section, "gameMode") == 0) apply(env);
}

void Hitboxes::apply(JNIEnv* env) {
    PayloadModule* reach = findModule(3);
    double r = 3.0;
    // RECON guard: `reach &&` / s_instance (the original reads [module + 8] of the search
    // result, null when no id-3 module exists). 3.0 = 0x1801defb8; s_reach = DAT_1801f0338.
    if (reach && reach->enabled() && Reach::s_instance && !Reach::s_instance->misplace())
        r = Reach::s_reach;
    const float expand = enabled() ? static_cast<float>(m_expand.iValue) / 100.0f : 0.0f;
    mouseOver(env, r, expand);
}

} // namespace payload
