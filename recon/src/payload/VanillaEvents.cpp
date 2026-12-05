// See VanillaEvents.h. Every step cites the original; deviations are marked RECON.
#include "Trace.h"
#include "VanillaEvents.h"
#include "Api.h"
#include "Bridge.h"
#include "Helpers.h"
#include "PayloadModule.h"
#include <jvmti.h>
#include <windows.h>
#include <GL/gl.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace payload {
jvmtiEnv* sharedJvmti(JavaVM* vm);   // Api.cpp: the ctx+0x18 cache
namespace {

// ======================= class-file codec ===================================================
// FUN_180012590 (parse) / FUN_1800129f0 (write, size pass when the buffer is null). The
// original's parse object is 0x18740 bytes: the class bytes copied into a 100000-byte
// buffer, cursor +0x186a4, magic +0x186a8, minor +0x186ac, major +0x186ae, cp count +0x186b0,
// cp array +0x186b8 (entries 0x48 B: tag +0, u16 +8, Utf8 bytes vector +0x20 with a trailing
// NUL), access +0x186c0, this +0x186c2, super +0x186c4, interfaces +0x186c8, fields
// +0x186e0, methods +0x186f8 (u16 access, name, desc; attributes vector +8), attributes
// +0x18710. Constant tags read (FUN_180013550 / written FUN_180013a00): 1 3 4 5 6 7 8 9 10 11
// 12 15 16 18. Any other tag consumes only its tag byte (17 Dynamic, 19 Module, 20 Package
// are not handled), reproduced. Long / Double take two slots. Utf8 is written with length =
// vector size - 1.
// Original defects, not reproduced: the cp array is allocated with exactly `count` slots,
// so FUN_180014480 and the Class entry the rewriter appends write past it; reads are
// unchecked against the class length.
struct CpEntry {
    uint8_t tag = 0;
    bool hole = false;                 // second slot of a Long / Double
    std::vector<uint8_t> payload;      // everything after the tag (Utf8: bytes, no length)
    std::string utf8() const { return std::string(payload.begin(), payload.end()); }
    uint16_t u16() const { return payload.size() >= 2 ? uint16_t(payload[0] << 8 | payload[1]) : 0; }
};
struct Attribute { uint16_t name = 0; std::vector<uint8_t> data; };   // FUN_1800141b0
struct Member {                                                         // FUN_180014060
    uint16_t access = 0, name = 0, desc = 0;
    std::vector<Attribute> attrs;
};
struct ClassFile {
    uint32_t magic = 0;
    uint16_t minor = 0, major = 0;
    std::vector<CpEntry> cp;           // index 0 unused
    uint16_t access = 0, thisClass = 0, superClass = 0;
    std::vector<uint16_t> interfaces;
    std::vector<Member> fields, methods;
    std::vector<Attribute> attrs;

    std::string utf8At(uint16_t i) const {
        return i < cp.size() && cp[i].tag == 1 ? cp[i].utf8() : std::string();
    }
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& b) : m_b(b) {}
    uint8_t  u1() { return m_p < m_b.size() ? m_b[m_p++] : 0; }   // RECON: bounded
    uint16_t u2() { uint16_t h = u1(); return uint16_t(h << 8 | u1()); }
    uint32_t u4() { uint32_t h = u2(); return h << 16 | u2(); }
    void bytes(std::vector<uint8_t>& out, size_t n) { for (size_t i = 0; i < n; ++i) out.push_back(u1()); }
private:
    const std::vector<uint8_t>& m_b;
    size_t m_p = 0;
};

Attribute readAttribute(Reader& r) {
    Attribute a;
    a.name = r.u2();
    // FUN_1800141b0 (0x180014210..0x18001423e): the cursor skips the two high bytes of the
    // u4 attribute_length and only the low u16 is used as the byte count.
    r.u2();
    r.bytes(a.data, r.u2());
    return a;
}

Member readMember(Reader& r) {
    Member m;
    m.access = r.u2(); m.name = r.u2(); m.desc = r.u2();
    for (uint16_t n = r.u2(), i = 0; i < n; ++i) m.attrs.push_back(readAttribute(r));
    return m;
}

size_t payloadSize(uint8_t tag) {   // FUN_180013550, tag -> fixed payload bytes
    switch (tag) {
    case 7: case 8: case 16: return 2;
    case 15: return 3;
    case 3: case 4: case 9: case 10: case 11: case 12: case 18: return 4;
    case 5: case 6: return 8;
    default: return 0;
    }
}

