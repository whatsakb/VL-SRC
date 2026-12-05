#pragma once
#include <vector>
#include <memory>

class Connection;
class Module;

// "Overlay mode" renderers. Each pulls ready-made screen data from the in-game component
// over the overlay connection (Bridge::overlay()) and draws it on VapeLite's own transparent
// window. None of them reads game memory except Nametags, which copies the game's GL
// matrices from an address the game sends.
//
// Base: FUN_140027c40 (vtable 0x140442f50). +8 = height used for y flips, rewritten every
// 100 ms by FUN_140027120 as (game.bottom - 10) - (game.top + 35).
class OverlayFeed {
public:
    virtual ~OverlayFeed() = default;
    virtual bool draw(Connection* c) = 0;   // slot 0
    virtual bool isActive() = 0;            // slot 1
    int height = 0;                         // +8
};

// Search markers — FUN_14016b4a0, vtable 0x140446c10 {FUN_14016b730, FUN_14016baa0}.
class SearchFeed : public OverlayFeed {
public:
    SearchFeed();
    bool draw(Connection* c) override;
    bool isActive() override;
private:
    void fetch(Connection* c);              // FUN_14016b500, request 1000
    struct Entry { int x, y, behind, dist; unsigned packed; float r, g, b; };   // 0x20
    std::vector<Entry> m_entries;           // +0x14 (max 9999), count +0x10
    Module* m_module = nullptr;             // +0x4e218 "Search"
};

// Nametags — FUN_1400bbdb0, vtable 0x140443388 {FUN_1400bc200, FUN_1400bc630}.
class NametagsFeed : public OverlayFeed {
public:
    NametagsFeed();
    bool draw(Connection* c) override;
    bool isActive() override;
private:
    void fetchMatrices(Connection* c);      // FUN_1400bc150, request 1002 (once)
    void fetch(Connection* c);              // FUN_1400bbe80, request 1001
    struct Entry { double x, y, z, dist; char name[260]; };   // 0x130
    std::vector<Entry> m_entries;           // +0x18 (max 999), count +0x4a398
    bool m_haveMatrices = false;            // +0x4a39c
    int  m_matrixAddr   = 0;                // +0x4a3a0 (an int: the address is truncated)
    Module* m_module = nullptr;             // +0x10 "Nametags"
};

// Text GUI — FUN_140152490, vtable 0x140446548 {FUN_140152500, FUN_140152d10}.
class TextGuiFeed : public OverlayFeed {
public:
    bool draw(Connection* c) override;
    bool isActive() override;
    int  x = 4;                             // +0x18 (FUN_140027b00): dragged by FUN_140152560, profile "tgx"
    int  y = 4;                             // +0x1c (FUN_140027b10): profile "tgy"
    bool dirty = true;                      // +0x24
private:
    void sendInternal(Connection* c);       // FUN_140152be0, request 1003
};

// ESP 2D boxes — FUN_140027bf0, vtable 0x140442f60 {FUN_140027c60, FUN_140028050}.
class EspBoxFeed : public OverlayFeed {
public:
    EspBoxFeed();
    bool draw(Connection* c) override;
    bool isActive() override;
private:
    struct Box { int r, g, b; double x1, y2, x2, y1; };   // 0x30
    std::vector<Box> m_boxes;               // +0x18 (max 999), count +0xbb98
    Module* m_module = nullptr;             // +0x10 module id 0xf
};

namespace OverlayFeeds {
    // FUN_1400278d0: list DAT_1404fd948 in order Search, Nametags, Text GUI, ESP.
    void init();
    bool anyActive();
    void setHeight(int h);                  // FUN_140027120's per-feed +8 update
    // One frame of FUN_140027430: every active feed draws; returns true if any drew.
    bool frame(int overlayW, int overlayH);
    TextGuiFeed* textGui();                 // DAT_1404fcef0
}
