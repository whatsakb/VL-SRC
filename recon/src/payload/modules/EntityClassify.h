#pragma once
// The shared entity classification taxonomy, recovered from the payload's two classifier
// helpers. This is the piece that gates every entity-visual module.
//
//   Tracers: FUN_1800e90f0(entity, player, &r, &g, &b, &a) -> char (0 = skip, 1 = draw)
//   ESP:     FUN_1800217d0(...)  -- same taxonomy (both test EntityGhast 0x258); ESP also
//            returns a separate fill colour and the outline rainbow/hue
//
// Both resolve classes through the CLASS table (`app+0x38`) with `IsInstanceOf`
// (JNIEnv +0x100, idx 32) and both read their module's own toggle + colour settings.
// Provenance: PAYLOAD_UNDERSTANDING.md section 21.

#include "Jni.h"

namespace payload {

// Class-table offsets, with their legacy / modern spellings.
enum ClassSlot {
    kOtherPlayer = 0xe8,   // EntityOtherPlayerMP   / RemoteClientPlayerEntity
    kAnimal      = 0x238,  // EntityAnimal          / AnimalEntity
    kCreature    = 0x240,  // EntityCreature        / CreatureEntity
    kMob         = 0x248,  // EntityMob             / MobEntity
    kSlime       = 0x250,  // EntitySlime           / SlimeEntity
    kGhast       = 0x258,  // EntityGhast           / GhastEntity      (ESP and Tracers)
    kDragon      = 0x260,  // EntityDragon          / EnderDragonEntity
};

enum class EntityKind { Skip, Player, Mob, Animal };

// The classification order both helpers implement:
//
//   1. IsSameObject(entity, mc.thePlayer)  -> SKIP self
//   2. if (!invisibles) and Entity.getFlag(5) -> SKIP
//        Entity accessor +0x120 = getFlag; flag 5 is the vanilla INVISIBLE flag.
//        This is where the "Invisibles" setting is consumed in BOTH modules.
//   3. Players : IsInstanceOf(kOtherPlayer)
//      Mobs    : IsInstanceOf(kMob | kSlime | kDragon | kGhast)
//      Animals : IsInstanceOf(kAnimal | kCreature) and NOT a mob
//   4. the matching colour setting supplies the draw colour; an unmatched entity is SKIPped
//
// NOTE the Players class is `EntityOtherPlayerMP`, i.e. OTHER players only -- so self is
// excluded twice over, by class and by the IsSameObject check.
EntityKind classifyEntity(JNIEnv* env, const JniRef& entity, const JniRef& player,
                          bool invisibles, bool players, bool mobs, bool animals);
// Tracers' FUN_1800e90f0 form: takes mc and re-fetches the player (acc 0 +0x18) on every call
// (0x1800e913e), then classifies exactly as classifyEntity.
EntityKind classifyEntityMc(JNIEnv* env, const JniRef& entity, jobject mc,
                            bool invisibles, bool players, bool mobs, bool animals);

// Colour settings store HSVA as four floats on the setting object:
//   +0x22c hue   +0x230 saturation   +0x234 value   +0x238 alpha
// matching the exe's addColor(name, idx, h, s, v, a). FUN_1800f0a90 converts HSV -> RGB.
struct Hsva { float h, s, v, a; };
Hsva  readColor(const Setting& colorSetting);
void  hsvToRgb(float h, float s, float v, float& r, float& g, float& b);  // FUN_1800f0a90

} // namespace payload
