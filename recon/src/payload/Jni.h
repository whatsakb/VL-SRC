#pragma once
// Reconstruction of the payload's JNI access layer (LiteDLL.dll).
// Provenance: PAYLOAD_UNDERSTANDING.md sections 15-17.
//
// Every module hook receives (Module* self, JNIEnv* env). Java objects are held in a
// 0x20-byte RAII holder (original vtable 0x1801d4e70: [0] = FUN_180172410 isNull,
// [1] = FUN_180172420 isNotNull) that takes a NewGlobalRef on construction, drops it with
// DeleteGlobalRef, and keeps a live-holder counter (DAT_1802e1c9c, ++ per holder built,
// -- per holder destroyed; only ever read-modify-written, never consumed).

#include <jni.h>
#include <cstdint>

namespace payload {

// 0x20-byte global-ref holder. Layout: [0]=vtable [1]=JNIEnv* [2]=jobject [3]=unused.
class JniRef {
public:
    JniRef() = default;
    // Holder ctor (e.g. 0x180009865..0x1800098ab): the live counter DAT_1802e1c9c is
    // incremented for every holder built, BEFORE the null test; NewGlobalRef (JNI 0xa8) only
    // when the local is non-null. The local ref itself is not deleted.
    JniRef(JNIEnv* env, jobject local) : m_env(env), m_counted(true) {
        ++s_liveRefs;                           // DAT_1802e1c9c (unconditional)
        if (local) m_obj = env->NewGlobalRef(local);
    }
    ~JniRef() { release(); }
    // Takes over a holder another function built and returned (e.g. FUN_1800f7c10 returns its
    // pointed-entity holder, 0x1800f9350): the object is already a global ref; the holder was
    // counted where it was built, which in the recon is here.
    static JniRef adopt(JNIEnv* env, jobject global) {
        JniRef r; r.m_env = env; r.m_counted = true; ++s_liveRefs; r.m_obj = global; return r;
    }

    JniRef(JniRef&& o) noexcept : m_env(o.m_env), m_obj(o.m_obj), m_counted(o.m_counted) {
        o.m_obj = nullptr; o.m_counted = false;
    }
    JniRef& operator=(JniRef&& o) noexcept {
        if (this != &o) {
            release();
            m_env = o.m_env; m_obj = o.m_obj; m_counted = o.m_counted;
            o.m_obj = nullptr; o.m_counted = false;
        }
        return *this;
    }
    JniRef(const JniRef&) = delete;
    JniRef& operator=(const JniRef&) = delete;

    // original: holder->vtable[0](holder) = FUN_180172410 (`[+0x10] == 0`)
    bool isNull() const { return m_obj == nullptr; }

    jobject get() const { return m_obj; }
    JNIEnv* env() const { return m_env; }

    // Drops the global ref only (no counter change).
    void reset() {
        // original guards with IsSameObject(obj, nullptr) (JNI 0xc0) before DeleteGlobalRef (0xb0)
        if (m_obj && !m_env->IsSameObject(m_obj, nullptr)) m_env->DeleteGlobalRef(m_obj);
        m_obj = nullptr;
    }

    static long liveRefs() { return s_liveRefs; }

private:
    // Holder destruction (e.g. 0x18000a28e): the counter is decremented for every holder,
    // whether or not it holds an object, then the global ref is dropped.
    void release() {
        if (m_counted) { --s_liveRefs; m_counted = false; }
        reset();
    }
    JNIEnv* m_env = nullptr;
    jobject m_obj = nullptr;
    bool m_counted = false;                     // built by the (env, local) ctor
    static inline long s_liveRefs = 0;
};

// Cached class/field/method registry. The original keeps a 0x558-byte table built by
// FUN_18000ff80, where a given OFFSET is a stable semantic slot whose class NAME varies by
// Minecraft version. See dumps/payload_decomp/reference/class_table.txt.
//
// Version index (FUN_180025b30): Forge-derived -- ForgeVersion.minorVersion on legacy
// (1.7.10=13, 1.8=14, 1.8.9=15, 1.12.2=23) or the major of ForgeVersion.forgeVersion on
// modern (1.14=28, 1.16.5=36). On the VARIANT B path the payload aborts init when this
// cannot be read. CORRECTED 2026-12-02: that is not "requires Forge" overall -- the chooser
// FUN_180009b20 runs the Forge read (FUN_180025630) only when version-context +0x20 == 0;
// otherwise it builds variant A (reduced registry FUN_18014f900), whose detection also probes
// obfuscated vanilla names ("Laaa;") and the window title ("Minecraft 1." / " Client").
struct GameRegistry {
    int  version = 0;          // ctx+0x50

