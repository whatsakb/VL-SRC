// Payload-side RightClicker (id 0x13), reconstructed from LiteDLL.dll. See RightClicker.h
// and ClickerBase.h.
#include "RightClicker.h"
#include "AutoClicker.h"
#include "../Api.h"

namespace payload {

RightClicker::RightClicker() : ClickerBase(0x13) {
    m_clickType.type = Setting::Enum; m_clickType.idx = 10;
    makeRange(&m_cps, 1, 7, 13, false);
    m_holdToClick.type = Setting::Bool; m_holdToClick.idx = 9; m_holdToClick.bValue = true;
    m_whitelist.type = Setting::Whitelist; m_whitelist.idx = 6;
    m_startDelay.type = Setting::Int; m_startDelay.idx = 8; m_startDelay.iValue = 0;
    m_jitter.type = Setting::Bool; m_jitter.idx = 12; m_jitter.bValue = false;
    m_randomization.type = Setting::Enum; m_randomization.idx = 13;
    m_blockPlaceDelay.type = Setting::Int; m_blockPlaceDelay.idx = 11; m_blockPlaceDelay.iValue = 1;

    addSetting(&m_clickType);
    addSetting(&m_cps);
    addSetting(&m_holdToClick);
    addSetting(&m_whitelist);
    addSetting(&m_startDelay);
    addSetting(&m_jitter);
    addSetting(&m_randomization);
    addSetting(&m_blockPlaceDelay);

    // FUN_1800e21d0 tail: FUN_1800f1380(enum, child, &option) sets child+0x218 = Click type
    // and maps child -> option in enum+0x240 (option 0 = *DAT_1802d7148, 1 = *DAT_1802d7140).
    // Whitelist (idx 6) is not linked.
    for (Setting* c : {&m_holdToClick, &m_cps, &m_startDelay, &m_randomization, &m_jitter}) {
        c->parent = &m_clickType;
        c->parentOption = 0;
    }
    m_blockPlaceDelay.parent = &m_clickType;
    m_blockPlaceDelay.parentOption = 1;

    m_engine = std::make_unique<ClickEngine>(1, &m_cps, &m_whitelist, &m_holdToClick,
                                             &m_randomization, &m_jitter);
}

// Slot 10, FUN_1800e2680: jitter easing; in FastPlace mode (Click type == 1) cap
// Minecraft.rightClickDelayTimer (0 +0xc0) at Block place delay while the held item passes
// the whitelist.
void RightClicker::onClientTick(JNIEnv* env) {
    m_engine->jitterStep();
    if (m_clickType.selected != 1) return;           // *DAT_1802d7140 (option value 1)
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    JniRef player(env, env->GetObjectField(mc.get(), g_api.f(0, 0x18)));
    const bool ok = !m_whitelist.wlEnabled || itemWhitelisted(env, player.get(), m_whitelist);
    const int bpd = m_blockPlaceDelay.iValue;   // read once into r9d (0x1800e2867)
    if (ok && env->GetIntField(mc.get(), g_api.f(0, 0xc0)) > bpd)
        env->SetIntField(mc.get(), g_api.f(0, 0xc0), bpd);
}

// Slot 27, FUN_1800e2910: true = do not click.
//   FastPlace mode: never click (FastPlace only shortens the vanilla delay, slot 10).
//   Clicker mode: stand down while AutoClicker's button is active and its whitelist passes
//   and its Blockhit is on -- AutoClicker drives the right button itself then (slot 31).
// The original takes AutoClicker from the container without a null check and does not test
// whether AutoClicker is enabled.
bool RightClicker::suppress(JNIEnv* env, jobject player) {
    if (m_clickType.selected != 0) return true;      // *DAT_1802d7148 (option value 0)
    auto* ac = dynamic_cast<AutoClicker*>(findClicker(0x1));
    if (!ac || !ac->engine()) return false;   // RECON guard
    const Setting& wl = *ac->engine()->whitelist;
    if (ac->engine()->buttonActive() && (!wl.wlEnabled || itemWhitelisted(env, player, wl)))
        return ac->blockhitOn();
    return false;
}

} // namespace payload
