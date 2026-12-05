// See Hooks.h.
#include "Hooks.h"
#include "Api.h"
#include "Bridge.h"
#include "Helpers.h"
#include "PayloadModule.h"
#include "modules/Blink.h"
#include <winsock2.h>
#include <windows.h>
#include <cstring>
#include <initializer_list>

#ifdef VAPE_HAVE_MINHOOK
#include <MinHook.h>
#endif

namespace payload {

#ifdef VAPE_HAVE_MINHOOK
bool installHook(void* target, void* detour, void** original) {
    static bool init = MH_Initialize() == MH_OK;
    if (!init || !target) return false;
    if (MH_CreateHook(target, detour, original) != MH_OK) return false;
    return MH_EnableHook(target) == MH_OK;
}
// RECON (unload safety): hooks are disabled (original bytes restored) but neither
// MH_RemoveHook nor MH_Uninitialize runs -- both free the trampolines, and a thread that is
// inside a detour / pass-through stub at that moment would jump into freed memory. The
// trampolines (a few bytes each) are left allocated after the DLL unloads.
void removeHooks() {
    MH_DisableHook(MH_ALL_HOOKS);
}
bool removeHook(void* target) {
    if (!target) return false;
    return MH_DisableHook(target) == MH_OK;
}
#else
bool installHook(void*, void*, void**) { return false; }
void removeHooks() {}
bool removeHook(void*) { return false; }
#endif

// Stub for a 7-argument Win64 detour: spill rcx/rdx/r8/r9 to the caller's home space, call
// pre(a1..a7); nonzero -> return 0; zero -> reload the four registers and JMP [slot] (the
// MinHook trampoline written into *slot). Stack args 5..7 are untouched. The page is never
// freed, on purpose: it must outlive the DLL. A few bytes per hook, two hooks per injection.
void* makePassThunk(void* pre, void*** slotOut) {
    static const unsigned char head[] = {
        0x48,0x89,0x4C,0x24,0x08, 0x48,0x89,0x54,0x24,0x10,     // mov [rsp+8],rcx / [rsp+10h],rdx
        0x4C,0x89,0x44,0x24,0x18, 0x4C,0x89,0x4C,0x24,0x20,     // mov [rsp+18h],r8 / [rsp+20h],r9
        0x48,0x83,0xEC,0x48,                                    // sub rsp,48h
        0x48,0x8B,0x44,0x24,0x70, 0x48,0x89,0x44,0x24,0x20,     // arg5 -> [rsp+20h]
        0x48,0x8B,0x44,0x24,0x78, 0x48,0x89,0x44,0x24,0x28,     // arg6 -> [rsp+28h]
        0x48,0x8B,0x84,0x24,0x80,0,0,0, 0x48,0x89,0x44,0x24,0x30, // arg7 -> [rsp+30h]
        0x48,0xB8 };                                            // mov rax, imm64 (pre)
    static const unsigned char mid[] = {
        0xFF,0xD0,                                              // call rax
        0x48,0x83,0xC4,0x48,                                    // add rsp,48h
        0x85,0xC0, 0x75,0x20,                                   // test eax,eax / jnz handled
        0x48,0x8B,0x4C,0x24,0x08, 0x48,0x8B,0x54,0x24,0x10,     // reload rcx, rdx
        0x4C,0x8B,0x44,0x24,0x18, 0x4C,0x8B,0x4C,0x24,0x20,     // reload r8, r9
        0x48,0xB8 };                                            // mov rax, imm64 (slot)
    static const unsigned char tail[] = {
        0xFF,0x20,                                              // jmp [rax]
        0x31,0xC0, 0xC3 };                                      // handled: xor eax,eax / ret
    unsigned char* p = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, 0x100, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!p) return nullptr;
    void** slot = reinterpret_cast<void**>(p + 0xF0);
    *slot = nullptr;
    unsigned char* w = p;
    memcpy(w, head, sizeof head); w += sizeof head;
    memcpy(w, &pre, 8); w += 8;
    memcpy(w, mid, sizeof mid); w += sizeof mid;
    memcpy(w, &slot, 8); w += 8;
    memcpy(w, tail, sizeof tail);
    FlushInstructionCache(GetCurrentProcess(), p, 0x100);
    *slotOut = slot;
    return p;
}

