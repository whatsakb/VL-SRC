#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>

// Friends list: a std::vector<std::string> on the main client object (FUN_14019b560 →
// FUN_14000a4f0). Added from the Friends page (FUN_14002d550) and removed with its Delete
// button (FUN_14002d8f0); "Middleclick friends" (GUI settings) also adds to it.
// Both run the name through FUN_14002e200 — an in-place std::transform with a locale
// functor (lowercase; inferred) — and, with their 3rd argument set, FUN_14002db00 sends the
// whole list to the in-game component (message 104, Sync::friends). Bridge requests 16/17
// add/remove without resyncing; "Middleclick friends" is message 108 (Sync::middleClickFriend).
// Friends are not part of the profile JSON; the binary keeps no file for them.
class Friends {
public:
    static Friends& get() { static Friends f; return f; }

    std::vector<std::string>& list() { return m_names; }

    // FUN_14002d550(list, name, resync). The Friends page and middle-click pass 1; the
    // bridge requests and the profile loader pass 0.
    void add(std::string n, bool resync = true) {
        lower(n);
        m_names.push_back(n);
        if (resync) syncToGame();
    }
    // FUN_14002d8f0(list, name, resync): every stored entry is copied and lowercased
    // (FUN_14002e200); the first lowercased copy equal to `name` -- which is NOT lowercased --
    // is dropped, every other lowercased copy is kept, and the list is rebuilt from the kept
    // copies (so the remaining entries end up lowercased too).
    void remove(const std::string& n, bool resync = true) {
        std::vector<std::string> kept;
        bool dropped = false;
        for (const std::string& e : m_names) {
            std::string c = e;
            lower(c);
            if (!(n != c) && !dropped) dropped = true;
            else kept.push_back(c);
        }
        m_names.clear();
        for (const std::string& c : kept) m_names.push_back(c);
        if (resync) syncToGame();
    }
    bool isFriend(std::string n) const {
        lower(n);
        return std::find(m_names.begin(), m_names.end(), n) != m_names.end();
    }

private:
    static void syncToGame();      // FUN_14002db00 → Sync::friends (Sync.cpp)
    static void lower(std::string& s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    }
    std::vector<std::string> m_names;
};
