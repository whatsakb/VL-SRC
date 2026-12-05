#pragma once
// Shared base of AutoClicker (0x1) and RightClicker (0x13): the "clicker pair at the leaf" of
// the slot 26-32 chain (PayloadModule.h). Reconstructed from LiteDLL.dll.
//
//   slot 2   FUN_180015c60  onEnable  -> start the click thread FUN_180015b60
//   slot 4   FUN_180015cd0  onDisable -> engine.running = 0 (xchg)
//   slot 13  FUN_180015d00  onRenderTickStart -> FUN_180016bd0 (jitter applied to the view)
//   slot 26..32             per-module predicates consulted by the click core FUN_180015150
//
// The module object holds the engine pointer at +0x280 (param_1[0x50]).
#include "../PayloadModule.h"
#include <winsock2.h>   // before windows.h: Bridge.h pulls winsock2 in
#include <windows.h>
#include <atomic>
#include <memory>

namespace payload {

// FUN_18001b090 (alloc 0xa8). Field offsets from the ctor and its users.
struct ClickEngine {
    ClickEngine(int type, Setting* cps, Setting* whitelist, Setting* holdToClick,
                Setting* randomization, Setting* jitter);

    std::atomic<bool> running{false};   // +0x00
    std::atomic<bool> stopped{true};    // +0x01 set by the thread on exit
    int      type;                      // +0x04 0 = left (AutoClicker), 1 = right
    Setting* holdToClick;               // +0x08 bool  "Hold to click"
    Setting* jitter;                    // +0x10 bool  "Jitter"
    Setting* randomization;             // +0x18 enum  "Randomization" (Normal/Extra/Extra+)
    Setting* cps;                       // +0x20 range "CPS"
    Setting* whitelist;                 // +0x28 whitelist "Item whitelist"
    // delay generator state, FUN_1800168a0
    int  burstCount = 0;                // +0x30
    bool inBurst = false;               // +0x34
    int  burstLen = 0;                  // +0x38
    bool dropMode = true;               // +0x3c (ctor writes 1)
    int  counter = 0;                   // +0x40
    int  dropCounter = 0;               // +0x44
    int  dropLen = 0;                   // +0x48
    int  nextDropAt = 0;                // +0x4c
    int  baseDelay = 0;                 // +0x50
    // jitter, FUN_180014fa0 / FUN_180015d10 / FUN_180016bd0
    int  jitterSteps = 0;               // +0x58
    int  jitterLeft = 0;                // +0x5c
    // +0x60 an empty std::list (sentinel + size); no reader found in the clicker paths.
    UINT   downMsg = 0, upMsg = 0;      // +0x88 / +0x8c  WM_LBUTTONDOWN/UP or WM_RBUTTONDOWN/UP
    WPARAM buttonMask = 0;              // +0x90 MK_LBUTTON (1) / MK_RBUTTON (2)
    int  lastSlot = -1;                 // +0x94 inventory fill: last slot clicked
    float jitterX = 0, jitterY = 0;     // +0x98 / +0x9c accumulated view offset
    float jitterDX = 0, jitterDY = 0;   // +0xa0 / +0xa4 target offset of the current shake
    // RECON: the original ctor FUN_18001b090 never writes +0x98..+0xa4 (plain operator new, no
    // memset), so its first jitter step starts from leftover heap bytes; the recon starts at 0.

    bool buttonActive() const;          // FUN_180014ec0
    void press();                       // FUN_180014fa0
    void release();                     // FUN_1800150c0
    int  nextDelay();                   // FUN_1800168a0
    void jitterStep();                  // FUN_180015d10
    void jitterApply(JNIEnv* env);      // FUN_180016bd0
    void inventoryFill(JNIEnv* env, jobject mc, jobject screen);   // FUN_180016350
};

class ClickerBase : public PayloadModule {
public:
    explicit ClickerBase(int id) : PayloadModule(id) {}

    void onEnable() override;                       // slot 2
    void onDisable() override;                      // slot 4
    void onRenderTickStart(JNIEnv* env) override;   // slot 13

    ClickEngine* engine() const { return m_engine.get(); }

    // slot 26..32 (base defaults: FUN_180015ce0 returns 0, FUN_180015cf0 returns false)
    virtual int  startDelay() const { return 0; }                            // 26
    virtual bool suppress(JNIEnv*, jobject /*player*/) { return false; }     // 27
    virtual bool inventoryFillOn() const { return false; }                   // 28
    virtual bool triggerOn() const { return false; }                         // 29
    virtual bool comboAssistOn() const { return false; }                     // 30
    virtual bool blockhit(JNIEnv*, ClickEngine&, jobject /*mc*/, jobject /*player*/) { return false; } // 31
    virtual bool breakBlocks(JNIEnv*) { return false; }                      // 32

protected:
    std::unique_ptr<ClickEngine> m_engine;          // +0x280

private:
    static unsigned long __stdcall threadThunk(void* self);
    void thread();                                  // FUN_180015b60
    void clickOnce(JNIEnv* env, bool& released);    // FUN_180015150
};

// Shared predicates (namespace-level in the original).
bool attackKeyHeld(JNIEnv* env);        // FUN_1800fb510
bool useKeyHeld(JNIEnv* env);           // FUN_1800fb7a0
bool holdingSword(JNIEnv* env, jobject player);                           // FUN_1800fa610
bool itemWhitelisted(JNIEnv* env, jobject player, const Setting& wl);     // FUN_1800fa7f0
void setKeyBindState(JNIEnv* env, jobject keyBinding, bool down);         // FUN_18013b130
void keyBindOnTick(JNIEnv* env, jobject keyBinding);                     // FUN_18013b1f0
int  keyCodeOf(JNIEnv* env, jobject keyBinding);                         // FUN_18013b290
ClickerBase* findClicker(int id);       // the container walk on +0x20c == id

} // namespace payload
