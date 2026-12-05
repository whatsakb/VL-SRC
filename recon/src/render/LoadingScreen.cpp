#include "LoadingScreen.h"
#include <cstring>

LoadingScreen& LoadingScreen::get() {
    static LoadingScreen instance;
    return instance;
}

// FUN_1400ab580: strncpy_s(DAT_1404fd000, 0x400, text, strlen(text)); DAT_1404fceec = 1.
void LoadingScreen::setError(const char* text) {
    {
        std::lock_guard<std::mutex> lk(m_lock);
        strncpy_s(m_errorText, sizeof(m_errorText), text, strlen(text));
    }
    m_error.store(true);
}

// FUN_1400ab5e0: returns DAT_1404fd000.
std::string LoadingScreen::error() const {
    std::lock_guard<std::mutex> lk(m_lock);
    return m_errorText;
}

// FUN_1400ab670: changed = (v != flag); flag = v; if (changed) Sleep(2000).
void LoadingScreen::setNonForge(bool v) {
    const bool changed = v != m_nonForge.load();
    m_nonForge.store(v);
    if (changed) Sleep(2000);
}