ClassFile parse(const std::vector<uint8_t>& bytes) {   // FUN_180012590
    Reader r(bytes);
    ClassFile c;
    c.magic = r.u4(); c.minor = r.u2(); c.major = r.u2();
    const uint16_t count = r.u2();
    c.cp.resize(count ? count : 1);
    for (int i = 1; i < count; ++i) {
        CpEntry& e = c.cp[i];
        e.tag = r.u1();
        if (e.tag == 1) r.bytes(e.payload, r.u2());
        else r.bytes(e.payload, payloadSize(e.tag));
        if (e.tag == 5 || e.tag == 6) { if (i + 1 < count) c.cp[i + 1].hole = true; ++i; }
    }
    c.access = r.u2(); c.thisClass = r.u2(); c.superClass = r.u2();
    for (uint16_t n = r.u2(), i = 0; i < n; ++i) c.interfaces.push_back(r.u2());
    for (uint16_t n = r.u2(), i = 0; i < n; ++i) c.fields.push_back(readMember(r));
    for (uint16_t n = r.u2(), i = 0; i < n; ++i) c.methods.push_back(readMember(r));
    for (uint16_t n = r.u2(), i = 0; i < n; ++i) c.attrs.push_back(readAttribute(r));
    return c;
}

class Writer {
public:
    void u1(uint8_t v) { m_b.push_back(v); }
    void u2(uint16_t v) { u1(uint8_t(v >> 8)); u1(uint8_t(v)); }
    void u4(uint32_t v) { u2(uint16_t(v >> 16)); u2(uint16_t(v)); }
    void bytes(const std::vector<uint8_t>& v) { m_b.insert(m_b.end(), v.begin(), v.end()); }
    std::vector<uint8_t> m_b;
};

void writeAttrs(Writer& w, const std::vector<Attribute>& as) {
    w.u2(uint16_t(as.size()));
    for (const Attribute& a : as) { w.u2(a.name); w.u4(uint32_t(a.data.size())); w.bytes(a.data); }
}

std::vector<uint8_t> write(const ClassFile& c) {   // FUN_1800129f0 (+ FUN_180013a00 / 13e60)
    Writer w;
    w.u4(c.magic); w.u2(c.minor); w.u2(c.major);
    w.u2(uint16_t(c.cp.size()));
    for (size_t i = 1; i < c.cp.size(); ++i) {
        const CpEntry& e = c.cp[i];
        if (e.hole) continue;
        w.u1(e.tag);
        if (e.tag == 1) w.u2(uint16_t(e.payload.size()));
        w.bytes(e.payload);
    }
    w.u2(c.access); w.u2(c.thisClass); w.u2(c.superClass);
    w.u2(uint16_t(c.interfaces.size()));
    for (uint16_t i : c.interfaces) w.u2(i);
    for (const std::vector<Member>* v : {&c.fields, &c.methods}) {
        w.u2(uint16_t(v->size()));
        for (const Member& m : *v) { w.u2(m.access); w.u2(m.name); w.u2(m.desc); writeAttrs(w, m.attrs); }
    }
    writeAttrs(w, c.attrs);
    return w.m_b;
}

// FUN_180014480: append a Utf8 entry (the original returns the cp count before the append).
uint16_t addUtf8(ClassFile& c, const std::string& s) {
    CpEntry e;
    e.tag = 1;
    e.payload.assign(s.begin(), s.end());
    c.cp.push_back(e);
    return uint16_t(c.cp.size() - 1);
}

// FUN_1800149d0: every method whose name and descriptor match: drop its "Code" attribute
// (FUN_1800142b0: attribute names compared over 5 bytes with "Code\0"; the dropped
// attribute's data is zeroed first) and OR in ACC_NATIVE. The original then also writes the
// new access word big-endian at the parse cursor (past the class bytes in its 100000-byte
// buffer) -- a stray write with no effect on the output, not reproduced.
void makeNative(ClassFile& c, const std::string& name, const std::string& sig) {
    for (Member& m : c.methods) {
        if (c.utf8At(m.name) != name || c.utf8At(m.desc) != sig) continue;
        std::vector<Attribute> kept;
        for (Attribute& a : m.attrs) if (c.utf8At(a.name) != "Code") kept.push_back(a);
        m.attrs = kept;
        m.access |= 0x100;
    }
}