    // The whole 0x558-byte CLASS table (app+0x38, FUN_18000ff80), indexed by byte offset / 8.
    // The named jclass members below are convenience copies of entries in it.
    jclass    classTable[0x558 / 8] = {};
    jclass    cls(int offset) const { return classTable[offset / 8]; }

    jclass    cMinecraft   = nullptr;   // table +0x28
    jmethodID mGetMinecraft = nullptr;  // +0xd0 getMinecraft / getInstance (static)
    jfieldID  fPlayer      = nullptr;   // +0x18 thePlayer        (VERIFIED)
    jfieldID  fWorld       = nullptr;   // +0x20 theWorld / world  (VERIFIED)

    jclass   cEntityPlayerSP = nullptr; // class table +0x58  EntityPlayerSP / ClientPlayerEntity
    jclass   cOtherPlayerMP  = nullptr; // class table +0xe8  EntityOtherPlayerMP (the "Players" class)

    // Entity accessor (accessor table index 2, class table +0x40 = entity/Entity)
    jfieldID fMotionX           = nullptr; // +0x78 motionX (double, legacy)
    jfieldID fMotionY           = nullptr; // +0x80 motionY
    jfieldID fMotionZ           = nullptr; // +0x88 motionZ
    jfieldID fMotion            = nullptr; // +0xe0 motion (Vec3d, modern path)
    jfieldID fHurtResistantTime = nullptr; // +0x90 hurtResistantTime (int, max 20)
    jfieldID fBoundingBox       = nullptr; // +0x10
    jfieldID fRotationYaw       = nullptr; // +0x38
    jfieldID fRotationPitch     = nullptr; // +0x40
    jfieldID fEntityId          = nullptr; // +0x48

    // EntityLivingBase accessor (accessor index 3, class table +0x48)
    jmethodID mGetHealth = nullptr;        // +0x40 getHealth()  -- a METHOD, not a field
    jmethodID mCanEntityBeSeen = nullptr;  // +0x48 canEntityBeSeen(Entity)

    // World accessor (accessor index 10, class table +0x88 = world/World)
    jfieldID  fLoadedEntityList = nullptr; // +0x10 loadedEntityList (legacy)
    jmethodID mGetEntities      = nullptr; // +0x48 (modern replacement)

    // Minecraft (accessor 0) -- more fields used by Sprint / WTap / the in-game GUI
    jfieldID  fGameSettings  = nullptr;    // +0x50 gameSettings
    jfieldID  fCurrentScreen = nullptr;    // +0x58 currentScreen
    // GameSettings (class table +0x110)
    jfieldID  fKeyBindForward = nullptr;   // +0x30
    jfieldID  fKeyBindSprint  = nullptr;   // +0x48
    // KeyBinding (accessor 9, +0x48 in the table; class table +0x78)
    jclass    cKeyBinding      = nullptr;
    jfieldID  fKeyCode         = nullptr;  // +0x10 keyCode (legacy; modern goes via +0x10 key)
    jmethodID mSetKeyBindState = nullptr;  // +0x28 static setKeyBindState(int, boolean)
    jmethodID mOnTick          = nullptr;  // +0x30 static onTick(int)
    // Entity extras
    jmethodID mGetFlag   = nullptr;        // +0x120 getFlag(int)  (3 = sprinting)
    jmethodID mGetDistanceToEntity = nullptr; // +0x108 getDistanceToEntity(Entity)
    jmethodID mGetName   = nullptr;        // +0x100 getName (legacy String) / +0x118 modern
    jfieldID  fPosX      = nullptr;        // +0x20 posX  (legacy; modern: getPositionVec +0x178)
    jfieldID  fPosZ      = nullptr;        // +0x30 posZ
    jfieldID  fLastTickPosX = nullptr;     // +0x58
    jfieldID  fLastTickPosZ = nullptr;     // +0x68
    // Middle-click friend (message 108) calls Entity +0x118, then accessor 31 (registry +0xf8)
    // +0x10 on the result before stripControlCodes: most likely getDisplayName() and
    // IChatComponent.getUnformattedText(). Names unconfirmed.
    jmethodID mEntityNameText = nullptr;   // Entity +0x118
    jmethodID mTextToString  = nullptr;    // accessor 31 +0x10
    jmethodID mToString = nullptr;         // java/lang/Object +0x10 toString (registry +0xb8)
    // StringUtils (accessor 1, class table +0x30)
    jclass    cStringUtils = nullptr;
    jmethodID mStripControlCodes = nullptr; // +0x10 static
    jfieldID  fOnGround  = nullptr;        // +0xb0 onGround
    // EntityLivingBase extras
    jfieldID  fIsSwingInProgress = nullptr; // +0x10