// RECON (unload safety): a never-freed stub for a void(void) detour. It calls *slotOrig (the
// MinHook trampoline), then *slotWork when that is non-null. glfwPollEvents can sit in a
// modal loop (window drag/resize); if the DLL unloads meanwhile, the thread returns into this
// stub (still mapped) instead of the freed DLL. slotWork is cleared before the hook is disabled.
static void* makeVoidCallThenStub(void* work, void*** slotOrigOut, void*** slotWorkOut) {
    unsigned char* p = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, 0x100, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!p) return nullptr;
    void** slotOrig = reinterpret_cast<void**>(p + 0xE0);
    void** slotWork = reinterpret_cast<void**>(p + 0xE8);
    *slotOrig = nullptr;
    *slotWork = work;
    unsigned char* w = p;
    auto put = [&](std::initializer_list<unsigned char> b) { for (unsigned char c : b) *w++ = c; };
    auto imm = [&](void* v) { memcpy(w, &v, 8); w += 8; };
    put({0x48,0x83,0xEC,0x28});                  // sub rsp,28h
    put({0x48,0xB8}); imm(slotOrig);             // mov rax, slotOrig
    put({0x48,0x8B,0x00, 0xFF,0xD0});            // mov rax,[rax] / call rax
    put({0x48,0xB8}); imm(slotWork);             // mov rax, slotWork
    put({0x48,0x8B,0x00, 0x48,0x85,0xC0,         // mov rax,[rax] / test rax,rax
         0x74,0x02, 0xFF,0xD0});                 // jz +2 / call rax
    put({0x48,0x83,0xC4,0x28, 0xC3});            // add rsp,28h / ret
    FlushInstructionCache(GetCurrentProcess(), p, 0x100);
    *slotOrigOut = slotOrig;
    *slotWorkOut = slotWork;
    return p;
}

namespace {

void*  g_pollTarget = nullptr;               // DAT_1802e1ca8 (the hook record's target)
void** g_pollWorkSlot = nullptr;             // RECON: the stub's work slot (see above)

// FUN_180171d80: call the real glfwPollEvents, then get this thread's JNIEnv
// (GetEnv(JNI_VERSION_1_8); JNI_EDETACHED -> attach, FUN_180136680) and run slot 5 on every
// enabled module. On 0x1a neither MouseEvent (< 0x1a) nor ClickInputEvent (> 0x22) is
// registered, so this is that version's mouse feed. Then, when DAT_1802d6f01 (vanilla,
// ctx+0x54) is set, the registry's vtable+0x10 (0x1801da800 = FUN_180029110): slot 13 on every
// enabled module. Vanilla versions come only from the window title (0xd / 0xf / 0x1c), so that
// call is unreachable on 0x1a; translated anyway (V6_review H1).
// RECON: the real glfwPollEvents call is made by the stub (makeVoidCallThenStub) right before.
void hookedPollEvents() {
    if (!g_vm) return;   // RECON guard: the original reads the vm from DAT_1802d6f10 untested
    JNIEnv* env = nullptr;
    const jint r = g_vm->GetEnv(reinterpret_cast<void**>(&env), 0x10008);
    if (r == JNI_EDETACHED) g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr);
    if (!env) return;    // RECON guard: the original passes the (unset) env on
    for (PayloadModule* m : g_modules) if (m->enabled()) m->onMouseEvent(env);
    if (g_api.vanilla())                                             // DAT_1802d6f01
        for (PayloadModule* m : g_modules) if (m->enabled()) m->onRenderTickStart(env);
}

} // namespace

void installAppHooks(int version) {
    if (version == 0x1a) {
        if (HMODULE glfw = GetModuleHandleA("glfw.dll")) {
            g_pollTarget = reinterpret_cast<void*>(GetProcAddress(glfw, "glfwPollEvents"));
            void** origSlot = nullptr;
            void* stub = g_pollTarget
                ? makeVoidCallThenStub(reinterpret_cast<void*>(&hookedPollEvents), &origSlot, &g_pollWorkSlot)
                : nullptr;
            if (!stub || !installHook(g_pollTarget, stub, origSlot)) {
                if (g_pollWorkSlot) *g_pollWorkSlot = nullptr;
                g_pollTarget = nullptr;
            }
        }
    }
    // RECON (unload safety): routed through pass-through stubs, see Blink.cpp blinkWsaSend.
    void** sendSlot = nullptr;
    if (void* t = makePassThunk(reinterpret_cast<void*>(&blinkWsaSend), &sendSlot))
        if (installHook(reinterpret_cast<void*>(&WSASend), t, sendSlot))
            g_origWsaSend = reinterpret_cast<WsaSendFn>(*sendSlot);
    void** recvSlot = nullptr;
    if (void* t = makePassThunk(reinterpret_cast<void*>(&blinkWsaRecv), &recvSlot))
        if (installHook(reinterpret_cast<void*>(&WSARecv), t, recvSlot))
            g_origWsaRecv = reinterpret_cast<WsaRecvFn>(*recvSlot);
}

void removePollHook() {                      // FUN_180171e50
    if (!g_pollTarget) return;
    if (g_pollWorkSlot) *g_pollWorkSlot = nullptr;   // RECON: stop calling into the DLL first
    removeHook(g_pollTarget);
    g_pollTarget = nullptr;
}

} // namespace payload