// FUN_180012f70: keep only ACC_NATIVE methods.
void keepNativeOnly(ClassFile& c) {
    std::vector<Member> kept;
    for (const Member& m : c.methods) if (m.access & 0x100) kept.push_back(m);
    c.methods = kept;
}

// ======================= hook state (0x4e48 bytes) ==========================================
// +0 int in-length, +4 in-bytes (10000), +0x2714 int out-length, +0x2718 out-bytes (10000),
// +0x4e28 the profiler class (DAT_1802e1bc0 + 0x60), +0x4e30..+0x4e40 the registrations
// {name, signature, fn} (JNINativeMethod). Kept in DAT_1802e6280 (FUN_180157ba0 = push).
// The original memcpy's the ClassFileLoadHook bytes into the 10000-byte field unchecked.
struct Registration { std::string name, sig; void* fn; };
struct HookState {
    std::vector<uint8_t> in, out;
    jclass cls = nullptr;
    std::vector<Registration> natives;
};
std::vector<HookState*> g_states;          // DAT_1802e6280 / DAT_1802e6288
HookState* g_current = nullptr;            // DAT_1802e1be8
jclass     g_superCls = nullptr;           // DAT_1802e1bc0 + 0x60 (the profiler class)
jmethodID  g_startId = nullptr;            // DAT_1802e1bd8 (acc 48 +0x48)
jmethodID  g_endId = nullptr;              // DAT_1802e1be0 (acc 48 +0x50)
jclass     g_subclass = nullptr;           // DAT_1802e1bc8 (global ref)
jobject    g_oldProfiler = nullptr;        // DAT_1802e1bd0 (global ref)
std::string g_gameLoopName;                // DAT_1802e1bf0 + 8 (acc 0 +0xf0 method record)
bool       g_haveGameLoop = false;         // DAT_1802e1bf0 != 0
jthread    g_renderThread = nullptr;       // DAT_1802e1bb8
volatile bool g_inGui = false;             // DAT_18a2f8eb6
volatile bool g_inGameRenderer = false;    // DAT_18a2f8eb5
int        g_version = 0;                  // DAT_1802d6f50

jvmtiEnv* jvmti() {                        // DAT_1802d6f10[3], lazily GetEnv(0x30010100)
    return sharedJvmti(g_vm);              // one cache with Api.cpp, as in the original
}

// RECON: the original renames the subclass with a random 5-letter name (FUN_180165dd0(buf,
// 5): rand() over "A-Z a-z", srand(time) at the top of FUN_1801576f0) so it carries no fixed
// signature. That is anti-detection and is not rebuilt: the recon uses this fixed name.
const char kSubclassName[] = "VapeReconProfiler";

// FUN_1801576f0 (env = the ClassFileLoadHook's JNIEnv).
void rewrite(JNIEnv* env) {
    VTRACE("vanilla rewrite");
    HookState& st = *g_current;
    ClassFile c = parse(st.in);
    for (const Registration& r : st.natives) makeNative(c, r.name, r.sig);
    if (g_version < 0x23) {
        // this_class's Utf8 := the new name
        const uint16_t thisName = c.thisClass < c.cp.size() ? c.cp[c.thisClass].u16() : 0;
        if (thisName && thisName < c.cp.size())
            c.cp[thisName].payload.assign(kSubclassName, kSubclassName + sizeof kSubclassName - 1);
        // super := a new Class entry naming the profiler (class record +8)
        const uint16_t superName = addUtf8(c, g_api.runtimeName(0x1e0));
        CpEntry cls;
        cls.tag = 7;
        cls.payload = {uint8_t(superName >> 8), uint8_t(superName)};
        c.cp.push_back(cls);
        c.superClass = uint16_t(c.cp.size() - 1);
        c.fields.clear();
        keepNativeOnly(c);
        const std::vector<uint8_t> bytes = write(c);
        // new URLClassLoader(new URL[0], profiler.getClassLoader()).defineClass(bytes, 0, len)
        // (classes through FUN_180026320 -> FindClass; defineClass through the name-based
        // FUN_180026940 lookup)
        jobject loader = nullptr;
        jvmti()->GetClassLoader(st.cls, &loader);
        jclass ucl = env->FindClass("java/net/URLClassLoader");
        jclass cl = env->FindClass("java/lang/ClassLoader");
        jclass url = env->FindClass("java/net/URL");
        if (!ucl || !cl || !url) { env->ExceptionClear(); return; }   // RECON: the original leaves the exception pending
        jmethodID init = env->GetMethodID(ucl, "<init>", "([Ljava/net/URL;Ljava/lang/ClassLoader;)V");
        jobjectArray urls = env->NewObjectArray(0, url, nullptr);
        jobject host = env->NewObject(ucl, init, urls, loader);
        jmethodID define = env->GetMethodID(cl, "defineClass", "([BII)Ljava/lang/Class;");
        jbyteArray arr = env->NewByteArray(jsize(bytes.size()));
        env->SetByteArrayRegion(arr, 0, jsize(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
        jobject k = host && define ? env->CallObjectMethod(host, define, arr, 0, jint(bytes.size())) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); }   // RECON: the original leaves the exception pending
        g_subclass = k ? static_cast<jclass>(env->NewGlobalRef(k)) : nullptr;
        VTRACE("defineClass subclass=%p bytes=%zu host=%p define=%p", (void*)g_subclass, bytes.size(), (void*)host, (void*)define);
    } else {
        st.out = write(c);                  // +0x2714 / +0x2718, returned by the hook
    }
}