    // java/lang/Iterable (class table +0x320) and java/util/Iterator (+0x328)
    jmethodID mIterator = nullptr;         // Iterable +0x10
    jmethodID mHasNext  = nullptr;         // Iterator +0x10
    jmethodID mNext     = nullptr;         // Iterator +0x18 (proven by use; the ctor
                                           // registers only "hasNext" as a literal)
};

// Accessors matching the original's per-field helper functions.
double getMotionX(const JniRef& e);   // FUN_18013cdd0
double getMotionY(const JniRef& e);   // FUN_18013cf40
double getMotionZ(const JniRef& e);   // FUN_18013d0c0
void   setMotionX(const JniRef& e, double v);  // FUN_18013d240
void   setMotionY(const JniRef& e, double v);  // FUN_18013d3b0
void   setMotionZ(const JniRef& e, double v);  // FUN_18013d520

// FUN_1800edbb0 -> CallFloatMethodV  (JNI idx 56)
float  callFloatMethod(const JniRef& e, jmethodID m);
// FUN_1800edb80 -> CallBooleanMethodV (idx 38)
bool   callBoolMethod(const JniRef& e, jmethodID m);
// FUN_18000acd0 -> CallObjectMethodV  (idx 35)
jobject callObjectMethod(const JniRef& e, jmethodID m);
// One-argument form, e.g. canEntityBeSeen(player) (Tracers) -- same JNI call, one jobject arg.
bool   callBoolMethod(const JniRef& e, jmethodID m, jobject arg);

// ---------------------------------------------------------------------------------------
// The entity-iteration idiom. Used by ESP, Tracers, AimAssist, both clickers and Velocity's
// targeting test. Fully named from reference/api_map.txt:
//
//   list = world.loadedEntityList            FUN_180143e70 -> World accessor +0x10 (field)
//                                            (version >= 0x1a: method World +0x48 instead)
//   it   = list.iterator()                   java/lang/Iterable  accessor +0x10
//   while (it.hasNext())                     java/util/Iterator  accessor +0x10
//       e = it.next()                        java/util/Iterator  accessor +0x18
//
// IMPORTANT: the two client variants have INDEPENDENT accessor tables, not merely
// different base pointers. Selected by `DAT_1802d6f10 + 0x11`:
//   variant B (== 0): app DAT_1802e1cb0, Iterator at table +0x248, hasNext +0x10, next +0x18
//   variant A (else): app DAT_1802e1bb0, Iterator at table +0x50,  hasNext +0x18, next +0x20
// This reconstruction assumes variant B.
//
// Each yielded entity is wrapped in the standard global-ref holder, as is the list itself.
// The list getter FUN_180143e70 branches on the version (DAT_1802d6f50): >= 0x1a ->
// CallObjectMethod(world, World accessor +0x48) (0x180143e96..0x180143ea6, no arguments);
// else GetObjectField(world, World accessor +0x10) (0x180143f00..0x180143f0f).
// The isNull() early-outs are recon guards: the inlined callers (e.g. 0x1800dc46b) call
// iterator() on the list without testing it.
extern GameRegistry g_game;

template <typename F>
void forEachEntity(JNIEnv* env, const JniRef& world, F&& body) {
    JniRef list(env, g_game.version >= 0x1a
                         ? env->CallObjectMethod(world.get(), g_game.mGetEntities)
                         : env->GetObjectField(world.get(), g_game.fLoadedEntityList));
    if (list.isNull()) return;
    JniRef it(env, env->CallObjectMethod(list.get(), g_game.mIterator));
    if (it.isNull()) return;
    while (env->CallBooleanMethod(it.get(), g_game.mHasNext)) {
        JniRef e(env, env->CallObjectMethod(it.get(), g_game.mNext));
        if (!e.isNull()) body(e);
    }
}

} // namespace payload
