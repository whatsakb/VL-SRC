// See Api.h. Provenance per function below.
#include "Trace.h"
#include "Api.h"
#include "Bridge.h"
#include "Mapping.h"
#include <jvmti.h>
#include <cstdio>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

namespace payload {

Api g_api;

static const ClassEntry kClassTable[] = {
#include "generated/ClassTable.inc"
};
static const ApiEntry kApiTable[] = {
#include "generated/ApiTable.inc"
};

// The r8b flag FUN_18000ff80 passes to FUN_1800116e0 for this spelling (ClassTable.inc's
// java.* column: set for java/* and org/lwjgl/input/*, clear for java/util/stream/*). A
// vanilla-order name missing from the generated table counts as clear (all are game classes).
static bool classFlag(int off, const char* name) {
    for (const ClassEntry& c : kClassTable)
        if (c.off == off && std::strcmp(c.name, name) == 0) return c.javaClass;
    return false;
}

static bool clearEx(JNIEnv* env) {
    if (env->ExceptionCheck()) { env->ExceptionClear(); return true; }
    return false;
}

// Pairs recovered by emulating the stores in FUN_180024bb0 (0x180024bb0..):
//   0xd 1.7.10/1.7.10  0xe 1.8/1.8  0xf 1.8.9/1.8.9  0x11 1.9.4/1.9.4  0x12 1.10.2/1.10.2
//   0x13 1.10.2/1.11   0x14 1.10.2/1.11.2  0x15 1.12/1.12  0x17 1.12/1.12.2
//   0x1c 1.14.4/1.14.4  0x23 1.16.3/1.16.4  0x24 1.16.3/1.16.5
// The first string names the mapping set the version shares; the second is the exact one.
const char* Api::versionName() const {
    struct V { int n; const char* first; };
    static const V kMap[] = {
        {0xd, "1.7.10"}, {0xe, "1.8"}, {0xf, "1.8.9"}, {0x11, "1.9.4"}, {0x12, "1.10.2"},
        {0x13, "1.10.2"}, {0x14, "1.10.2"}, {0x15, "1.12"}, {0x17, "1.12"}, {0x1c, "1.14.4"},
        {0x23, "1.16.3"}, {0x24, "1.16.3"},
    };
    for (const V& v : kMap) if (v.n == m_version) return v.first;
    // NOTE: std::map::operator[] in the original inserts an EMPTY pair for an unknown key
    // and returns its null first string; "Unsupported" is returned only when ctx+0x20 != 0.
    return "";
}

// --- loader (FUN_180024bb0) ----------------------------------------------------------------
// DAT_1802d6f10[3] (ctx+0x18): GetEnv(0x30010100) runs only while the cached env is null
// (FUN_180024560 0x1800245c6 `cmp [ctx+0x18], 0; jne`), so a session creates ONE JVMTI
// environment. (Calling GetEnv per class, as the recon did, created thousands of JVMTI
// environments per injection; a second injection into the same JVM then stalled here.)
// The one cache is shared with VanillaEvents.cpp (sharedJvmti).
static jvmtiEnv* g_jvmti = nullptr;
jvmtiEnv* sharedJvmti(JavaVM* vm) {
    if (g_jvmti || !vm) return g_jvmti;
    jvmtiEnv* ti = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&ti), 0x30010100) == JNI_OK) g_jvmti = ti;
    return g_jvmti;
}
static jvmtiEnv* jvmtiOf(JNIEnv* env) {
    JavaVM* vm = nullptr;
    if (!g_jvmti && (env->GetJavaVM(&vm) != JNI_OK || !vm)) return nullptr;
    return sharedJvmti(vm);
}

