#pragma once
#include <windows.h>

class Timer {
public:
    Timer();
    void reset();
    bool elapsed(int ms) const;
    double getElapsedMs() const;

private:
    LARGE_INTEGER m_start;
    LARGE_INTEGER m_freq;
};
