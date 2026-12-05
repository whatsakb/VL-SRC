#pragma once
#include <mutex>
#include <vector>
#include <string>
#include <memory>

// One macro (0x328-byte object, ctor FUN_1400ac640). In the binary it is persisted in the
// profile JSON under "macros": { "<id>": { "item", "delay", "bind", "dc", "dcdelay" } }
// (loader FUN_140166eb0).
// The bridge ctor FUN_1400ac450 also fills three 0x100-byte key strings, id+"d" (+0x10),
// id+"dd" (+0x110), id+"dc" (+0x210); bridge request 8 returns them. They are derived from
// id here instead of being stored.
struct Macro {
    std::string id;                 // +0x00: map key, built from _time64() when the macro is added
    std::string item;               // +0x08: "item" — the name typed into "Add new macro"
    int         key        = 0;     // +0x310 "bind": VK code, or -100/-99/-98 (M1-M3),
                                    //        0x10000 (M5) / 0x20000 (M4) for mouse buttons
    int         dcDelay    = 0;     // +0x314 "dcdelay"
    bool        doubleClick= false; // +0x318 "dc"
    int         delay      = 50;    // +0x31c "delay" (new macros: 0x32)
    bool        waitingKey = false; // +0x320: bind button pressed, waiting for a key
};

// The "Macros" page feature (vtable 0x140443240, ctor FUN_1400acbd0 → DAT_1404fd408).
// It is a page (feature +0x12), NOT a module: it never appears in the module list.
//
// Sync with the in-game component (core/Sync.h): whenever the list changes FUN_1400acc80
// sends message 105 (item ^ 0x0B, id, delay, dc, dcdelay — not the bind). Binds stay in this
// process: a triggered macro's id goes into the queue at +0x510, and FUN_1400afab0 /
// FUN_1400aceb0 flush that queue as message 106, after which the game performs the action.
// The bind check that pushes into +0x510 is FUN_1400acf90(macros, key) (Macros::onInput), called
// from the keyboard dispatch (0x1400aa245) and the mouse dispatch FUN_1400bb1e0 (0x1400bb206).
class Macros {
public:
    static Macros& get();

    std::vector<std::unique_ptr<Macro>>& list() { return m_macros; }   // +0x4f8
    Macro* add(const std::string& item);          // FUN_1400ae8c0 "addmacro" branch
    void   remove(Macro* m);                      // FUN_1400af900
    void   select(Macro* m);                      // FUN_1400ad090

    Macro* selected     = nullptr;  // +0x530
    bool   settingsOpen = false;    // +0x538
    bool   dirty        = false;    // +0x52a: list changed → FUN_1400acc80 (sync)

    // FUN_1400acf90, called by both input hooks: every macro bound to `key` is queued at
    // +0x510; a macro waiting for its bind takes `key` (except M1, -100). The in-game action
    // itself is not part of VapeLite.exe; this process only sends message 106.
    void onInput(int key);

    std::vector<std::string> fireQueue;   // +0x510, flushed by FUN_1400afab0 (Sync::fireMacros)
    std::mutex fireLock;                  // onInput runs on the hook threads
    std::mutex listLock;                  // guards m_macros against onInput during add/remove/load
    void update();                        // FUN_1400afab0: queued triggers (106) only

private:
    Macros() = default;
    std::vector<std::unique_ptr<Macro>> m_macros;
};
