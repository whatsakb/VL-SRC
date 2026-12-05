#include "Timer.h"

Timer::Timer() {
    QueryPerformanceFrequency(&m_freq);
    QueryPerformanceCounter(&m_start);
}

void Timer::reset() {
    QueryPerformanceCounter(&m_start);
}

bool Timer::elapsed(int ms) const {
    return getElapsedMs() >= (double)ms;
}

double Timer::getElapsedMs() const {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)(now.QuadPart - m_start.QuadPart) * 1000.0 / (double)m_freq.QuadPart;
}
