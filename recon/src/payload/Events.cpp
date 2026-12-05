// See Events.h.
#include "Trace.h"
#include "Events.h"
#include "Api.h"
#include "Bridge.h"
#include "PayloadModule.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <mutex>
#include <vector>
#include <GL/gl.h>

namespace payload {

static const unsigned char kListenerTemplate[] = {
#include "generated/ListenerClass.inc"
};

namespace {

using Callback = void (*)(JNIEnv*, jobject event);

struct Binding { jclass eventClass; Callback cb; };
std::vector<Binding> g_bindings;           // DAT_1802e36d8 (map: event class -> callback)
// NOTE: recon guard. The original clears its std::map at teardown while the game thread may
// be inside FUN_180101670 reading it; the recon serialises the two. Recursive, because
// FUN_180101670 itself takes no lock: a callback that posts another Forge event on the same
// thread re-enters nativeInvoke, which a plain std::mutex would turn into a crash (R2_infra M3).
std::recursive_mutex g_bindingsLock;

// Teardown state kept by FUN_180100390 / FUN_180102060 on the events object
struct Registered { jobject listenerList; int busId; };
std::vector<Registered> g_registered;      // +0xb0 (map: NewGlobalRef(ListenerList) -> bus id)
jobject   g_listener = nullptr;            // +0xc0 (global ref to the listener instance)
jclass    g_listenerCls = nullptr;         // +0xa0 (global ref to the defined class)
jmethodID g_unregister = nullptr;          // +0x100 ListenerList.unregister(I, IEventListener)
jmethodID g_getListeners = nullptr;        // +0x120 ListenerList.getListeners(I)

// Bus state resolved by FUN_180100390 (variant B app + 0x..)
struct Bus {
    jfieldID entityLiving = nullptr;      // LivingUpdateEvent.entityLiving       (+0x80)
    jfieldID phase = nullptr;             // TickEvent.phase                      (+0x88)
    jobject  phaseStart = nullptr;        // TickEvent$Phase.START                (+0x90)
    jfieldID tickPlayer = nullptr;        // PlayerTickEvent.player               (+0x80)
    jfieldID overlayType = nullptr;       // RenderGameOverlayEvent.type          (+0x68)
    jobject  elementAll = nullptr;        // RenderGameOverlayEvent$ElementType.ALL (+0x70)
} g_bus;

jobject localPlayer(JNIEnv* env) {
    jobject mc = env->CallStaticObjectMethod(g_game.cMinecraft, g_game.mGetMinecraft);
    if (!mc) return nullptr;
    jobject p = env->GetObjectField(mc, g_game.fPlayer);
    env->DeleteLocalRef(mc);
    return p;
}

bool isStart(JNIEnv* env, jobject event) {
    jobject ph = env->GetObjectField(event, g_bus.phase);
    const bool s = ph && env->IsSameObject(ph, g_bus.phaseStart);
    if (ph) env->DeleteLocalRef(ph);
    return s;
}

template <class F> void forEnabled(F f) {
    for (PayloadModule* m : g_modules) if (m->enabled()) f(m);
}

// --- per-event callbacks (variant B) ------------------------------------------------------
// FUN_180100fa0 / FUN_180101640 -> FUN_180100140: slot 5
void onMouse(JNIEnv* env, jobject) { forEnabled([&](PayloadModule* m) { m->onMouseEvent(env); }); }

// FUN_180100fe0: only when event.entityLiving is the local player -> FUN_180100190: slot 6
void onLivingUpdate(JNIEnv* env, jobject event) {
    jobject p = localPlayer(env);
    jobject e = env->GetObjectField(event, g_bus.entityLiving);
    if (p && e && env->IsSameObject(p, e)) {
        forEnabled([&](PayloadModule* m) { m->onLivingUpdate(env); });
    }
    if (e) env->DeleteLocalRef(e);
    if (p) env->DeleteLocalRef(p);
}

// FUN_180101100 -> container vtable[1] FUN_180029090: slot 7 (env, event) on every enabled
// module, then glColor4f(1,1,1,1) (tail jump at 0x1800290fa).
void onRenderWorldLast(JNIEnv* env, jobject event) {
    forEnabled([&](PayloadModule* m) { m->onRender3D(env, event); });
    glColor4f(1.f, 1.f, 1.f, 1.f);
}

// FUN_180101140 -> FUN_180100330: slot 19 (RenderLivingEvent$Specials$Pre below 0x23)
void onRenderLiving(JNIEnv* env, jobject event) {
    forEnabled([&](PayloadModule* m) { m->onRenderLiving(env, event); });
}

// FUN_1801014c0: phase START -> slot 10, else slot 11
void onClientTick(JNIEnv* env, jobject event) {
    if (isStart(env, event)) forEnabled([&](PayloadModule* m) { m->onClientTick(env); });
    else                     forEnabled([&](PayloadModule* m) { m->onClientTick2(env); });
}

// FUN_180101170: START and event.player == local player -> slot 12
void onPlayerTick(JNIEnv* env, jobject event) {
    if (!isStart(env, event)) return;
    jobject p = localPlayer(env);
    jobject tp = env->GetObjectField(event, g_bus.tickPlayer);
    if (p && tp && env->IsSameObject(p, tp))
        forEnabled([&](PayloadModule* m) { m->onPlayerTick(env, event); });
    if (tp) env->DeleteLocalRef(tp);
    if (p) env->DeleteLocalRef(p);
}

// FUN_180101320: only while a player exists (FUN_180172420); START -> container vtable[2]
// FUN_180029110 (slot 13); END -> 14. (Variant A's container has FUN_18014fcd0 there, which
// refreshes a render snapshot first; variant B's render hooks fill the camera themselves.)
void onRenderTick(JNIEnv* env, jobject event) {
    jobject p = localPlayer(env);
    if (!p) return;
    env->DeleteLocalRef(p);
    if (isStart(env, event)) forEnabled([&](PayloadModule* m) { m->onRenderTickStart(env); });
    else                     forEnabled([&](PayloadModule* m) { m->onRenderTick(env); });
}

// FUN_180101590: RenderGameOverlayEvent$Post with type == ALL -> FUN_180028e20: slot 20.
// The original brackets it with glTranslated(0, -modelview[13], 0) / back only when
// DAT_1802d6f01 (= ctx+0x54, the vanilla/JVMTI launcher mode), which the recon never runs.
void onOverlayPost(JNIEnv* env, jobject event) {
    jobject t = env->GetObjectField(event, g_bus.overlayType);
    const bool all = t && env->IsSameObject(t, g_bus.elementAll);
    if (t) env->DeleteLocalRef(t);
    if (!all) return;
    forEnabled([&](PayloadModule* m) { m->onRenderOverlay2D(env); });
}

// FUN_180101670: the native IEventListener.invoke.
// UNSURE: 0x1801016a6 -- the original's map key (also built at 0x1801021b3 from the probe
// instance) is the raw qword at oop+8: the klass word, plus with compressed class pointers
// the 4 bytes after it (first packed field or padding). The recon matches the exact class;
// whether the upper half ever differs between the probe instance and a live event depends on
// the JVM's field layout and cannot be settled statically.
void JNICALL nativeInvoke(JNIEnv* env, jobject, jobject event) {
    if (!event) return;
#ifdef VAPE_TRACE
    static volatile long traced = 0;
    if (traced < 3) { ++traced; VTRACE("nativeInvoke event"); }
#endif
    jclass k = env->GetObjectClass(event);
    std::lock_guard<std::recursive_mutex> lock(g_bindingsLock);
    for (const Binding& b : g_bindings) {
        if (env->IsSameObject(k, b.eventClass)) { b.cb(env, event); break; }
    }
    env->DeleteLocalRef(k);
}

// FUN_180014860-style constant-pool rewrite: replace a prefix in every CONSTANT_Utf8.
std::vector<unsigned char> patchUtf8(const unsigned char* src, size_t n,
                                     const std::string& from, const std::string& to) {
    std::vector<unsigned char> out(src, src + 10);
    size_t o = 8;
    const unsigned count = (src[o] << 8) | src[o + 1];
    o += 2;
    for (unsigned i = 1; i < count; ++i) {
        const unsigned char tag = src[o];
        size_t len = 0;
        switch (tag) {
        case 1: {
            const unsigned l = (src[o + 1] << 8) | src[o + 2];
            std::string s(reinterpret_cast<const char*>(src + o + 3), l);
            for (size_t p; (p = s.find(from)) != std::string::npos; ) s.replace(p, from.size(), to);
            out.push_back(1);
            out.push_back(static_cast<unsigned char>(s.size() >> 8));
            out.push_back(static_cast<unsigned char>(s.size()));
            out.insert(out.end(), s.begin(), s.end());
            o += 3 + l;
            continue;
        }
        case 3: case 4: len = 5; break;
        case 5: case 6: len = 9; ++i; break;
        case 7: case 8: case 16: case 19: case 20: len = 3; break;
        case 15: len = 4; break;
        default: len = 5; break;   // 9 10 11 12 17 18
        }
        out.insert(out.end(), src + o, src + o + len);
        o += len;
    }
    out.insert(out.end(), src + o, src + n);
    return out;
}

jobject staticObj(JNIEnv* env, jclass k, const char* name, const std::string& sig) {
    jfieldID f = env->GetStaticFieldID(k, name, sig.c_str());
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    jobject o = env->GetStaticObjectField(k, f);
    return o ? env->NewGlobalRef(o) : nullptr;
}

jfieldID field(JNIEnv* env, jclass k, const char* name, const std::string& sig) {
    if (!k) return nullptr;
    jfieldID f = env->GetFieldID(k, name, sig.c_str());
    if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
    return f;
}

} // namespace

bool installEvents(JNIEnv* env) {
    const int v = g_api.version();
    // FUN_180100390: bus package per version
    const std::string bus = v == 0xd ? "cpw/mods/fml/common/eventhandler/"
                          : v < 0x1a ? "net/minecraftforge/fml/common/eventhandler/"
                                     : "net/minecraftforge/eventbus/";
    const std::string api = v < 0x1a ? bus : bus + "api/";
    const std::string tick = v == 0xd ? "cpw/mods/fml/common/gameevent/TickEvent"
                           : v < 0x1a ? "net/minecraftforge/fml/common/gameevent/TickEvent"
                                      : "net/minecraftforge/event/TickEvent";
    auto load = [&](const std::string& n) { return g_api.loadGameClass(env, n.c_str()); };

    jclass cListenerList = load(bus + "ListenerList");
    jclass cPriority = load(api + "EventPriority");
    jclass cEvent = load(api + "Event");
    if (!cListenerList || !cPriority || !cEvent) return false;
    jmethodID getListenerList = env->GetMethodID(cEvent, "getListenerList",
                                                 ("()L" + bus + "ListenerList;").c_str());
    jmethodID reg = env->GetMethodID(cListenerList, "register",
        ("(IL" + api + "EventPriority;L" + api + "IEventListener;)V").c_str());
    jobject highest = staticObj(env, cPriority, "HIGHEST", "L" + api + "EventPriority;");
    if (env->ExceptionCheck()) env->ExceptionClear();
    g_unregister = env->GetMethodID(cListenerList, "unregister",
        ("(IL" + api + "IEventListener;)V").c_str());
    g_getListeners = env->GetMethodID(cListenerList, "getListeners",
        ("(I)[L" + api + "IEventListener;").c_str());
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (!getListenerList || !reg || !highest) return false;

    // FUN_180101700: the listener class
    std::vector<unsigned char> bytes(kListenerTemplate, kListenerTemplate + sizeof kListenerTemplate);
    if (v < 0x1a) bytes = patchUtf8(kListenerTemplate, sizeof kListenerTemplate,
                                    "net/minecraftforge/eventbus/api/", api);
    // FUN_180101700 0x180101724: DefineClass's loader is ctx+8 (the loader Api found, r8 of
    // DefineClass at 0x180101791).
    jobject loaderObj = g_api.loader();
    if (!loaderObj) {   // recon guard: ctx+8 unset -> the loader that loaded Minecraft
        jclass cc = env->FindClass("java/lang/Class");
        jmethodID gcl = env->GetMethodID(cc, "getClassLoader", "()Ljava/lang/ClassLoader;");
        loaderObj = env->CallObjectMethod(g_game.cMinecraft, gcl);
    }
    jclass listenerCls = env->DefineClass("a", loaderObj, reinterpret_cast<const jbyte*>(bytes.data()),
                                          static_cast<jsize>(bytes.size()));
    if (env->ExceptionCheck() || !listenerCls) {
        // NOTE: recon deviation. On a second injection into the same JVM the class from the
        // first session is still defined in this loader (LinkageError: duplicate class). The
        // original sidesteps that below 0x1a with its random class name (not rebuilt, see
        // Events.h); the recon reuses the existing class -- removeEvents unregistered its
        // native -- and binds the native again below.
        env->ExceptionClear();
        jclass cl = env->FindClass("java/lang/ClassLoader");
        jmethodID findLoaded = cl ? env->GetMethodID(cl, "findLoadedClass",
                                                      "(Ljava/lang/String;)Ljava/lang/Class;")
                                  : nullptr;
        jstring nm = env->NewStringUTF("a");
        listenerCls = findLoaded && loaderObj
            ? static_cast<jclass>(env->CallObjectMethod(loaderObj, findLoaded, nm)) : nullptr;
        env->DeleteLocalRef(nm);
        if (env->ExceptionCheck() || !listenerCls) { env->ExceptionClear(); return false; }
    }
    const std::string invSig = "(L" + api + "Event;)V";
    JNINativeMethod nm{const_cast<char*>("invoke"), const_cast<char*>(invSig.c_str()),
                       reinterpret_cast<void*>(&nativeInvoke)};
    if (env->RegisterNatives(listenerCls, &nm, 1) != 0) { env->ExceptionClear(); return false; }
    jmethodID ctor = env->GetMethodID(listenerCls, "<init>", "()V");
    jobject listener = env->NewGlobalRef(env->NewObject(listenerCls, ctor));
    g_listener = listener;
    g_listenerCls = static_cast<jclass>(env->NewGlobalRef(listenerCls));

    // Bus ids (FUN_180101d90): FORGE bus = 1 on 0xe, else 0; FML bus (tick events) = 3 on 0xd.
    const int forgeBus = v == 0xe ? 1 : 0;
    const int fmlBus = v == 0xd ? 3 : 0;

    // FUN_180102060
    auto hook = [&](const std::string& eventName, int busId, Callback cb) {
        jclass k = load(eventName);
        if (!k) return;
        jmethodID c0 = env->GetMethodID(k, "<init>", "()V");
        if (env->ExceptionCheck() || !c0) { env->ExceptionClear(); return; }
        jobject inst = env->NewObject(k, c0);
        if (env->ExceptionCheck() || !inst) { env->ExceptionClear(); return; }
        jobject ll = env->CallObjectMethod(inst, getListenerList);
        if (env->ExceptionCheck() || !ll) { env->ExceptionClear(); return; }
        env->CallVoidMethod(ll, reg, busId, highest, listener);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
        {
            std::lock_guard<std::recursive_mutex> lock(g_bindingsLock);
            g_bindings.push_back({static_cast<jclass>(env->NewGlobalRef(k)), cb});
        }
        // getListeners(busId) right after register (result dropped): rebuilds Forge's cached
        // listener array; then map[NewGlobalRef(ll)] = busId for the teardown.
        if (g_getListeners) {
            jobject arr = env->CallObjectMethod(ll, g_getListeners, busId);
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (arr) env->DeleteLocalRef(arr);
        }
        g_registered.push_back({env->NewGlobalRef(ll), busId});
    };

    const std::string ev = "net/minecraftforge/client/event/";
    const std::string living = v < 0x1a ? "Lnet/minecraft/entity/EntityLivingBase;"
                                        : "Lnet/minecraft/entity/LivingEntity;";
    const std::string player = v < 0x1a ? "Lnet/minecraft/entity/player/EntityPlayer;"
                                        : "Lnet/minecraft/entity/player/PlayerEntity;";
    g_bus.entityLiving = field(env, load("net/minecraftforge/event/entity/living/LivingEvent"),
                               "entityLiving", living);
    jclass cTick = load(tick);
    jclass cPhase = load(tick + "$Phase");
    g_bus.phase = field(env, cTick, "phase", "L" + tick + "$Phase;");
    g_bus.phaseStart = cPhase ? staticObj(env, cPhase, "START", "L" + tick + "$Phase;") : nullptr;
    g_bus.tickPlayer = field(env, load(tick + "$PlayerTickEvent"), "player", player);
    jclass cOverlay = load(ev + "RenderGameOverlayEvent");
    jclass cElem = load(ev + "RenderGameOverlayEvent$ElementType");
    g_bus.overlayType = field(env, cOverlay, "type", "L" + ev + "RenderGameOverlayEvent$ElementType;");
    g_bus.elementAll = cElem ? staticObj(env, cElem, "ALL", "L" + ev + "RenderGameOverlayEvent$ElementType;")
                             : nullptr;

    // FUN_180101d90 registration order
    if (v < 0x1a) hook(ev + "MouseEvent", forgeBus, &onMouse);
    if (v > 0x22) hook(ev + "InputEvent$ClickInputEvent", forgeBus, &onMouse);
    hook("net/minecraftforge/event/entity/living/LivingEvent$LivingUpdateEvent", forgeBus, &onLivingUpdate);
    hook(ev + "RenderWorldLastEvent", forgeBus, &onRenderWorldLast);
    // FUN_180100390 0x18010097d: RenderNameplateEvent only when DAT_1802d6f50 >= 0x23 (with
    // ClickInputEvent); every lower version -- 0x1a..0x22 included -- registers
    // RenderLivingEvent$Specials$Pre at +0x20. (The variant B app only builds this object
    // below 0x23, so the RenderNameplateEvent branch is unreachable there.)
    hook(v >= 0x23 ? ev + "RenderNameplateEvent" : ev + "RenderLivingEvent$Specials$Pre",
         forgeBus, &onRenderLiving);
    hook(tick + "$ClientTickEvent", fmlBus, &onClientTick);
    hook(tick + "$PlayerTickEvent", fmlBus, &onPlayerTick);
    hook(tick + "$RenderTickEvent", fmlBus, &onRenderTick);
    hook(ev + "RenderGameOverlayEvent$Post", forgeBus, &onOverlayPost);
    return !g_bindings.empty();
}

// FUN_1801023b0 (events vtable[1] FUN_1801024f0, reached from the app destructor
// FUN_180171e70 when ctx+0x54 is clear): drop the callback map, unregister the listener from
// every ListenerList it joined, then detach the native and release the refs. Without this,
// Forge keeps invoking a native whose code has been unmapped by FreeLibrary.
void removeEvents(JNIEnv* env) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_bindingsLock);         // FUN_180102620(&DAT_1802e36d8)
        for (const Binding& b : g_bindings) env->DeleteGlobalRef(b.eventClass);
        g_bindings.clear();
    }
    if (g_listenerCls) {
        for (const Registered& r : g_registered) {                // FUN_180102260
            if (g_unregister) env->CallVoidMethod(r.listenerList, g_unregister, r.busId, g_listener);
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (g_getListeners) {
                jobject arr = env->CallObjectMethod(r.listenerList, g_getListeners, r.busId);
                if (env->ExceptionCheck()) env->ExceptionClear();
                if (arr) env->DeleteLocalRef(arr);
            }
            env->DeleteGlobalRef(r.listenerList);
        }
        g_registered.clear();
        if (g_listener) env->DeleteGlobalRef(g_listener);
        g_listener = nullptr;
        // < 0x1a the original removes its lwjgl detour (FUN_1801037f0) instead; the recon uses
        // the native method on every version, so it always unregisters it.
        env->UnregisterNatives(g_listenerCls);
        if (env->ExceptionCheck()) env->ExceptionClear();
        // FUN_180134bd0(class): two jvm.dll internals located by byte pattern
        // (DAT_1801dcfa0 / DAT_1801dd0c0) applied to the defined class -- part of the existing
        // class-hiding anti-detection; documented, not rebuilt.
        env->DeleteGlobalRef(g_listenerCls);
        g_listenerCls = nullptr;
    }
    // the remaining DeleteGlobalRef/DeleteLocalRef of +200/+0xd0/+0xd8/+0x110 (bus class refs)
    // have no counterpart: the recon holds those as locals.
}

} // namespace payload