// FUN_180155e70: ClassFileLoadHook.
void JNICALL onClassFileLoad(jvmtiEnv* ti, JNIEnv* env, jclass redefined, jobject, const char* name,
                             jobject, jint len, const unsigned char* data, jint* newLen,
                             unsigned char** newData) {
    if (!name || !g_current || !redefined) return;
    if (!env->IsSameObject(redefined, g_current->cls)) return;
    g_current->in.assign(data, data + len);
    g_current->out.clear();
    rewrite(env);
    const jint n = jint(g_current->out.size());
    if (n > 0) {
        unsigned char* p = nullptr;
        ti->Allocate(n, &p);
        if (!p) return;
        std::memcpy(p, g_current->out.data(), size_t(n));
        *newLen = n;
        *newData = p;
    }
}

#ifdef VAPE_TRACE
// RECON DEBUG AID: the pending exception's text and first frames into the trace; re-thrown.
} // namespace
void traceJavaException(JNIEnv* env, const char* tag) {
    jthrowable t = env->ExceptionOccurred();
    if (!t) return;
    env->ExceptionClear();
    jclass oc = env->FindClass("java/lang/Object");
    jmethodID ts = env->GetMethodID(oc, "toString", "()Ljava/lang/String;");
    jstring js = (jstring)env->CallObjectMethod(t, ts);
    const char* c = js ? env->GetStringUTFChars(js, nullptr) : nullptr;
    VTRACE("%s exception: %s", tag, c ? c : "?");
    if (c) env->ReleaseStringUTFChars(js, c);
    jclass tc = env->FindClass("java/lang/Throwable");
    jobjectArray st = (jobjectArray)env->CallObjectMethod(t, env->GetMethodID(tc, "getStackTrace", "()[Ljava/lang/StackTraceElement;"));
    for (jsize i = 0; st && i < env->GetArrayLength(st) && i < 6; ++i) {
        jobject el = env->GetObjectArrayElement(st, i);
        jstring es = (jstring)env->CallObjectMethod(el, ts);
        const char* ec = es ? env->GetStringUTFChars(es, nullptr) : nullptr;
        VTRACE("    at %s", ec ? ec : "?");
        if (ec) env->ReleaseStringUTFChars(es, ec);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->Throw(t);
}
namespace {
#endif

// ======================= dispatch ===========================================================
template <class F> void forEnabled(F f) {
    for (PayloadModule* m : g_modules) if (m->enabled()) f(m);
}

// FUN_180028e20 with DAT_1802d6f01 set: slot 20 inside glTranslated(0, -(int)modelview[13], 0).
void overlay2D(JNIEnv* env) {
    float m[16] = {};
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    const int y = int(m[13]);
    glTranslated(0, double(-y), 0);
    forEnabled([&](PayloadModule* p) { p->onRenderOverlay2D(env); });
    glTranslated(0, double(y), 0);
}

// container vtable+8, FUN_180029090(env, 0): slot 7, then glColor4f(1,1,1,1) (tail call,
// verified at 0x1800290d5..0x1800290fa).
void renderAll(JNIEnv* env) {
#ifdef VAPE_TRACE
    forEnabled([&](PayloadModule* p) {   // RECON DEBUG AID: a pending exception, once per module
        static int seen[64] = {};
        const bool before = env->ExceptionCheck() != JNI_FALSE;
        p->onRender3D(env, nullptr);
        const int k = p->id() & 63;
        if ((before || env->ExceptionCheck()) && seen[k] < 3) {
            ++seen[k];
            VTRACE("render3D module %d: exception pending before=%d after=%d", p->id(), before, env->ExceptionCheck());
            traceJavaException(env, "render3D");
        }
    });
#else
    forEnabled([&](PayloadModule* p) { p->onRender3D(env, nullptr); });
#endif
    glColor4f(1.f, 1.f, 1.f, 1.f);
}

// GetStackTrace(current thread, 0, depth); true when frame depth-1's method name equals the
// game loop's (DAT_1802e1bf0 + 8).
bool calledFromGameLoop(int depth) {
    jvmtiFrameInfo frames[3] = {};
    jint count = 0;
    if (jvmti()->GetStackTrace(nullptr, 0, depth, frames, &count) != JVMTI_ERROR_NONE ||
        count < depth)
        return false;
    char* name = nullptr;
    if (jvmti()->GetMethodName(frames[depth - 1].method, &name, nullptr, nullptr) != JVMTI_ERROR_NONE)
        return false;
    const bool eq = name && g_gameLoopName == name;
    // RECON: the original Deallocates the name (JVMTI +0x170) only when it matched AND the
    // re-entrancy flag was clear, after the dispatch (0x1801564dc / 0x180156652); every other
    // path leaks it per frame. The recon always frees it.
    jvmti()->Deallocate(reinterpret_cast<unsigned char*>(name));
    return eq;
}

#ifdef VAPE_TRACE
static void traceSection(const char* kind, const char* s) {   // RECON DEBUG AID: each name once
    static std::vector<std::string> seen;
    std::string k = std::string(kind) + s;
    for (auto& x : seen) if (x == k) return;
    if (seen.size() > 400) return;
    seen.push_back(k);
    VTRACE("%s section '%s'", kind, s);
}
#define TRACE_SECTION(k, s) traceSection(k, s)
#else
#define TRACE_SECTION(k, s) do {} while (0)
#endif

// FUN_180155f90: the native startSection.
void JNICALL nativeStart(JNIEnv* env, jobject self, jstring section) {
    if (g_version < 0x23)                                         // FUN_18014d4c0
        env->CallNonvirtualVoidMethod(self, g_superCls, g_startId, section);
    if (!section) return;
    env->PushLocalFrame(100);
    const char* s = env->GetStringUTFChars(section, nullptr);
    if (!s) {   // 0x180155ffc: ReleaseStringUTFChars(section, NULL), then PopLocalFrame
        env->ReleaseStringUTFChars(section, s);
        env->PopLocalFrame(nullptr);
        return;
    }
    TRACE_SECTION("start", s);
    forEnabled([&](PayloadModule* m) { m->onProfilerSection(env, s); });          // slot 18
    if (std::strcmp(s, "gameMode") == 0)
        forEnabled([&](PayloadModule* m) { m->onClientTick(env); });              // slot 10
    if (std::memcmp(s, "chat", 5) == 0) overlay2D(env);                           // slot 20
    env->ReleaseStringUTFChars(section, s);
    env->PopLocalFrame(nullptr);
}

// FUN_180156140: the native for acc 48 +0x50 (endStartSection).
void JNICALL nativeEnd(JNIEnv* env, jobject self, jstring section) {
    if (g_version < 0x23)
        env->CallNonvirtualVoidMethod(self, g_superCls, g_endId, section);
    if (!section) return;
    env->PushLocalFrame(100);
    const char* s = env->GetStringUTFChars(section, nullptr);
    if (!s) {   // 0x1801561c4: ReleaseStringUTFChars(section, NULL), then PopLocalFrame
        env->ReleaseStringUTFChars(section, s);
        env->PopLocalFrame(nullptr);
        return;
    }
    TRACE_SECTION("end", s);
    forEnabled([&](PayloadModule* m) { m->onProfilerSection(env, s); });          // slot 18
    if (std::memcmp(s, "hand", 5) == 0) renderAll(env);                           // slot 7
    if (std::memcmp(s, "level", 6) == 0)
        forEnabled([&](PayloadModule* m) { m->onLivingUpdate(env); });            // slot 6
    if (std::strcmp(s, "animateTick") == 0)
        forEnabled([&](PayloadModule* m) { m->onClientTick2(env); });             // slot 11
    if (g_haveGameLoop) {
        if (std::memcmp(s, "gui", 4) == 0 && calledFromGameLoop(3) && !g_inGui) {
            g_inGui = true;
            env->PushLocalFrame(100);
            forEnabled([&](PayloadModule* m) { m->onRenderTick(env); });          // slot 14
            env->PopLocalFrame(nullptr);
            g_inGui = false;
        }
        if (std::strcmp(s, "gameRenderer") == 0 && calledFromGameLoop(2) && !g_inGameRenderer) {
            g_inGameRenderer = true;
            env->PushLocalFrame(100);
            // container vtable+0x10 = FUN_180029110: slot 13
            forEnabled([&](PayloadModule* m) { m->onRenderTickStart(env); });
            env->PopLocalFrame(nullptr);
            g_inGameRenderer = false;
        }
    }
    env->ReleaseStringUTFChars(section, s);
    env->PopLocalFrame(nullptr);
}

// FUN_1800f1c50 on a class record's +0x20 map (id -> method record, filled by the binder
// FUN_180136000): the record's +8 name and +0x108 signature. A missing id is inserted with a
// null record (operator[]); the recon reports it as false.
bool methodName(int clsOff, jmethodID id, std::string& name, std::string* sig) {
    const Api::MethodRecord* r = g_api.methodRecord(clsOff, id);
    if (!r) return false;
    name = r->name;
    if (sig) *sig = r->desc;
    return true;
}

// FUN_1801566d0.
void install(JNIEnv* env) {
    VTRACE("vanilla install");
    g_version = g_api.version();
    if (!jvmti()) return;   // RECON: null guard
    // DAT_1802e1bc0 = class 0x1e0; ids from accessor 48 (+0x48 start, +0x50 end), records
    // from class 0x1e0 -- above 0x22 from class 0x4b0, and DAT_1802e1bc0 = class 0x550.
    // (Vanilla versions come from the window title: 0xd / 0xf / 0x1c, so the > 0x22 branches
    // below are unreachable in practice; translated anyway.)
    g_superCls = g_api.cls(g_version > 0x22 ? 0x550 : 0x1e0);
    g_startId = g_api.m(48, 0x48);
    g_endId = g_api.m(48, 0x50);
    HookState* st = new HookState();
    st->cls = g_superCls;
    Registration start{{}, {}, reinterpret_cast<void*>(&nativeStart)};
    Registration end{{}, {}, reinterpret_cast<void*>(&nativeEnd)};
    // records from class 0x1e0 (0x180156773 / 0x18015679b); above 0x22 from class 0x4b0
    // (0x1801567d3 / 0x1801567f0, DAT_1802d6f50 test at 0x1801567a0).
    const int recCls = g_version >= 0x23 ? 0x4b0 : 0x1e0;
    methodName(recCls, g_startId, start.name, &start.sig);
    methodName(recCls, g_endId, end.name, &end.sig);
    st->natives = {start, end};
    g_states.push_back(st);
    g_haveGameLoop = methodName(0x28, g_api.m(0, 0xf0), g_gameLoopName, nullptr);  // class 0x28 map, 0x180156ac6
    VTRACE("vanilla natives start='%s%s' end='%s%s' super=%p sub=%p gameLoop=%d '%s'", start.name.c_str(),
           start.sig.c_str(), end.name.c_str(), end.sig.c_str(), (void*)g_superCls, (void*)g_subclass,
           g_haveGameLoop, g_gameLoopName.c_str());

    jvmtiCapabilities caps = {};
    caps.can_retransform_classes = 1;                  // high dword 0x60
    caps.can_retransform_any_class = 1;
    if (g_version > 0x22) caps.can_suspend = 1;        // 0x100000
    jvmti()->AddCapabilities(&caps);
    if (g_version > 0x22) {
        jint n = 0;
        jthread* threads = nullptr;
        jvmti()->GetAllThreads(&n, &threads);
        const char* want = g_version > 0x22 ? "Render thread" : "Client thread";
        for (jint i = 0; i < n; ++i) {
            jvmtiThreadInfo info = {};
            jvmti()->GetThreadInfo(threads[i], &info);
            if (info.name && info.name[0] && std::strstr(info.name, want)) g_renderThread = threads[i];
        }
        if (g_renderThread) jvmti()->SuspendThread(g_renderThread);
    }
    jvmtiEventCallbacks cb = {};
    cb.ClassFileLoadHook = &onClassFileLoad;
    jvmti()->SetEventCallbacks(&cb, sizeof cb);                                     // 0x118
    jvmti()->SetEventNotificationMode(JVMTI_ENABLE, JVMTI_EVENT_CLASS_FILE_LOAD_HOOK, nullptr);
    for (HookState* s : g_states) {
        g_current = s;
        jclass k = s->cls;
        if (k) jvmti()->RetransformClasses(1, &k);
        jclass target = g_version > 0x22 ? s->cls : g_subclass;
        for (const Registration& r : s->natives) {
            JNINativeMethod m{const_cast<char*>(r.name.c_str()), const_cast<char*>(r.sig.c_str()), r.fn};
            if (target && !r.name.empty()) {
                const jint rn = env->RegisterNatives(target, &m, 1);   // one each
                VTRACE("RegisterNatives %s -> %d exc=%d", r.name.c_str(), rn, env->ExceptionCheck());
            }
            if (env->ExceptionCheck()) env->ExceptionClear();   // RECON: the original leaves the exception pending
        }
    }
    cb.ClassFileLoadHook = nullptr;
    jvmti()->SetEventCallbacks(&cb, sizeof cb);
    jvmti()->SetEventNotificationMode(JVMTI_DISABLE, JVMTI_EVENT_CLASS_FILE_LOAD_HOOK, nullptr);

    if (g_subclass) {
        // Minecraft.getMinecraft() (FUN_1800ef370, acc 0 class / +0xd0), its profiler
        // (acc 0 +0x90) kept as DAT_1802e1bd0; an instance of the subclass replaces it in
        // Minecraft.profiler and World.profiler (acc 10 +0x18). The constructor id is the
        // PROFILER's (GetMethodID on DAT_1802e1bc0 + 0x60), used with NewObject(subclass).
        jobject mc = env->CallStaticObjectMethod(g_api.accClass(0), g_api.m(0, 0xd0));
        jobject old = mc ? env->GetObjectField(mc, g_api.f(0, 0x90)) : nullptr;
        if (old) g_oldProfiler = env->NewGlobalRef(old);
        jobject made;
        if (g_version < 0x1a) {
            jmethodID ctor = env->GetMethodID(g_superCls, "<init>", "()V");
            made = ctor ? env->NewObject(g_subclass, ctor) : nullptr;
        } else {
            jmethodID ctor = env->GetMethodID(g_superCls, "<init>", "(Ljava/util/function/IntSupplier;)V");
            jobject ticks = old ? env->GetObjectField(old, g_api.f(48, 0x30)) : nullptr;
            made = ctor ? env->NewObject(g_subclass, ctor, ticks) : nullptr;
        }
        if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); }   // RECON: the original leaves the exception pending
        jobject inst = made ? env->NewGlobalRef(made) : nullptr;
        VTRACE("profiler swap mc=%p old=%p made=%p", (void*)mc, (void*)old, (void*)made);
        if (mc) env->SetObjectField(mc, g_api.f(0, 0x90), inst);
        jobject world = mc ? env->GetObjectField(mc, g_api.f(0, 0x20)) : nullptr;
        if (world) env->SetObjectField(world, g_api.f(10, 0x18), inst);
        if (inst) env->DeleteGlobalRef(inst);
        if (env->ExceptionCheck()) env->ExceptionClear();   // RECON: the original leaves the exception pending
    }
    if (g_version > 0x22 && g_renderThread) jvmti()->ResumeThread(g_renderThread);
    jvmti()->ForceGarbageCollection();                                             // 0x358
}

