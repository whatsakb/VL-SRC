// See TestLoader.h. RECON TEST AID -- not a translation of the original.
#include "TestLoader.h"
#include "MainSession.h"
#include <cstdarg>
#include <cstdio>
#include <string>

namespace TestLoader {

static bool g_enabled = false;

void setEnabled(bool on) { g_enabled = on; }
bool enabled() { return g_enabled; }

static std::wstring exeDir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? L"." : p.substr(0, s);
}

static void logLine(const char* fmt, ...) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, (exeDir() + L"\\testloader.log").c_str(), L"a") != 0 || !f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

void stage(const char* what) { if (g_enabled) logLine("stage: %s", what); }
void log(const char* fmt, ...) {
    if (!g_enabled) return;
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    logLine("%s", buf);
}

bool loadPayload(DWORD pid) {
    const std::wstring dll = exeDir() + L"\\payload_recon.dll";
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        logLine("payload_recon.dll not found next to the exe; nothing loaded");
        return false;
    }
    // The payload connects to 127.0.0.1:2000 as soon as its thread starts.
    if (!MainSession::waitListening(10000)) {
        logLine("listeners not up after 10 s; not loading");
        return false;
    }
    Sleep(250);   // let the port+2 settings server finish its own listen()

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                              PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                              FALSE, pid);
    if (!proc) { logLine("OpenProcess(%lu) failed: %lu", pid, GetLastError()); return false; }

    const SIZE_T bytes = (dll.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = false;
    if (remote && WriteProcessMemory(proc, remote, dll.c_str(), bytes, nullptr)) {
        auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
        HANDLE th = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
        if (th) {
            WaitForSingleObject(th, 15000);
            DWORD code = 0;
            GetExitCodeThread(th, &code);   // low 32 bits of the HMODULE
            ok = code != 0;
            logLine(ok ? "LoadLibraryW succeeded in pid %lu" :
                         "LoadLibraryW returned NULL in pid %lu (missing dependency? check the "
                         "DLL is x64 and jvm.dll is loaded)", pid);
            CloseHandle(th);
        } else {
            logLine("CreateRemoteThread failed: %lu", GetLastError());
        }
    } else {
        logLine("remote allocation/write failed: %lu", GetLastError());
    }
    if (remote) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return ok;
}

} // namespace TestLoader
