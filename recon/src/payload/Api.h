#pragma once
// The payload's Java binding layer, rebuilt from the binary:
//   * version context + class loader  -- FUN_180024bb0 / FUN_180025150 / FUN_180025b30
//   * class table (app+0x38, 0x558 B)  -- FUN_18000ff80, data in generated/ClassTable.inc
//   * accessor table (app+0x40, 0x380 B) -- FUN_180104ef0 + its accessor ctors, data in
//     generated/ApiTable.inc (regenerate with dumps/payload_decomp/reference/ctortable.py,
//     which emulates the original builder and reads every lookup's exact descriptor)
// Hooks in the original read *(*(app+0x40) + idx*8) + slot; here g_api.m(idx, slot) /
// g_api.f(idx, slot) return the same id.
//
// Member lookups are the original chain, translated: the descriptor the payload builds
// itself (FUN_180106300 from the type records' +0x40), FUN_180136000 -> FUN_180026940
// (FUN_180026c60 on a deobfuscated client, JVMTI name+signature match when the JVMTI env is
// cached, else GetMethodID / GetStaticMethodID) for methods, FUN_180135d60 -> FUN_180026f90
// for fields (dumps/asm_verify/BIND_literal.md).
#include "Jni.h"
#include <map>
#include <string>
#include <vector>

namespace payload {

class Connection;
namespace mapping { struct LauncherFlags; }

enum class ApiKind { M, SM, F, SF };

using Has = bool (*)(int classOff);   // class-table entry found (FUN_1800116e0 non-null)

// One lookup an accessor ctor makes, in the original's order (generated/ApiTable.inc).
struct ApiEntry {
    int acc; const char* ctor; int cls; int slot; ApiKind kind;
    const char* name;    // the spelling the binary passes on this path
    const char* ret;     // type token: B C D F I J S Z V, @NN class-table entry, [@NN its
                         // array, or a literal L...; descriptor (field: the field's type)
    const char* params;  // comma list of type tokens, nullptr for fields
    char obf;            // 1 / V / G / 0 (Mapping.h)
    // the ctor / builder branch condition under which the original makes this lookup
    // (v version, V vanilla ctx+0x54, D deobf client ctx+0x21, has = class-table entry found)
    bool (*when)(int v, bool V, bool D, Has has);
    int accCls;          // the ctor's own class (param_1[1])
};

struct ClassEntry { int off; const char* name; bool javaClass; };

class Api {
public:
    static constexpr int kAccessors = 0x380 / 8;   // 112
    static constexpr int kSlots     = 0x200 / 8;   // highest slot seen is 0x1b0

    // FUN_180024bb0 (+ FUN_180025b30): launcher class loader and the Forge version. Runs
    // before the connection. The mode is chosen by three class probes, not by which launcher
    // is present (see Api.cpp): a probe found + no launcher loader class -> obfuscated
    // vanilla (ctx+0x54); no probe found + Minecraft in the JVMTI class list -> the
    // "deobfuscated client" path (ctx+0x54 / +0x21 / +0x55); otherwise Forge. The original
    // always returns 1 (0x18002512b).
    bool init(JNIEnv* env);
    bool vanilla() const { return m_vanilla; }            // ctx+0x54
    bool deobfVanilla() const { return m_deobfVanilla; }  // ctx+0x21 (and DAT_1802d6f10+0x13)
    // FUN_180025630 stores the window-title version at ctx+0x50 in vanilla mode; every
    // later FUN_180025b30 returns it.
    void setVersion(int v) { m_version = v; }
    void setVanilla(bool v) { m_vanilla = v; }           // ctx+0x54 (FUN_180025630 window path)
    // class record +8: the name the class was resolved by (the runtime name in vanilla).
    const char* runtimeName(int off) const { return m_runtimeNames[off / 8].c_str(); }

    // FUN_180171580 head, after the handshake: class table FUN_18000ff80, then the accessor
    // table FUN_180104ef0 built twice around 200 -- request pass, receive pass -- so flagged
    // lookups bind with the runtime names the exe supplies (Mapping.h wire contract).
    void bindTables(JNIEnv* env, Connection& main, mapping::LauncherFlags& flags);

    bool forgeClassFound() const { return m_forgeClassFound; }
    int  version() const { return m_version; }        // FUN_180025b30, ctx+0x50
    jobject loader() const { return m_loader; }       // ctx+0x08: the game class loader (global ref)
    // FUN_180025c80 -> FUN_180027310: the map filled at the top of FUN_180024bb0, value =
    // a pair of strings; the FIRST is returned and sent in the handshake. An unknown number
    // inserts an empty pair (null first string); "Unsupported" only when ctx+0x20 != 0.
    const char* versionName() const;
    bool modern()  const { return m_modlauncher; }    // ctx+0x56

    jclass      cls(int off) const { return m_classes[off / 8]; }
    const char* className(int off) const { return m_classNames[off / 8].c_str(); }
    jmethodID   m(int acc, int slot) const { return static_cast<jmethodID>(m_ids[acc][slot / 8]); }
    jfieldID    f(int acc, int slot) const { return static_cast<jfieldID>(m_ids[acc][slot / 8]); }
    jclass      accClass(int acc) const { return m_accClass[acc]; }
    // acc 58 +0x48: the RenderItem the acc 58 ctor builds on vanilla 1.7.10 (FUN_1800eed40).
    jobject     renderItem58() const { return m_renderItem58; }
    // DAT_1802d72d0: FUN_180025b30() stored by FUN_180171580 at 0x18017192e (0 before).
    int         version72d0() const { return m_version72d0; }
    void        setVersion72d0(int v) { m_version72d0 = v; }

