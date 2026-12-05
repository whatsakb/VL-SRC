#pragma once
// RECON TEST AID -- not part of the original. The original loads the payload with its own
// reflective loader (the payload export `tim`, PAYLOAD_UNDERSTANDING.md §36), which is
// deliberately not rebuilt. For testing, the exe can instead load payload_recon.dll (placed
// next to VapeLite.exe) into the game with a plain LoadLibraryW remote thread.
// On by default; VapeLite.exe --no-payload turns it off (main.cpp).
#include <windows.h>

namespace TestLoader {

void setEnabled(bool on);
bool enabled();

// Waits for MainSession's listeners, then loads <exe dir>\payload_recon.dll into `pid`.
// Results are appended to <exe dir>\testloader.log. Returns true when LoadLibraryW returned a
// non-null module in the target.
bool loadPayload(DWORD pid);

// Appends a line to testloader.log when enabled (startup stage markers).
void stage(const char* what);

// RECON DEBUG AID: printf-style line into testloader.log when enabled.
void log(const char* fmt, ...);

} // namespace TestLoader