// FUN_180171d40: thread body (FUN_180136680 attaches; FUN_1801566d0 ends with
// JavaVM::DetachCurrentThread). In the original the attach happens inside FUN_1801566d0
// (0x180156ae4), after the class / id / record setup. FUN_180136680 calls
// AttachCurrentThread with {0x10008, name "" (0x1801d69fa), group NULL}, or -- when a
// hashed jvm.dll code pattern is found -- that internal routine directly. Both are
// anti-detection (unnamed thread, bypassing the exported entry) and are not rebuilt.
std::atomic<bool> g_installed{false};      // app + 0x58 (stored at 0x180171d67)
HANDLE g_thread = nullptr;                 // RECON: kept so the teardown can wait (see below)

DWORD WINAPI thread(LPVOID) {
    if (!g_vm) return 0;
    JNIEnv* env = nullptr;
    if (g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK) return 0;
    install(env);
    g_vm->DetachCurrentThread();
    g_installed = true;                    // 0x180171d67, after FUN_1801566d0 returns
    return 0;
}

// FUN_180157310(state, env). state (rcx) is never read; env = DAT_1802d6f10 + 8.
void restoreProfiler(JNIEnv* env) {
    // getMinecraft (FUN_1800ef370, acc 0 class / +0xd0), held in a 0x20 global-ref wrapper
    jobject mcL = env->CallStaticObjectMethod(g_api.accClass(0), g_api.m(0, 0xd0));
    jobject mc = mcL ? env->NewGlobalRef(mcL) : nullptr;                     // 0x1801573a8
    jobject old = g_oldProfiler ? env->NewGlobalRef(g_oldProfiler) : nullptr;   // 0x1801573e4
    // RECON: the original writes unconditionally. With no saved profiler (subclass never
    // defined, or version >= 0x23) it stores NULL into Minecraft.profiler / World.profiler
    // and the game NPEs; with no Minecraft instance it passes a NULL object. Skipped here.
    if (mc && old) env->SetObjectField(mc, g_api.f(0, 0x90), old);          // 0x18015741a
    jobject worldL = mc ? env->GetObjectField(mc, g_api.f(0, 0x20)) : nullptr;   // 0x180157441
    jobject world = worldL ? env->NewGlobalRef(worldL) : nullptr;            // 0x18015747e
    if (world && old) env->SetObjectField(world, g_api.f(10, 0x18), old);   // 0x1801574bb
    // wrapper dtors: DeleteGlobalRef unless IsSameObject(ref, NULL) -- world, old, mc
    if (world) env->DeleteGlobalRef(world);                                 // 0x1801574f3
    if (old) env->DeleteGlobalRef(old);                                     // 0x180157534
    if (mc) env->DeleteGlobalRef(mc);                                       // 0x18015756b
    // (the getMinecraft / world local refs are not deleted, as in the original)
    // RECON (unload safety): the original leaves startSection / endSection of the subclass
    // bound to FUN_180155f90 / FUN_180156140 -- harmless for a manually mapped image that is
    // never unmapped. The recon DLL is FreeLibrary'd, so the bindings are dropped here, after
    // both fields point at the old profiler again (a later call would throw
    // UnsatisfiedLinkError instead of jumping into unmapped code).
    if (g_subclass) env->UnregisterNatives(g_subclass);
    env->DeleteGlobalRef(g_subclass);                                       // 0x18015758f DAT_1802e1bc8
    env->DeleteGlobalRef(g_oldProfiler);                                    // 0x1801575a2 DAT_1802e1bd0
}