    // FUN_180025920: load a game class through the launcher's class loader, then FindClass.
    jclass loadGameClass(JNIEnv* env, const char* slashName);

    int boundCount = 0, failedCount = 0;   // diagnostics

private:
    bool initLoader(JNIEnv* env);
    // FUN_180024bb0 0x180024e7b..0x180025027: JVMTI class scan, then the deobfuscated-client
    // setup when Minecraft is found (returns false when it is not).
    bool initDeobf(JNIEnv* env);
    // FUN_180025150: the launchwrapper loader (Launch.classLoader, JVMTI fallback).
    void launchLoader(JNIEnv* env, jclass launch);
    // FUN_1800248b0: append every class of `loader` (parents first) to the scan list.
    void scanLoader(JNIEnv* env, jobject loader);
    void pushScanned(JNIEnv* env, jclass k);           // FUN_180024560(class, 1)
public:
    // FUN_180025340: DeleteGlobalRef every scanned class (0x18002537c) and the loader
    // (0x1800253c1); the ctx+0x30 list (0x1800253e9) has no recon counterpart (local refs).
    void release(JNIEnv* env);
private:
    jclass vanillaFind(JNIEnv* env, const std::string& name);   // FUN_180026320
    void bindVanillaClasses(JNIEnv* env, Connection& main, mapping::LauncherFlags& flags);
    struct Scanned { std::string sig; jclass cls; };   // FUN_180024560 entry (0x808 B)
    std::vector<Scanned> m_scan;                       // ctx+0x58 .. +0x68
    bool m_vanilla = false, m_deobfVanilla = false;
    bool m_launcherLoader = false;                     // ctx+0x55
    jclass m_loaderCls = nullptr;                      // ctx+0x18: LaunchClassLoader / TCL
    jobject m_clFallback = nullptr;                    // DAT_18a2f8e90 (FUN_180135830)
    std::string m_runtimeNames[0x558 / 8];
    void detectVersion(JNIEnv* env);
    // FUN_180135830's lookup: game = its r9 flag; vanillaMode = ctx+0x54. Local ref.
    jclass recordLookup(JNIEnv* env, const std::string& name, bool game, bool vanillaMode);
    // the member lookup chain (Api.cpp, "the member lookup chain")
    bool typeDescriptor(const std::string& tok, std::string& out) const;    // record +0x40
    bool methodDescriptor(const ApiEntry& e, std::string& out) const;       // FUN_180106300
    jmethodID findMethod(JNIEnv* env, jclass k, const char* name, const char* desc,
                         bool isStatic);                                     // FUN_180026940
    jfieldID findField(JNIEnv* env, jclass k, const char* name, const char* desc,
                       int* index);                                          // FUN_180026f90
    void* lookupMethod(JNIEnv* env, int clsOff, const std::string& name,
                       const std::string& desc, bool isStatic, bool mapped); // FUN_180136000
    void* lookupField(JNIEnv* env, int clsOff, const std::string& name, const char* desc,
                      bool isStatic, bool mapped);                           // FUN_180135d60
    void* bindEntry(JNIEnv* env, const ApiEntry& e, const std::string& name, bool mapped);
public:
    // class record +0x20: method id -> {class, name it was looked up by, descriptor}
    // (FUN_180136000; read by FUN_1801566d0). +0x30: field id -> JVMTI field index.
    struct MethodRecord { jclass cls; std::string name, desc; };
    const MethodRecord* methodRecord(int clsOff, void* id) const;
private:
    std::map<void*, MethodRecord> m_methodRecords[0x558 / 8];
    std::map<void*, int> m_fieldRecords[0x558 / 8];

    int      m_version = 0;
    // FUN_180025630 0x180025679: the ForgeVersion CLASS lookup (FUN_180025920) alone picks
    // the Forge branch; detectVersion records its result here (R2_infra M2).
    bool     m_forgeClassFound = false;
    bool     m_modlauncher = false;
    jobject  m_loader = nullptr;      // ctx+0x08 (global ref)
    jmethodID m_find = nullptr;       // ctx+0x48: findClass(String) / loadClass(String, boolean)

    jclass      m_classes[0x558 / 8] = {};
    std::string m_classNames[0x558 / 8];
    jclass      m_accClass[kAccessors] = {};
    jobject     m_renderItem58 = nullptr;
    int         m_version72d0 = 0;
    void*       m_ids[kAccessors][kSlots] = {};
};

extern Api g_api;
void disposeSharedJvmti();   // Api.cpp: dispose the one cached JVMTI env (ctx+0x18)
void markModuleToggled();   // Api.cpp: DAT_1802d6f10 + 0x12 := 1
bool moduleToggled();       // Api.cpp: DAT_1802d6f10 + 0x12

// Fill the named convenience registry g_game (Jni.h) from g_api.
void bindGameRegistry();

} // namespace payload
