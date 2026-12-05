#include "Macros.h"
#include "../../core/Sync.h"
#include <ctime>
#include <algorithm>
#include <windows.h>

Macros& Macros::get() {
    static Macros instance;
    return instance;
}

// FUN_1400ae8c0: id = string of _time64(0) (FUN_1400ac0d0 → FUN_1400ac880), item = input,
// key 0, delay 0x32, no double click, dc delay 0.
Macro* Macros::add(const std::string& item) {
    auto m = std::make_unique<Macro>();
    m->id   = std::to_string((long long)_time64(nullptr));
    m->item = item;
    Macro* p = m.get();
    {
        std::lock_guard<std::mutex> lk(listLock);
        m_macros.push_back(std::move(m));
    }
    // FUN_1400ae8c0 add branch: Macro ctor, push_back (+0x4f8), memset of the input; +0x52a is
    // not written, so adding a macro sends nothing until a later edit / bind / delete.
    return p;
}

void Macros::remove(Macro* m) {
    // DEVIATION: FUN_1400af900 does not touch the selection (+0x530/+0x538); it deletes the
    // macro and leaves +0x530 dangling. Cleared here to avoid the use-after-free.
    if (selected == m) { selected = nullptr; settingsOpen = false; }
    std::lock_guard<std::mutex> lk(listLock);
    m_macros.erase(std::remove_if(m_macros.begin(), m_macros.end(),
                                  [&](const std::unique_ptr<Macro>& x) { return x.get() == m; }),
                   m_macros.end());
    dirty = true;
}

// FUN_1400ad090: clicking the open macro's handle closes the panel; another macro opens it.
void Macros::select(Macro* m) {
    if (selected == m && settingsOpen) settingsOpen = false;
    else if (!m) settingsOpen = false;
    else { selected = m; settingsOpen = true; }
}

void Macros::onInput(int key) {
    std::lock_guard<std::mutex> lk(listLock);
    for (auto& m : m_macros) {
        if (m->key == key) {
            std::lock_guard<std::mutex> lk(fireLock);
            fireQueue.push_back(m->id);
        }
        if (m->waitingKey && key != -100) {
            m->key = key;
            m->waitingKey = false;
            dirty = true;
        }
    }
}

// FUN_1400afab0 (the Macros entry's vtable+0x10): only the queued triggers (+0x510) go out,
// as message 106 (FUN_1400aceb0). The 105 list re-send (+0x52a) is done by the Macros page
// draw FUN_1400ae7a0 (GUI.cpp renderMacrosPage), not here.
void Macros::update() {
    std::lock_guard<std::mutex> lk(fireLock);
    if (!fireQueue.empty()) Sync::fireMacros(fireQueue);
}
