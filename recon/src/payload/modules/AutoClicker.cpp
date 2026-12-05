// Payload-side AutoClicker (id 0x1), reconstructed from LiteDLL.dll. See AutoClicker.h and
// ClickerBase.h. Every setting below matches the exe ctor on type, idx and default (11/11).
#include "AutoClicker.h"
#include "../Api.h"

namespace payload {

static void boolSetting(Setting& s, int idx, bool def) {
    s.type = Setting::Bool; s.idx = idx; s.bValue = def;
}
static void enumSetting(Setting& s, int idx) {   // option strings stay exe-side
    s.type = Setting::Enum; s.idx = idx; s.selected = 0;
}

AutoClicker::AutoClicker() : ClickerBase(0x1) {
    makeRange(&m_cps, 0, 7, 13, false);
    boolSetting(m_blockhit, 6, false);
    enumSetting(m_blockhitMode, 7);
    m_blockhitMode.parent = &m_blockhit;            // enum +0x218 = bool 6
    m_whitelist.type = Setting::Whitelist; m_whitelist.idx = 5;
    boolSetting(m_holdToClick, 9, true);
    boolSetting(m_trigger, 10, false);
    boolSetting(m_comboAssist, 11, false);
    boolSetting(m_inventoryFill, 3, false);
    boolSetting(m_breakBlocks, 4, false);
    boolSetting(m_jitter, 12, false);
    enumSetting(m_randomization, 13);

    addSetting(&m_cps);
    addSetting(&m_blockhit);
    addSetting(&m_blockhitMode);
    addSetting(&m_whitelist);
    addSetting(&m_holdToClick);
    addSetting(&m_trigger);
    addSetting(&m_comboAssist);
    addSetting(&m_inventoryFill);
    addSetting(&m_breakBlocks);
    addSetting(&m_jitter);
    addSetting(&m_randomization);

    m_engine = std::make_unique<ClickEngine>(0, &m_cps, &m_whitelist, &m_holdToClick,
                                             &m_randomization, &m_jitter);
}

// Slot 10, FUN_18001c1f0: jitter easing, then on versions > 0xe zero
// Minecraft.leftClickCounter (0 +0xb8) while no GUI is open and the attack key is held --
// removes the vanilla post-GUI/miss click cooldown.
void AutoClicker::onClientTick(JNIEnv* env) {
    m_engine->jitterStep();
    if (g_game.version <= 0xe) return;
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    if (screen.isNull() && attackKeyHeld(env))
        env->SetIntField(mc.get(), g_api.f(0, 0xb8), 0);
}

// Slot 31, FUN_18001b990: whether this click should also hold right (blockhit).
//   Manual (option 0): sword in hand and the use key held.
//   Auto   (option 1): sword in hand, and one click in three while an entity is pointed at
//                      (Minecraft.pointedEntity, 0 +0x38) -- counter DAT_1802d0690, init 1.
bool AutoClicker::blockhit(JNIEnv* env, ClickEngine& e, jobject mc, jobject player) {
    static int s_cycle = 1;                          // DAT_1802d0690
    const bool autoMode = m_blockhitMode.selected == 1;   // *DAT_1802d70a8 (option value 1)
    if (!m_blockhit.bValue) return false;
    bool b = holdingSword(env, player) && e.type == 0 && (autoMode || useKeyHeld(env));
    if (!autoMode || !b) return b;
    JniRef pointed(env, env->GetObjectField(mc, g_api.f(0, 0x38)));
    if (s_cycle == 1 && !pointed.isNull()) {
        ++s_cycle;
    } else {
        b = false;
        if (s_cycle > 2) s_cycle = 0;
        if (!pointed.isNull()) ++s_cycle;
        else s_cycle = 1;
    }
    return b;
}

// Slot 32, FUN_18001bae0 ("Break blocks"): with no GUI open and the crosshair on a block
// (objectMouseOver 0 +0x40; typeOfHit 13 +0x18 legacy / getType 13 +0x30 modern, compared
// with MovingObjectType.BLOCK, 19 +0x18), hold keyBindAttack down while the attack key is
// held and skip this click pass.
bool AutoClicker::breakBlocks(JNIEnv* env) {
    if (!m_breakBlocks.bValue) return false;
    JniRef mc(env, env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft));
    JniRef screen(env, env->GetObjectField(mc.get(), g_api.f(0, 0x58)));
    if (!screen.isNull()) return false;
    JniRef omo(env, env->GetObjectField(mc.get(), g_api.f(0, 0x40)));
    if (omo.isNull()) return false;
    JniRef block(env, env->GetStaticObjectField(g_api.accClass(19), g_api.f(19, 0x18)));
    JniRef type(env, g_game.version < 0x1a ? env->GetObjectField(omo.get(), g_api.f(13, 0x18))
                                           : env->CallObjectMethod(omo.get(), g_api.m(13, 0x30)));
    if (!env->IsSameObject(type.get(), block.get())) return false;
    if (attackKeyHeld(env)) {
        JniRef gs(env, env->GetObjectField(mc.get(), g_api.f(0, 0x50)));
        JniRef kb(env, env->GetObjectField(gs.get(), g_api.f(22, 0x10)));
        setKeyBindState(env, kb.get(), true);
    }
    return true;
}

} // namespace payload