// FUN_1801575e0(state): free each hook state's registrations (+0x4e30) and the 0x4e48 state.
// DAT_1802e6280 / 6288 are not reset (left dangling, as in the original). Its last step frees
// the state's own +8 vector, which FUN_1801566d0 only zeroes (0x18015670f..0x18015671a) and
// never fills: no recon counterpart.
void freeStates() {
    for (HookState* s : g_states) delete s;
}

} // namespace

void startVanillaEvents() {
    g_thread = static_cast<HANDLE>(trackedThread(thread, nullptr));
}

// FUN_180171e70 0x180171f02..0x180171f8c.
void stopVanillaEvents(JNIEnv* env) {
    // RECON: the original skips the teardown when the setup thread has not stored app+0x58
    // yet, and that thread then keeps running (patching the profiler) -- fine for an image
    // that is never unmapped. The recon waits for it, so no code of this DLL is left running
    // and g_installed / the globals are visible on this thread.
    if (g_thread) { WaitForSingleObject(g_thread, INFINITE); CloseHandle(g_thread); g_thread = nullptr; }
    if (!g_installed) return;                       // 0x180171f0a cmp [app+0x58], 0
    restoreProfiler(env);                           // 0x180171f28 FUN_180157310
    freeStates();                                   // 0x180171f4c FUN_1801575e0, then free(0x20)
}

} // namespace payload
