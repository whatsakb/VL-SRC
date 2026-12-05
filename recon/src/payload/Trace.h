#pragma once
// RECON DEBUG AID -- not part of the original. Compiled in only with /DVAPE_TRACE: appends
// stage markers to %TEMP%\vape_trace.log so a silent JVM exit can be located.
#ifdef VAPE_TRACE
#include <winsock2.h>
#include <windows.h>
#include <cstdio>
#define VTRACE(...) do { char vtp[MAX_PATH]; GetTempPathA(MAX_PATH, vtp); strcat_s(vtp, "vape_trace.log"); \
    FILE* vtf = nullptr; if (fopen_s(&vtf, vtp, "a") == 0 && vtf) { fprintf(vtf, "[%lu] ", GetCurrentThreadId()); \
    fprintf(vtf, __VA_ARGS__); fputc('\n', vtf); fclose(vtf); } } while (0)
#include <jni.h>
namespace payload { void traceJavaException(JNIEnv* env, const char* tag); }
#else
#define VTRACE(...) do {} while (0)
#endif
