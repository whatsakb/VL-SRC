#pragma once
// Module 0xa = Nametags. Ctor FUN_180029250 (one ~660 KB unrolled initialiser,
// 0x180029250-0x1800ce288); vtable 0x1801da938 (lea at 0x18002927e), 26 slots:
//   slot 1  onEnableJni       FUN_1800d6650  enchantment-id list (once)
//   slot 7  onRender3D        FUN_1800d2c50  legacy nametag drawing (RenderWorldLast, < 0x23)
//   slot 10 onClientTick      FUN_1800d6960  drops the entity records when the world is gone
//   slot 19 onRenderLiving    FUN_1800cf260  cancel vanilla tag (< 0x23) / draw (>= 0x23)
//   slot 20 onRenderOverlay2D FUN_1800ce390  ImGui pass over +0x2a8 (never filled: dead)
//   slot 25 dtor              FUN_1800ce290  frees the vectors at +0x278 and +0x290
// The settings are GLOBALS (DAT_1802e83c0..DAT_1802e8428), the instance is DAT_1802e8430.
#include "../PayloadModule.h"
#include <memory>
#include <string>
#include <vector>

namespace payload {

class Nametags : public PayloadModule {
public:
    Nametags();
    void onEnableJni(JNIEnv* env) override;                    // slot 1
    void onRender3D(JNIEnv* env, void* ctx) override;          // slot 7
    void onClientTick(JNIEnv* env) override;                   // slot 10
    void onRenderLiving(JNIEnv* env, jobject event) override;  // slot 19
    void onRenderOverlay2D(JNIEnv* env) override;              // slot 20

    // FUN_1800cec40: does the module draw a tag for this entity?
    bool passesFilter(JNIEnv* env, jobject entity) const;

private:
    // Built at 0x1800cdbae.. in this order (per-type idx, default). Exe names from
    // FUN_1401798c0 (recon/src/modules/visual/Nametags.cpp), 12/12 on type, idx, default.
    Setting m_invisibles;  // bool 0  f  DAT_1802e83c8  "Invisibles"
    Setting m_health;      // bool 1  f  DAT_1802e83d0  "Health"
    Setting m_display;     // enum 9     DAT_1802e83d8  "Display" {Text=0 (83e0), Graphical=1 (83e8)}
    Setting m_absorbtion;  // bool 8  f  DAT_1802e83f0  "Absorbtion"
    Setting m_distance;    // bool 2  f  DAT_1802e83f8  "Distance"
    Setting m_players;     // bool 3  T  DAT_1802e8400  "Players"
    Setting m_mobs;        // bool 4  f  DAT_1802e8408  "Mobs"
    Setting m_animals;     // bool 5  f  DAT_1802e8410  "Animals"
    Setting m_equipment;   // bool 6  f  DAT_1802e8418  "Equipment"
    Setting m_overlayMode; // bool 7  f  DAT_1802e8420  "Overlay mode"
    Setting m_autoScale;   // bool 10 T  DAT_1802e8428  "Auto scale"
    Setting m_size;        // int 0 100  DAT_1802e83c0  "Size"
    static constexpr int kOptText = 0, kOptGraphical = 1;

    // FUN_1800d6650 fills this once (global vector DAT_1802e26a8, 4-byte ints): the
    // enchantment ids whose first letter + level are printed next to equipment.
    static std::vector<int> s_enchantIds;

public:
    // One entry of the +0x278 vector: a malloc(0x430) block, built by FUN_1800cee10 while
    // Overlay mode is on, read by overlay message 1001 (FUN_18015bd40).
    struct OverlayRec {
        int    entityId = 0;     // +0x00 Entity.entityId (acc 2 +0x48)
        int    missed   = 0;     // +0x04 frames not seen (FUN_1800cf080; > 20 -> dropped)
        double dist     = 0;     // +0x08 player.getDistanceToEntity(e)
        double x = 0, y = 0, z = 0; // +0x10..+0x20 interpolated position - render position
                                    //   (y: + entity height + 0.5)
        bool   seen     = false; // +0x28 set by FUN_1800cee10, cleared by FUN_1800cf080
        std::vector<int> text;   // +0x2c length, +0x30 UTF-16 code units (one int each)
    };

private:
    // The per-entity tag body shared by slot 7 and slot 19 (ms = the RenderNameplateEvent's
    // MatrixStack, read once by slot 19 on >= 0x23; null from slot 7). rel = interpolated
    // position - render position.
    void drawTag(JNIEnv* env, jobject mc, jobject player, jobject e, const double rel[3],
                 double dist, float partialTicks, const double renderPos[3], jobject ms);
    // FUN_1800d2c50 Equipment block (< 0x23) and its enchantment labels.
    void drawEquipment(JNIEnv* env, jobject mc, jobject e, jobject font);
    void drawEnchantLabels(JNIEnv* env, jobject font, jobject stack, int x);

    // slot 7 helpers (FUN_1800cee10 / FUN_1800cf080).
    void upsertRecord(JNIEnv* env, jobject player, jobject e, const std::wstring& text,
                      float partialTicks, const double renderPos[3]);
    void pruneRecords();

    std::vector<std::unique_ptr<OverlayRec>> m_records;   // +0x278 (slot 10 / dtor free it)
    std::vector<std::unique_ptr<OverlayRec>> m_dropped;   // +0x290, freed at the next slot 7
    // +0x2a8, entries at +0x2b0 (0x390 bytes each). Read by slot 20 only; no code in the
    // binary ever raises it (see Nametags.cpp), so it stays 0.
    int m_overlayCount = 0;

    friend std::vector<int> nametagsOverlayWords();
};

// FUN_18015bd40 -- overlay message 1001 reply for the Nametags instance (DAT_1802e8430):
//   {W = total word count incl. itself, then per +0x278 entry: entityId, (int)(x*1000),
//    (int)(y*1000), (int)(z*1000), (int)dist, k, k UTF-16 code units}.
// Installed as g_overlay[1] by the Nametags ctor.
std::vector<int> nametagsOverlayWords();

} // namespace payload
