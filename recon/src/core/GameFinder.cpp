#include "GameFinder.h"
#include <tlhelp32.h>
#include <winternl.h>
#include <cstring>
#include <cwchar>
#include <cstdlib>

GameFinder& GameFinder::get() {
    static GameFinder instance;
    return instance;
}

// FUN_1400315e0: PROCESSENTRY32W::szExeFile must contain one of these.
bool GameFinder::isJavaProcessName(const wchar_t* exeName) {
    return wcsstr(exeName, L"javaw.exe") != nullptr
        || wcsstr(exeName, L"java.exe")  != nullptr
        || wcsstr(exeName, L"Paladium")  != nullptr;
}

// FUN_140025ac0: read the target's command line out of its PEB
// (NtQueryInformationProcess -> PEB.ProcessParameters -> CommandLine) and convert it
// to a narrow string. Returns a malloc'd buffer or nullptr; caller frees.
char* GameFinder::readCommandLine(DWORD pid) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!hProc) return nullptr;

    using NtQIP = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    auto query = reinterpret_cast<NtQIP>(
        GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationProcess"));

    char* result = nullptr;
    PROCESS_BASIC_INFORMATION pbi = {};
    if (query && query(hProc, ProcessBasicInformation, &pbi, sizeof(pbi), nullptr) == 0) {
        // x64 offsets, as selected by the binary for PROCESSOR_ARCHITECTURE_AMD64:
        // PEB+0x20 = ProcessParameters, RTL_USER_PROCESS_PARAMETERS+0x70 = CommandLine
        PVOID params = nullptr;
        if (ReadProcessMemory(hProc, (BYTE*)pbi.PebBaseAddress + 0x20,
                              &params, sizeof(params), nullptr)) {
            UNICODE_STRING cmd = {};
            if (ReadProcessMemory(hProc, (BYTE*)params + 0x70, &cmd, sizeof(cmd), nullptr)
                && cmd.Length > 0) {
                std::vector<wchar_t> wbuf(cmd.Length / sizeof(wchar_t) + 1, L'\0');
                if (ReadProcessMemory(hProc, cmd.Buffer, wbuf.data(), cmd.Length, nullptr)) {
                    size_t cap = cmd.Length + 1;
                    result = static_cast<char*>(calloc(cap, 1));
                    if (result) {
                        size_t conv = 0;
                        wcstombs_s(&conv, result, cap, wbuf.data(), _TRUNCATE);
                    }
                }
            }
        }
    }
    CloseHandle(hProc);
    return result;
}

struct PidWindow {
    DWORD pid;
    HWND  hwnd;
};

// FUN_1400312a0: first top-level window of the PID with a non-empty title.
// The binary does NOT check IsWindowVisible here.
BOOL CALLBACK GameFinder::enumWindowsCallback(HWND hwnd, LPARAM lParam) {
    auto* d = reinterpret_cast<PidWindow*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    char title[0x800];
    if (GetWindowTextA(hwnd, title, sizeof(title)) == 0) return TRUE;
    if (d->pid == pid) {
        d->hwnd = hwnd;
        SetLastError(0);
        return FALSE;
    }
    return TRUE;
}

// FUN_140031360
HWND GameFinder::findWindowOfPid(DWORD pid) {
    PidWindow d = { pid, nullptr };
    if (EnumWindows(enumWindowsCallback, reinterpret_cast<LPARAM>(&d)) || GetLastError() != 0)
        return nullptr;   // enumeration ran to completion -> no window for this PID
    return d.hwnd;
}

// FUN_140031470 (lambda of FUN_1400313d0): pid match, IsWindowVisible, non-empty title,
// class != "ConsoleWindowClass" -> SetLastError(-1), store the window, stop.
BOOL CALLBACK GameFinder::enumMainWindowCallback(HWND hwnd, LPARAM lParam) {
    auto* d = reinterpret_cast<PidWindow*>(lParam);
    DWORD pid = 0;
    if (!GetWindowThreadProcessId(hwnd, &pid)) return TRUE;
    if (pid != d->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    char title[0x400];
    if (GetWindowTextA(hwnd, title, 0x400) == 0) return TRUE;
    char cls[0x401] = {};
    GetClassNameA(hwnd, cls, 0x7de);   // count 0x7de as at 0x14003151a (class names are <= 256 chars)
    if (strcmp(cls, "ConsoleWindowClass") == 0) return TRUE;
    SetLastError((DWORD)-1);
    d->hwnd = hwnd;
    return FALSE;
}

// FUN_1400313d0
HWND GameFinder::mainWindowOfPid(DWORD pid) {
    PidWindow d = { pid, nullptr };
    if (EnumWindows(enumMainWindowCallback, reinterpret_cast<LPARAM>(&d)) == 0
        && GetLastError() == (DWORD)-1 && d.hwnd)
        return d.hwnd;
    return nullptr;
}

// FUN_1400aaa50
int GameFinder::autoPick() {
    std::vector<DWORD> v;
    v.reserve(0x18 / sizeof(DWORD));   // FUN_140004d20(&v, 0x18)
    scan(v);                           // FUN_140031660
    if (v.size() == 0) return 0;
    if (v.size() == 1) return static_cast<int>(v[0]);
    return -1;
}

bool GameFinder::find() {
    m_candidates.clear();
    scan(m_candidates);
    if (m_candidates.empty()) return false;
    // The binary hands the candidate list to its picker (FUN_140194190); this recon helper
    // takes the first entry.
    return select(m_candidates.front());
}

bool GameFinder::select(DWORD pid) {
    HWND  hwnd = findWindowOfPid(pid);
    if (!hwnd) return false;
    HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hProc) return false;

    if (m_process) CloseHandle(m_process);
    m_pid = pid;
    m_hwnd = hwnd;
    m_process = hProc;
    wchar_t wtitle[512] = {};
    GetWindowTextW(hwnd, wtitle, 511);
    m_windowTitle = wtitle;
    return true;
}

// FUN_140031660
void GameFinder::scan(std::vector<DWORD>& out) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (!Process32FirstW(snap, &pe)) {
        CloseHandle(snap);
        return;
    }

    do {
        if (!isJavaProcessName(pe.szExeFile)) continue;

        char* cmdLine = readCommandLine(pe.th32ProcessID);
        HWND  hwnd    = findWindowOfPid(pe.th32ProcessID);
        if (hwnd) {
            // Vanilla launcher passes -XX:HeapDumpPath=MojangTricksIntelDriversForPerformance...
            if (cmdLine && strstr(cmdLine, "MojangTricksIntelDriversForPerformance")) {
                out.push_back(pe.th32ProcessID);
            } else {
                char title[0x400] = {};
                GetWindowTextA(hwnd, title, sizeof(title));
                if (strstr(title, "Minecraft 1.") || strstr(title, "????")
                    || strstr(title, "Paladium") || strstr(title, " Client")) {
                    out.push_back(pe.th32ProcessID);
                } else {
                    char cls[0x100] = {};
                    GetClassNameA(hwnd, cls, sizeof(cls));
                    if (strcmp(cls, "LWJGL") == 0)
                        out.push_back(pe.th32ProcessID);
                }
            }
        }
        free(cmdLine);
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
}

bool GameFinder::waitForGame(int timeoutMs) {
    int elapsed = 0;
    while (!find()) {
        Sleep(50);
        elapsed += 50;
        if (timeoutMs > 0 && elapsed >= timeoutMs) return false;
    }
    return true;
}