// FUN_180024bb0 after the version map:
//   Launch found:  ctx+0x18 = FindClass(LaunchClassLoader)
//   else:          FindClass(Launcher); ctx+0x18 = FindClass(TransformingClassLoader);
//                  ctx+0x56 = 1 -- set whether or not either class exists (0x180024df0)
//   probes: FindClass("Laaa;"), FUN_180026320("Lnet/minecraftforge/common/ForgeVersion;"),
//   FUN_180026320("Laaa;"). The second cannot succeed here (ctx+8 is still null, so
//   FUN_180025920 returns 0); reproduced literally.
//   none found -> JVMTI scan + deobfuscated-client setup (initDeobf); when Minecraft is not
//   in the scan, fall through to the tail below.
//   tail (0x18002502c): ctx+0x18 == 0 -> ctx+0x54 = 1 (obfuscated vanilla). Otherwise
//   ctx+0x55 = 1 and the launcher loader: modlauncher Launcher.INSTANCE.classLoader with
//   loadClass(String, boolean), launchwrapper findClass(String) + FUN_180025150; then
//   FUN_1800248b0(ctx, ctx+8) and ctx+0 = 1.
// The original dereferences a null Launcher / loader class unchecked; those are guarded here.
// Exceptions the original leaves pending are cleared (the recon keeps calling JNI after them).
bool Api::initLoader(JNIEnv* env) {
    jclass launch = env->FindClass("net/minecraft/launchwrapper/Launch");
    clearEx(env);
    jclass launcher = nullptr;
    if (launch) {
        m_loaderCls = env->FindClass("net/minecraft/launchwrapper/LaunchClassLoader");
    } else {
        launcher = env->FindClass("cpw/mods/modlauncher/Launcher");
        clearEx(env);
        m_loaderCls = env->FindClass("cpw/mods/modlauncher/TransformingClassLoader");
        m_modlauncher = true;                                                  // ctx+0x56
    }
    clearEx(env);
    jclass probe = env->FindClass("Laaa;");
    clearEx(env);
    if (!probe) probe = vanillaFind(env, "Lnet/minecraftforge/common/ForgeVersion;");
    if (!probe) probe = vanillaFind(env, "Laaa;");
    if (probe) env->DeleteLocalRef(probe);
    else if (initDeobf(env)) return true;
    if (!m_loaderCls) { m_vanilla = true; return true; }                      // ctx+0x54
    m_launcherLoader = true;                                                   // ctx+0x55
    if (m_modlauncher) {
        if (launcher) {   // recon guard: the original passes a null Launcher through
            jfieldID inst = env->GetStaticFieldID(launcher, "INSTANCE", "Lcpw/mods/modlauncher/Launcher;");
            jfieldID cl = env->GetFieldID(launcher, "classLoader",
                                          "Lcpw/mods/modlauncher/TransformingClassLoader;");
            if (!clearEx(env) && inst && cl) {
                jobject l = env->GetStaticObjectField(launcher, inst);
                jobject loader = l ? env->GetObjectField(l, cl) : nullptr;
                m_loader = loader ? env->NewGlobalRef(loader) : nullptr;
            }
            clearEx(env);
        }
        m_find = env->GetMethodID(m_loaderCls, "loadClass", "(Ljava/lang/String;Z)Ljava/lang/Class;");
        clearEx(env);
    } else {
        m_find = env->GetMethodID(m_loaderCls, "findClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        clearEx(env);
        launchLoader(env, launch);
    }
    scanLoader(env, m_loader);                                                 // FUN_1800248b0
    return true;
}

// FUN_180026150: JVMTI GetLoadedClasses, GetClassSignature of each; the LAST class whose
// signature is "Lnet/minecraft/client/Minecraft;" (r14 is overwritten on every match).
static jclass jvmtiFindMinecraft(jvmtiEnv* ti) {
    if (!ti) return nullptr;
    jint n = 0;
    jclass* all = nullptr;
    if (ti->GetLoadedClasses(&n, &all) != JVMTI_ERROR_NONE) return nullptr;
    jclass found = nullptr;
    for (jint i = 0; i < n; ++i) {
        char* sig = nullptr;
        char* gen = nullptr;
        ti->GetClassSignature(all[i], &sig, &gen);
        if (sig) {
            if (std::strcmp(sig, "Lnet/minecraft/client/Minecraft;") == 0) found = all[i];
            ti->Deallocate(reinterpret_cast<unsigned char*>(sig));
        }
        if (gen) ti->Deallocate(reinterpret_cast<unsigned char*>(gen));
    }
    ti->Deallocate(reinterpret_cast<unsigned char*>(all));
    return found;
}

// FUN_180025150, launchwrapper branch (the modlauncher branch repeats what initLoader did):
//   fid = GetStaticFieldID(Launch, "classLoader", LaunchClassLoader). fid != 0: ctx+8 =
//   NewGlobalRef(the static loader); FUN_180025920("net/minecraft/client/Minecraft") found ->
//   done; not found and FUN_180026150 finds nothing -> done (keep that loader). Otherwise
//   (fid == 0, or Minecraft found only by JVMTI): FUN_180026150 again, ctx+8 =
//   NewGlobalRef(GetClassLoader(it)). (Its GetObjectClass(loader) at 0x1800252f1 is unused.)
void Api::launchLoader(JNIEnv* env, jclass launch) {
    jvmtiEnv* ti = jvmtiOf(env);
    jfieldID fid = launch ? env->GetStaticFieldID(launch, "classLoader",
                                                  "Lnet/minecraft/launchwrapper/LaunchClassLoader;")
                          : nullptr;
    clearEx(env);
    if (fid) {
        jobject loader = env->GetStaticObjectField(launch, fid);
        m_loader = loader ? env->NewGlobalRef(loader) : nullptr;
        if (jclass mc = loadGameClass(env, "net/minecraft/client/Minecraft")) {
            env->DeleteLocalRef(mc);
            return;
        }
        if (!jvmtiFindMinecraft(ti)) return;
    }
    jclass mc = jvmtiFindMinecraft(ti);
    if (!mc || !ti) return;   // recon guard: the original calls GetClassLoader(null)
    jobject loader = nullptr;
    ti->GetClassLoader(mc, &loader);
    if (m_loader) env->DeleteGlobalRef(m_loader);
    m_loader = loader ? env->NewGlobalRef(loader) : nullptr;
}

void Api::release(JNIEnv* env) {
    for (Scanned& s : m_scan) if (s.cls) env->DeleteGlobalRef(s.cls);
    m_scan.clear();
    if (m_loader) { env->DeleteGlobalRef(m_loader); m_loader = nullptr; }
}

// Holder release (FUN_1800097b0 / FUN_180136940): DisposeEnvironment (jvmti slot 0x3f0) on the
// cached env before the thread detaches.
void disposeSharedJvmti() {
    if (g_jvmti) { g_jvmti->DisposeEnvironment(); g_jvmti = nullptr; }
}

// DAT_1802d6f10 + 0x12. Set to 1 (once, after the app's no-op slot 2) by every path that
// disables / toggles a module with id > 0: FUN_18015ce20 0x18015cf76 / 0x18015cffb (bridge
// 101), FUN_180028ee0 0x180028f4b (registry dtor), FUN_180021d90 0x1800221ae and
// FUN_1800228a0 0x180022a2d (Fullbright), FUN_180027bc0 0x180027c03. Read by FUN_180136980
// (JVM_GC gate). Callers set it through markModuleToggled().
static std::atomic<bool> g_moduleToggled{false};
void markModuleToggled() { g_moduleToggled = true; }
bool moduleToggled() { return g_moduleToggled; }

// FUN_180024560(class, 1): { NewGlobalRef(class), JVMTI GetClassSignature into 0x800 B }.
void Api::pushScanned(JNIEnv* env, jclass k) {
    Scanned s{std::string(), static_cast<jclass>(env->NewGlobalRef(k))};
    if (jvmtiEnv* ti = jvmtiOf(env)) {
        char* sig = nullptr;
        char* gen = nullptr;
        ti->GetClassSignature(s.cls, &sig, &gen);
        if (sig) { s.sig.assign(sig, strnlen(sig, 0x7ff)); ti->Deallocate(reinterpret_cast<unsigned char*>(sig)); }
        if (gen) ti->Deallocate(reinterpret_cast<unsigned char*>(gen));
    }
    m_scan.push_back(s);
}

// FUN_1800248b0(ctx, loader): null loader -> nothing. Ids: ClassLoader.classes (Vector),
// Vector.elementData, Class.classLoader, ClassLoader.getParent(). With no `classes` field
// (Java 9+: an ArrayList) nothing else happens. Parents first: getParent(), or when that is
// null the loader of the loader's own class (GetObjectClass -> Class.classLoader); recurse
// when non-null. Then every non-null slot of classes.elementData (the whole capacity) goes
// through FUN_180024560(elem, !(Windows major >= 10)).
// DEVIATION: on Windows >= 10 (RtlGetVersion, 0x180024922) the original names each class
// through two jvm.dll internals located by byte pattern (FUN_180136560(&DAT_1801dcfb0) --
// a predicate that skips the class when true, UNRESOLVED -- and FUN_180136560(&DAT_1801dcfa0)
// -> Klass name symbol, "L" + name + ";"). The recon uses the JVMTI signature path (the one
// the original takes below Windows 10) on every OS.
void Api::scanLoader(JNIEnv* env, jobject loader) {
    if (!loader) return;
    jclass cClass = env->FindClass("java/lang/Class");
    jclass cLoader = env->FindClass("java/lang/ClassLoader");
    jclass cVector = env->FindClass("java/util/Vector");
    clearEx(env);
    if (!cClass || !cLoader || !cVector) return;
    jfieldID fClasses = env->GetFieldID(cLoader, "classes", "Ljava/util/Vector;");
    clearEx(env);
    jfieldID fElementData = env->GetFieldID(cVector, "elementData", "[Ljava/lang/Object;");
    clearEx(env);
    jfieldID fClassLoader = env->GetFieldID(cClass, "classLoader", "Ljava/lang/ClassLoader;");
    clearEx(env);
    jmethodID mGetParent = env->GetMethodID(cLoader, "getParent", "()Ljava/lang/ClassLoader;");
    clearEx(env);
    if (!fClasses) return;
    jobject parent = mGetParent ? env->CallObjectMethod(loader, mGetParent) : nullptr;
    clearEx(env);
    if (!parent) {
        jclass own = env->GetObjectClass(loader);
        parent = own && fClassLoader ? env->GetObjectField(own, fClassLoader) : nullptr;
        clearEx(env);
    }
    if (parent) scanLoader(env, parent);
    jobject classes = env->GetObjectField(loader, fClasses);
    if (!classes || !fElementData) return;
    jobjectArray data = static_cast<jobjectArray>(env->GetObjectField(classes, fElementData));
    if (!data) return;
    const jsize n = env->GetArrayLength(data);
    for (jsize i = 0; i < n; ++i) {
        jobject e = env->GetObjectArrayElement(data, i);
        if (!e) continue;
        pushScanned(env, static_cast<jclass>(e));
        env->DeleteLocalRef(e);
    }
}

// FUN_180025920: ctx+8 == 0 -> 0. sprintf the name into a 0x400 buffer, '.' -> '/'; on
// modlauncher (ctx+0x56) back to '.' and call ctx+0x48 as loadClass(name, 1) (the 1 at
// 0x180025a53), else findClass(name). Null result: ExceptionOccurred -> ExceptionClear, then
// FindClass(the same buffer) (0x180025a9f..0x180025ac4). A class found either way is
// NewGlobalRef'd onto ctx+0x30; the recon returns a local reference instead.
// On launchwrapper the name stays SLASHED; FML's LaunchClassLoader.transformName dots it.
jclass Api::loadGameClass(JNIEnv* env, const char* name) {
    if (!m_loader) return nullptr;
    if (!m_find) return nullptr;   // recon guard: the original calls through a null method id
    std::string n(name);
    for (char& c : n) if (c == '.') c = '/';
    if (m_modlauncher) for (char& c : n) if (c == '/') c = '.';
    jstring js = env->NewStringUTF(n.c_str());
    jobject r = m_modlauncher ? env->CallObjectMethod(m_loader, m_find, js, JNI_TRUE)
                              : env->CallObjectMethod(m_loader, m_find, js);
    env->DeleteLocalRef(js);
    if (r) return static_cast<jclass>(r);
    clearEx(env);
    jclass k = env->FindClass(n.c_str());
    clearEx(env);
    return k;
}

// FUN_180025b30: ctx+0x50 != 0 -> cached. Modern (ctx+0x56): sscanf("%i.",
// ForgeVersion.forgeVersion); legacy: ForgeVersion.minorVersion. Both classes through
// FUN_180025920 only. The original does not null-check the class or field; the recon does.
void Api::detectVersion(JNIEnv* env) {
    if (m_version != 0) return;
    if (m_modlauncher) {
        jclass fv = loadGameClass(env, "net/minecraftforge/versions/forge/ForgeVersion");
        if (!fv) return;
        m_forgeClassFound = true;
        jfieldID fid = env->GetStaticFieldID(fv, "forgeVersion", "Ljava/lang/String;");
        if (clearEx(env) || !fid) return;
        jstring s = static_cast<jstring>(env->GetStaticObjectField(fv, fid));
        if (!s) return;
        const char* u = env->GetStringUTFChars(s, nullptr);
        if (u) { std::sscanf(u, "%i.", &m_version); env->ReleaseStringUTFChars(s, u); }
        return;
    }
    jclass fv = loadGameClass(env, "net/minecraftforge/common/ForgeVersion");
    if (!fv) return;
    m_forgeClassFound = true;
    jfieldID fid = env->GetStaticFieldID(fv, "minorVersion", "I");
    if (clearEx(env) || !fid) return;
    m_version = env->GetStaticIntField(fv, fid);
}

// FUN_180135830's class lookup (the record's +0x60 is NewGlobalRef of the result).
//   r9 = 1 (game): ctx+0x54 ? FUN_180025920 : -, then FUN_180026320, then FUN_180025920.
//   r9 = 0: FindClass; then FUN_180026320 -- found and DAT_18a2f8e90 still null: that
//   becomes NewGlobalRef(JVMTI GetClassLoader(found)); not found: ClassLoader.loadClass(name,
//   true) on DAT_18a2f8e90, then ClassLoader.findClass(name) (method ids resolved once).
// FUN_1800116e0 picks r9: obfuscated-vanilla receive pass -> ctx+0x55; otherwise its own
// class flag (r8b at the FUN_18000ff80 call site) ? 0 : 1.
jclass Api::recordLookup(JNIEnv* env, const std::string& name, bool game, bool vanillaMode) {
    if (game) {
        jclass k = vanillaMode ? loadGameClass(env, name.c_str()) : nullptr;
        if (!k) k = vanillaFind(env, name);
        if (!k) k = loadGameClass(env, name.c_str());
        return k;
    }
    jclass k = env->FindClass(name.c_str());
    clearEx(env);
    if (k) return k;
    k = vanillaFind(env, name);
    if (k) {
        if (!m_clFallback) {
            if (jvmtiEnv* ti = jvmtiOf(env)) {
                jobject l = nullptr;
                ti->GetClassLoader(k, &l);
                if (l) m_clFallback = env->NewGlobalRef(l);
            }
        }
        return k;
    }
    if (!m_clFallback) return nullptr;   // recon guard: the original calls on a null loader
    static jmethodID loadClass = nullptr, findClass = nullptr;   // DAT_18a2f8f90 / fa0
    static bool once = false;
    if (!once) {
        once = true;
        if (jclass cl = env->FindClass("java/lang/ClassLoader")) {              // DAT_18a2f8f80
            loadClass = env->GetMethodID(cl, "loadClass", "(Ljava/lang/String;Z)Ljava/lang/Class;");
            findClass = env->GetMethodID(cl, "findClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        }
        clearEx(env);
    }
    jstring js = env->NewStringUTF(name.c_str());
    jobject r = loadClass ? env->CallObjectMethod(m_clFallback, loadClass, js, JNI_TRUE) : nullptr;
    clearEx(env);
    if (!r && findClass) { r = env->CallObjectMethod(m_clFallback, findClass, js); clearEx(env); }
    env->DeleteLocalRef(js);
    return static_cast<jclass>(r);
}

// --- the member lookup chain (literal) -------------------------------------------------------
// Every accessor-table lookup goes through FUN_180136000 (methods) or FUN_180135d60 (fields)
// with the JNI descriptor the payload builds itself; the exe's 44/9 reply only supplies the
// NAME (FUN_180025f00 returns the text before ':' and zeroes + frees the rest,
// 0x1800260bd..0x1800260f7). Nothing in this chain clears a pending exception (no
// ExceptionClear / ExceptionCheck call is reachable from FUN_180136000 / FUN_180135d60);
// none is cleared here either.

// The cached JVMTI env as is (DAT_1802d6f10 + 0x18): FUN_180026940 tests it without creating
// one (0x18002698e..0x18002699a); FUN_180026c60 / FUN_180026f90 GetEnv it when null.
static jvmtiEnv* cachedJvmti() { return g_jvmti; }

// A type record's +0x40 for one ApiTable.inc token (ctortable.py):
//   B C D F I J S Z V  the primitive records FUN_180012110 creates (FUN_1801364b0:
//                      +0x40 = _strdup(letter); DAT_1802d6f88 B, f80 C, f78 D, f70 F,
//                      f48 I, f68 J, f60 S, f58 Z, f40 V)
//   @NN   class-table record: "L%s;" of the name FUN_180135830 resolved it by
//         (0x180135ba3..0x180135bbd) -- the runtime name in obfuscated vanilla
//   [@NN  FUN_180135d00: "[L%s;" of that record's +8 (the same name), array flag +0x58 = 1
//   L...; a literal descriptor the ctor passes (lea of a .rdata string)
// A class record that was not found has +0x40 == null (FUN_180135830 skips the stores at
// 0x180135bc2) or no table entry at all; the original then copies from a null pointer
// (FUN_180106300 0x18010636a / 0x1801063ca). RECON GUARD: false, the lookup is skipped.
bool Api::typeDescriptor(const std::string& tok, std::string& out) const {
    // "[@NN" (FUN_180135d00, one dimension) or "@NN" = a class-table record; anything else
    // (a primitive letter, "L...;", "[Ljava/lang/Object;", "[I", ...) is literal text
    const bool array = tok.size() > 1 && tok[0] == '[' && tok[1] == '@';
    const size_t at = array ? 1 : 0;
    if (tok[at] != '@') { out += tok; return true; }
    if (tok.size() <= at + 1) return false;
    const int off = static_cast<int>(std::strtol(tok.c_str() + at + 1, nullptr, 16));
    if (off < 0 || off >= 0x558 || !m_classes[off / 8] || m_runtimeNames[off / 8].empty())
        return false;
    out += array ? "[L" : "L";
    out += m_runtimeNames[off / 8];
    out += ';';
    return true;
}

// FUN_180106300(ret, params): "(" + each param record's +0x40 + ")" + ret's +0x40.
bool Api::methodDescriptor(const ApiEntry& e, std::string& out) const {
    out = "(";
    if (e.params) {
        std::string tok;
        for (const char* p = e.params; ; ++p) {
            if (*p == ',' || *p == 0) {
                if (!tok.empty() && !typeDescriptor(tok, out)) return false;
                tok.clear();
                if (!*p) break;
            } else {
                tok.push_back(*p);
            }
        }
    }
    out += ')';
    return typeDescriptor(e.ret, out);
}

// FUN_180026c60(ctx, cls, desc, isStatic) -- deobfuscated client only (FUN_180026940
// 0x18002695a). The NAME is not used: JVMTI GetClassMethods (0x180026cdb); when the class
// reports no methods, GetMethodID(cls, "a", "a") once (0x180026cf3..0x180026d18, left
// pending) and again. Every method whose signature equals desc counts (0x180026d93); with
// isStatic set only those with ACC_STATIC (GetMethodModifiers, 0x180026def / 0x180026dfe).
// Exactly one such method -> it (0x180026f53), else null.
static jmethodID uniqueBySignature(JNIEnv* env, jclass k, const char* desc, bool isStatic) {
    jvmtiEnv* ti = jvmtiOf(env);                        // GetEnv when null (0x180026cb8)
    if (!ti) return nullptr;                             // RECON GUARD: no JVMTI env
    jint n = 0;
    jmethodID* ms = nullptr;
    bool retried = false;
    for (;;) {
        n = 0;
        ti->GetClassMethods(k, &n, &ms);
        if (retried || n != 0) break;
        env->GetMethodID(k, "a", "a");
        retried = true;
        if (ms) { ti->Deallocate(reinterpret_cast<unsigned char*>(ms)); ms = nullptr; }
    }
    jmethodID found = nullptr;
    int count = 0;
    for (jint i = 0; i < n; ++i) {
        char* name = nullptr;
        char* sig = nullptr;
        char* gen = nullptr;
        ti->GetMethodName(ms[i], &name, &sig, &gen);
        if (!name || !sig) continue;                     // 0x180026d80 / 0x180026d8d
        if (std::strcmp(desc, sig) == 0) {
            jint mods = 0;
            ti->GetMethodModifiers(ms[i], &mods);
            if (!isStatic || ((mods >> 3) & 1)) { ++count; found = ms[i]; }
        }
        ti->Deallocate(reinterpret_cast<unsigned char*>(name));
        ti->Deallocate(reinterpret_cast<unsigned char*>(sig));
        if (gen) ti->Deallocate(reinterpret_cast<unsigned char*>(gen));
    }
    if (ms) ti->Deallocate(reinterpret_cast<unsigned char*>(ms));
    return count == 1 ? found : nullptr;
}

// FUN_180026940(ctx, env, cls, name, desc, isStatic):
//   ctx+0x21: FUN_180026c60 first; non-null -> it.
//   no cached JVMTI env: GetMethodID (+0x108), null -> GetStaticMethodID (+0x388), whatever
//   isStatic says (0x18002699c..0x1800269c9).
//   else JVMTI GetClassMethods (declared methods only), GetMethodName of each; the LAST whose
//   name AND signature are equal (0x180026aa2 / 0x180026ac0) -> it, else null.
jmethodID Api::findMethod(JNIEnv* env, jclass k, const char* name, const char* desc,
                          bool isStatic) {
    if (m_deobfVanilla) {
        if (jmethodID r = uniqueBySignature(env, k, desc, isStatic)) return r;
    }
    jvmtiEnv* ti = cachedJvmti();
    if (!ti) {
        jmethodID r = env->GetMethodID(k, name, desc);
        if (!r) r = env->GetStaticMethodID(k, name, desc);
        return r;
    }
    jint n = 0;
    jmethodID* ms = nullptr;
    ti->GetClassMethods(k, &n, &ms);
    jmethodID found = nullptr;
    for (jint i = 0; i < n; ++i) {
        char* mn = nullptr;
        char* sig = nullptr;
        char* gen = nullptr;
        ti->GetMethodName(ms[i], &mn, &sig, &gen);
        if (!mn || !sig) continue;                       // 0x180026a85 / 0x180026a93
        if (std::strcmp(name, mn) == 0 && std::strcmp(desc, sig) == 0) found = ms[i];
        ti->Deallocate(reinterpret_cast<unsigned char*>(mn));
        ti->Deallocate(reinterpret_cast<unsigned char*>(sig));
        if (gen) ti->Deallocate(reinterpret_cast<unsigned char*>(gen));
    }
    if (ms) ti->Deallocate(reinterpret_cast<unsigned char*>(ms));
    return found;
}

// FUN_180026f90(ctx, cls, name, desc, int* index):
//   no cached JVMTI env and ctx+0x21 clear: GetFieldID (+0x2f0), null -> GetStaticFieldID
//   (+0x480) (0x180026fcd..0x180027000).
//   else (GetEnv when null, 0x180027031) JVMTI GetClassFields (declared fields only),
//   GetFieldName of each; the LAST whose name is equal and whose signature equals desc
//   (desc == null: any signature, 0x180027107) -> it, its position into *index. None:
//   GetFieldID, null -> GetStaticFieldID (0x18002729c..0x1800272d8).
jfieldID Api::findField(JNIEnv* env, jclass k, const char* name, const char* desc, int* index) {
    jvmtiEnv* ti = cachedJvmti();
    if (!ti && !m_deobfVanilla) {
        if (!desc) return nullptr;                       // RECON GUARD: GetFieldID(.., null)
        jfieldID r = env->GetFieldID(k, name, desc);
        if (!r) r = env->GetStaticFieldID(k, name, desc);
        return r;
    }
    ti = jvmtiOf(env);
    jfieldID found = nullptr;
    if (ti) {                                            // RECON GUARD: no JVMTI env
        jint n = 0;
        jfieldID* fs = nullptr;
        ti->GetClassFields(k, &n, &fs);
        for (jint i = 0; i < n; ++i) {
            char* fn = nullptr;
            char* sig = nullptr;
            char* gen = nullptr;
            ti->GetFieldName(k, fs[i], &fn, &sig, &gen);
            if (!fn || !sig) continue;                   // 0x1800270cd / 0x1800270db
            if (std::strcmp(name, fn) == 0 && (!desc || std::strcmp(desc, sig) == 0)) {
                found = fs[i];
                if (index) *index = i;
            }
            ti->Deallocate(reinterpret_cast<unsigned char*>(fn));
            ti->Deallocate(reinterpret_cast<unsigned char*>(sig));
            if (gen) ti->Deallocate(reinterpret_cast<unsigned char*>(gen));
        }
        if (fs) ti->Deallocate(reinterpret_cast<unsigned char*>(fs));
    }
    if (!found && desc) {                                // RECON GUARD: null desc
        found = env->GetFieldID(k, name, desc);
        if (!found) found = env->GetStaticFieldID(k, name, desc);
    }
    return found;
}

// FUN_180136000(rec, env, name, desc, isStatic, mapped) -- receive pass (the request pass
// is Api::bindTables' request loop: FUN_180025f00 in request mode sends 44/9 and returns 0).
//   mapped: name = the exe's reply up to ':' (FUN_180025f00 0x180025fb6..); FUN_180026940
//     with the payload's desc and isStatic (0x180136086); null -> GetStaticMethodID if
//     isStatic else GetMethodID (0x1801360a5); rec+0x20[id] = {cls, name, desc} whether or
//     not the id is null (0x180136142, std::map operator[]).
//   not mapped: FUN_180026940 with isStatic = 0 (0x18013617a); null -> by isStatic; null
//     again -> null (0x1801361c4); otherwise rec+0x20 gets {cls, name, desc} unless the id is
//     already there (0x1801361ce..0x180136202 find, then 0x18013628a).
void* Api::lookupMethod(JNIEnv* env, int clsOff, const std::string& name,
                        const std::string& desc, bool isStatic, bool mapped) {
    jclass k = cls(clsOff);
    jmethodID id = findMethod(env, k, name.c_str(), desc.c_str(), mapped && isStatic);
    if (!id) id = isStatic ? env->GetStaticMethodID(k, name.c_str(), desc.c_str())
                           : env->GetMethodID(k, name.c_str(), desc.c_str());
    if (!mapped && !id) return nullptr;
    std::map<void*, MethodRecord>& recs = m_methodRecords[clsOff / 8];
    if (mapped || recs.find(id) == recs.end()) recs[id] = MethodRecord{k, name, desc};
    return id;
}

// FUN_180135d60(rec, name, desc, isStatic, mapped) -- receive pass (request pass: 43/8,
// 0x180135dc9..0x180135e54).
//   mapped: name = the WHOLE reply (no ':' split, 0x180135e5e..0x180135ebf); a null reply ->
//     null. FUN_180026f90(name, desc, &index); null -> GetStaticFieldID if isStatic else
//     GetFieldID (0x180135f01). rec+0x30[id] = index (0x180135f4c; 0 when not found by JVMTI).
//   not mapped: FUN_180026f90(name, desc, null), same fallback, rec+0x30[id] = 0 (0x180135fe0).
void* Api::lookupField(JNIEnv* env, int clsOff, const std::string& name, const char* desc,
                       bool isStatic, bool mapped) {
    jclass k = cls(clsOff);
    int index = 0;
    jfieldID id = findField(env, k, name.c_str(), desc, mapped ? &index : nullptr);
    if (!id && desc) id = isStatic ? env->GetStaticFieldID(k, name.c_str(), desc)
                                   : env->GetFieldID(k, name.c_str(), desc);
    m_fieldRecords[clsOff / 8][id] = index;
    return id;
}

// One ApiTable row, receive pass. `name` is the spelling the binary passes, or the exe's
// runtime name when the lookup is mapped. RECON GUARDS: a class-table entry that was not
// found (the original dereferences its null record: FUN_180136000 [rbp+0x60],
// FUN_180135d60 [r14+0x60]) and a type whose class was not found (above) skip the lookup.
void* Api::bindEntry(JNIEnv* env, const ApiEntry& e, const std::string& name, bool mapped) {
    if (e.cls < 0 || !cls(e.cls)) return nullptr;
    const bool isStatic = e.kind == ApiKind::SM || e.kind == ApiKind::SF;
    if (e.kind == ApiKind::F || e.kind == ApiKind::SF) {
        std::string desc;
        const bool have = typeDescriptor(e.ret, desc);
        return lookupField(env, e.cls, name, have ? desc.c_str() : nullptr, isStatic, mapped);
    }
    std::string desc;
    if (!methodDescriptor(e, desc)) return nullptr;
    return lookupMethod(env, e.cls, name, desc, isStatic, mapped);
}

const Api::MethodRecord* Api::methodRecord(int clsOff, void* id) const {
    const auto& recs = m_methodRecords[clsOff / 8];
    auto it = recs.find(id);
    return it == recs.end() ? nullptr : &it->second;
}

// --- vanilla (ctx+0x54) -------------------------------------------------------------------
// FUN_180024bb0 0x180024e7b..0x180025027, reached when all three probes failed:
//   JVMTI GetLoadedClasses, every class appended to the ctx+0x58 list as
//   FUN_180024560(class, 1); then FUN_180026320("net/minecraft/client/Minecraft") as a gate
//   (not found -> back to the tail at 0x18002502c, returns false here). Found: FindClass(
//   Minecraft), falling back to FUN_180026320 -- that class's JVMTI GetClassLoader becomes
//   ctx+8 (NewGlobalRef); ctx+0x54 = ctx+0x21 = DAT_1802d6f10+0x13 = ctx+0x55 = ctx+0 = 1;
//   ctx+0x48 = GetMethodID(ctx+0x18, "findClass", "(Ljava/lang/String;)Ljava/lang/Class;").
// ctx+0x18 is the launcher's loader class (null without launchwrapper / modlauncher; the
// original then passes null to GetMethodID -- guarded here, m_find stays null). ctx+0x56
// is already 1 whenever the Launch class was missing (modlauncher-style loadClass call).
// The original does not free the JVMTI class array; the recon does.
bool Api::initDeobf(JNIEnv* env) {
    if (jvmtiEnv* ti = jvmtiOf(env)) {
        jint n = 0;
        jclass* all = nullptr;
        if (ti->GetLoadedClasses(&n, &all) == JVMTI_ERROR_NONE) {
            for (jint i = 0; i < n; ++i) pushScanned(env, all[i]);
            ti->Deallocate(reinterpret_cast<unsigned char*>(all));
        }
    }
    jclass gate = vanillaFind(env, "net/minecraft/client/Minecraft");
    if (!gate) return false;
    env->DeleteLocalRef(gate);
    jclass mc = env->FindClass("net/minecraft/client/Minecraft");
    clearEx(env);
    if (!mc) mc = vanillaFind(env, "net/minecraft/client/Minecraft");
    jobject loader = nullptr;
    if (jvmtiEnv* ti = jvmtiOf(env)) if (mc) ti->GetClassLoader(mc, &loader);
    m_loader = loader ? env->NewGlobalRef(loader) : nullptr;
    if (mc) env->DeleteLocalRef(mc);
    m_vanilla = true;            // ctx+0x54
    m_deobfVanilla = true;       // ctx+0x21, DAT_1802d6f10+0x13
    m_launcherLoader = true;     // ctx+0x55
    if (m_loaderCls) {
        m_find = env->GetMethodID(m_loaderCls, "findClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        clearEx(env);
    }
    return true;
}

// FUN_180026320(ctx, env, name). Array names ('[') are not handled here: no vanilla caller
// passes one. Returns a local reference.
jclass Api::vanillaFind(JNIEnv* env, const std::string& name) {
    auto plainOf = [&]() {
        return name[0] == 'L' ? name.substr(1, name.size() >= 2 ? name.size() - 2 : 0) : name;
    };
    auto byName = [&](const std::string& p) -> jclass {
        if (p.find("net/minecraft") != std::string::npos) return loadGameClass(env, p.c_str());
        jclass k = env->FindClass(p.c_str());
        clearEx(env);
        return k;
    };
    if (name.empty()) return nullptr;
    if (m_loader && m_scan.empty()) return byName(plainOf());
    const std::string sig = name[0] == 'L' ? name : "L" + name + ";";
    if (sig.find("net/minecraft") != std::string::npos ||
        (m_deobfVanilla && (sig.find("netty") != std::string::npos ||
                            sig.find("lwjgl") != std::string::npos))) {
        for (const Scanned& s : m_scan) {
            if (s.sig.empty() || s.sig != sig) continue;
            if (s.cls) return static_cast<jclass>(env->NewLocalRef(s.cls));
            break;
        }
    }
    return byName(plainOf());
}

// FUN_180171580 head in vanilla mode: FUN_18000ff80(table, 0) (request pass; that table is
// then destroyed, FUN_180011950), FUN_180026760 (200, ctx+0 = 1), FUN_18000ff80(table, 1)
// (receive pass). Each FUN_1800116e0 call stores its result at its offset, so later spellings
// overwrite earlier ones (no "first that resolves").
// The obfuscated client's record (receive pass, 0x180011851..0x1800118bb) is
// FUN_180135830(runtime name, r9 = ctx+0x55) for every name, java.* included. A deobfuscated
// client (DAT_1802d6f10+0x13, 0x1800118de) skips the wire and the forge/cpw filter and uses
// the call site's class flag: set -> FUN_180135c20 (r9 = 0), clear -> FUN_180135c90 (r9 = 1).
// It sends nothing but the 200.
void Api::bindVanillaClasses(JNIEnv* env, Connection& main, mapping::LauncherFlags& flags) {
    VTRACE("bindVanillaClasses");
    size_t n = 0;
    const mapping::VanillaClass* order = mapping::vanillaClassOrder(flags.version, n);
    mapping::MappingSession ms(main, flags);
    const bool wire = !m_deobfVanilla;
    if (wire)
        for (size_t i = 0; i < n; ++i)
            if (!mapping::vanillaClassSkipped(order[i].name)) ms.requestClass(order[i].name);
    ms.switchPass(true);                                                 // 200, ctx+0 = 1
    for (size_t i = 0; i < n; ++i) {
        const mapping::VanillaClass& c = order[i];
        if (wire && mapping::vanillaClassSkipped(c.name)) continue;      // no entry stored
        const std::string rt = wire ? ms.receiveClass() : std::string(c.name);
        jclass k = nullptr;
        if (!rt.empty())
            k = recordLookup(env, rt, wire ? m_launcherLoader : !classFlag(c.off, c.name), true);
        jclass& slot = m_classes[c.off / 8];
        if (slot) env->DeleteGlobalRef(slot);
        slot = k ? static_cast<jclass>(env->NewGlobalRef(k)) : nullptr;
        if (k) env->DeleteLocalRef(k);
        m_classNames[c.off / 8] = c.name;
        m_runtimeNames[c.off / 8] = rt;
    }
}

bool Api::init(JNIEnv* env) {
    initLoader(env);             // FUN_180024bb0 returns 1 on every path
    detectVersion(env);          // FUN_180025b30 (the original runs it lazily; cached at ctx+0x50)
    return true;
}

static bool hasClass(int off) { return g_api.cls(off) != nullptr; }

void Api::bindTables(JNIEnv* env, Connection& main, mapping::LauncherFlags& flags) {
    if (flags.vanilla) bindVanillaClasses(env, main, flags);   // ctx+0x54
    // FUN_18000ff80: each offset takes the first of its spellings that resolves (the original
    // makes only the version-gated call per offset; the table carries no gates). Forge mode
    // (ctx+0x54 == 0) resolves names directly (FUN_1800116e0, 0x1800118de): class flag set ->
    // FUN_180135c20 (r9 = 0), clear -> FUN_180135c90 (r9 = 1).
    for (const ClassEntry& c : kClassTable) {
        if (flags.vanilla) break;                 // vanilla: bindVanillaClasses above
        if (m_classes[c.off / 8]) continue;
        if (jclass k = recordLookup(env, c.name, !c.javaClass, false)) {
            m_classes[c.off / 8] = static_cast<jclass>(env->NewGlobalRef(k));
            env->DeleteLocalRef(k);
            m_classNames[c.off / 8] = c.name;
            m_runtimeNames[c.off / 8] = c.name;
        }
    }
    // FUN_180171580: FUN_180104ef0 runs with ctx+0 = 1 (set by FUN_180024bb0 for Forge): every
    // flagged lookup sends its request and binds nothing (the table is then destroyed,
    // FUN_180171b20). FUN_180026760(ctx, 0) sends 200 and clears ctx+0. FUN_180104ef0 runs again
    // and every flagged lookup reads its runtime name. Unflagged lookups bind by their own
    // name (in the original they bind in both passes; only the second table is kept).
    // The table rows are the original's lookups in its call order; `when` picks the ones the
    // running version makes, so requests and replies line up one for one.
    mapping::MappingSession ms(main, flags);
    auto runs = [&](const ApiEntry& e) {
        return e.acc >= 0 && e.acc < kAccessors && e.slot / 8 < kSlots && e.when &&
               e.when(flags.version, flags.vanilla, flags.deobfClient, hasClass);
    };
    // The original dereferences the class object unchecked (FUN_180135d60 / FUN_180136000);
    // the recon skips a lookup on a class that was not found instead of crashing.
    auto flagged = [&](const ApiEntry& e) {
        return e.cls >= 0 && cls(e.cls) && mapping::needsMapping(e.obf, flags);
    };
    auto isField = [](const ApiEntry& e) { return e.kind == ApiKind::F || e.kind == ApiKind::SF; };
    flags.requestMode = true;
    for (const ApiEntry& e : kApiTable) {                                // request pass
        if (!runs(e) || !flagged(e)) continue;
        if (isField(e)) ms.requestField(className(e.cls), e.name);
        else ms.requestMethod(className(e.cls), e.name);
    }
    ms.switchPass(false);                                                // 200, ctx+0 = 0
    for (const ApiEntry& e : kApiTable) {                                // receive pass
        if (!runs(e)) continue;
        if (e.accCls >= 0) m_accClass[e.acc] = cls(e.accCls);
        const bool mapped = flagged(e);
        const std::string name = !mapped ? std::string(e.name)
                               : isField(e) ? ms.receiveField() : ms.receiveMethod();
        // the ctor stores the result whether or not the lookup succeeded
        void* id = bindEntry(env, e, name, mapped);
        m_ids[e.acc][e.slot / 8] = id;
        // Acc 58 ctor FUN_1800eed40, DAT_1802d6f50 == 0xd and DAT_1802d6f01 (vanilla): right
        // after binding <init>()V (+0x40, 0x1800eedc9) it constructs a RenderItem with
        // FUN_18000aca0 (NewObject, class entry +0x278) and keeps NewGlobalRef of it at +0x48
        // (0x1800eee0c / 0x1800eee12). The original's ctor also runs in the request pass and
        // builds (and leaks) a first instance there; the recon builds it once.
        if (e.acc == 58 && e.slot == 0x40 && m_vanilla && m_version == 0xd) {
            jclass c = cls(0x278);
            jobject o = (c && id) ? env->NewObject(c, static_cast<jmethodID>(id)) : nullptr;  // RECON guard
            m_renderItem58 = o ? env->NewGlobalRef(o) : nullptr;
            if (o) env->DeleteLocalRef(o);
        }
        if (id) ++boundCount; else { ++failedCount; VTRACE("UNBOUND acc=%d slot=%x cls=%x %s -> '%s'", e.acc, e.slot, e.cls, e.name, name.c_str()); }
    }
    VTRACE("bound %d failed %d", boundCount, failedCount);
}

// --- the named registry ---------------------------------------------------------------------
void bindGameRegistry() {
    GameRegistry& g = g_game;
    const Api& a = g_api;
    g.version = a.version();
    for (int i = 0; i < 0x558 / 8; ++i) g.classTable[i] = a.cls(i * 8);
    g.cMinecraft = a.cls(0x28);
    g.mGetMinecraft = a.m(0, 0xd0);
    g.fPlayer = a.f(0, 0x18);
    g.fWorld = a.f(0, 0x20);
    g.fGameSettings = a.f(0, 0x50);
    g.fCurrentScreen = a.f(0, 0x58);
    g.cEntityPlayerSP = a.cls(0x58);
    g.cOtherPlayerMP = a.cls(0xe8);
    g.cStringUtils = a.cls(0x30);
    g.mStripControlCodes = a.m(1, 0x10);
    g.fBoundingBox = a.f(2, 0x10);
    g.fPosX = a.f(2, 0x20);
    g.fPosZ = a.f(2, 0x30);
    g.fRotationYaw = a.f(2, 0x38);
    g.fRotationPitch = a.f(2, 0x40);
    g.fEntityId = a.f(2, 0x48);
    g.fLastTickPosX = a.f(2, 0x58);
    g.fLastTickPosZ = a.f(2, 0x68);
    g.fMotionX = a.f(2, 0x78);
    g.fMotionY = a.f(2, 0x80);
    g.fMotionZ = a.f(2, 0x88);
    g.fHurtResistantTime = a.f(2, 0x90);
    g.fOnGround = a.f(2, 0xb0);
    g.fMotion = a.f(2, 0xe0);
    g.mGetName = a.m(2, 0x100);
    g.mGetDistanceToEntity = a.m(2, 0x108);
    g.mEntityNameText = a.m(2, 0x118);
    g.mGetFlag = a.m(2, 0x120);
    g.fIsSwingInProgress = a.f(3, 0x10);
    g.mGetHealth = a.m(3, 0x40);
    g.mCanEntityBeSeen = a.m(3, 0x48);
    g.cKeyBinding = a.cls(0x78);
    g.fKeyCode = a.f(9, 0x10);
    g.mSetKeyBindState = a.m(9, 0x28);
    g.mOnTick = a.m(9, 0x30);
    g.fLoadedEntityList = a.f(10, 0x10);
    g.mGetEntities = a.m(10, 0x48);
    g.fKeyBindForward = a.f(22, 0x30);
    g.fKeyBindSprint = a.f(22, 0x48);
    g.mToString = a.m(23, 0x10);
    g.mTextToString = a.m(31, 0x10);
    g.mIterator = a.m(72, 0x10);
    g.mHasNext = a.m(73, 0x10);
    g.mNext = a.m(73, 0x18);
}

} // namespace payload
