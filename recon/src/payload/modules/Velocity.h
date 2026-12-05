#pragma once
// Payload-side Velocity — see Velocity.cpp for full provenance.
//
// Module object layout recovered from FUN_1800eaeb0 / FUN_1800eb330:
//   +0x278  float  last observed player health (sentinel 0xc479c000 = -999.0f)
//   +0x27c  int    tick countdown (-1 = idle)
//   +0x280  byte   armed flag
//   +0x281  char[0x100]  cached world identity string
//   +0x381  char[0x100]  cached player identity string

#include "../PayloadModule.h"

namespace payload {

class Velocity : public PayloadModule {
public:
    Velocity();

    void onLivingUpdate(JNIEnv* env) override;   // vtable slot 6

private:
    // obj.toString() (java/lang/Object accessor +0x10, registry +0xb8) copied into a 0x100
    // buffer via GetStringUTFLength / GetStringUTFRegion. Used to notice a new world/player.
    void readIdentity(const JniRef& obj, char out[0x100]);

    // The facing test, over every EntityLivingBase in the world other than the player and
    // closer than 6 blocks (Entity +0x108 getDistanceToEntity):
    //   facingTarget = yawDelta(player -> entity) < 50   (player is aiming at someone)
    //   beingFaced   = yawDelta(entity -> player) < 60   (someone is aiming at the player)
    // Both are ORed across all entities.
    struct Facing { bool facingTarget = false; bool beingFaced = false; };
    Facing facing(JNIEnv* env, const JniRef& world, const JniRef& player);

    // --- state ---------------------------------------------------------------------
    float m_lastHealth = -999.0f;   // +0x278 (ctor stores 0xc479c000)
    int   m_counter    = 0;         // +0x27c (registry memsets the object; the ctor leaves it)
    bool  m_armed      = false;     // +0x280
    char  m_worldId[0x100]  = {};   // +0x281
    char  m_playerId[0x100] = {};   // +0x381

    // --- settings ------------------------------------------------------------------
    Setting m_kiteMode;             // bool idx 0
    Setting m_onlyWhileTargeting;   // bool idx 1
    Setting m_horizontal;           // int  idx 0  90
    Setting m_vertical;             // int  idx 1  100
    Setting m_chance;               // int  idx 2  90
    Setting m_kiteHorizontal;       // int  idx 3  120  (child of m_kiteMode)
    Setting m_kiteVertical;         // int  idx 4  120  (child of m_kiteMode)
    Setting m_tickDelay;            // int  idx 5  1
};

} // namespace payload
