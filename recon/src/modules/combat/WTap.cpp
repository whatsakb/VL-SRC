#include "WTap.h"

// REWRITTEN 2026-12-02 from both binaries. The previous version (bool "Vertical" idx 0,
// "Tick delay", a float Active distance 1..20, Post/Press Delay 0..500) was guessed and is
// wrong on almost every point. "Vertical" and "Tick delay" were never WTap settings:
// "Tick delay" is Velocity's (its only code reference is Velocity's ctor, 0x1401807be).
//
// Exe ctor FUN_1401808e0. A VM dispatch stub sits at 0x140180943-0x14018096c, but the
// original code RESUMES after it -- Ghidra and the earlier capstone pass stopped at the
// stub's `ret`. Disassembling on from 0x140180975:
//   setting 1  addInt FUN_140180de0, idx 0 (xor r8d,r8d). Its name/desc/min/max/default were
//              loaded inside the stubbed bytes and are lost. Attribution by elimination:
//              the only WTap strings with no surviving code reference are "Press Delay" and
//              "Delay between key presses within a wtap set".
//   setting 2  FUN_140180de0(obj, ctx, 2, 0, 1000, 200, "Post Delay",
//                            "Delay between each wtap set")
//   setting 3  FUN_140164850(obj, "Active distance", ctx, 1, min 1, max 600, lo 1, hi 350,
//                            "Distance from player to be active from", isFloat 1, scale 1)
//              hundredths -> 0.01..6.00, default 0.01..3.50.
//              FUN_140164850 = addRange(obj, name, ctx, idx, min, max, defLo, defHi, desc,
//              isFloat, scale); this decoding reproduces AimAssist Distance (0..8, 0..5),
//              ChestSteal Delay (0..300, 150..200) and both CPS ranges (1..20, 7..13).
//
// Payload counterpart = module id 0x7 (ctor in FUN_1800285b0):
//   int idx 0 default 50, range idx 1 (1, 3500), int idx 2 default 200.
// Same three settings, same types and indices; Post Delay's 200 matches the exe exactly.
// Behaviour (FUN_1800ec540) confirms it: when a target is within the Active distance band
// and under 60 degrees off-crosshair, it releases and re-presses keyBindForward (W) twice,
// sleeping (rand 10..20 + int0) ms between each key event -- so int0 IS the within-set press
// delay -- then sleeps int2 ms (Post Delay) before the next set.
// So 0x7 = WTap, and Press Delay's default is 50 (payload). Its min/max 0..1000 are
// CONFIRMED by the original exe's settings API ("Press Delay","Press Delay70",0,1000,0,50;
// dumps/original_probe, 2026-12-02).
//
// Known discrepancy: the payload's range default lo is 1 (0.001 at /1000) while the exe's is
// 1 (0.01 at /100). The hi values agree (350 -> 3.5, 3500 -> 3.5). Sync sends the exe value.
WTap::WTap() : Module("WTap", Category::Combat) {
    // Order = the ctor's call order above (settings 1, 2, 3) and the original's settings
    // vector: Press Delay, Post Delay, Active distance (dynamic: dumps/original_probe/
    // registry_live_2026-12-03.json, WTap j0-j2; int defaults +0x248 = 50 / 200). The recon
    // had Active distance second.
    m_pressDelay     = addInt("Press Delay", 50, 0, 1000, 1,
                              "Delay between key presses within a wtap set", 0);
    m_postDelay      = addInt("Post Delay", 200, 0, 1000, 1,
                              "Delay between each wtap set", 2);
    m_activeDistance = addRange("Active distance", 0.01f, 3.5f, 0.01f, 6.0f,
                                "Distance from player to be active from", 1);
    // float flag 1 (hundredths): the original serves its halves with min 1, max 600
    // (settings-API probe, 2026-12-02)
    m_activeDistance->hundredths = true;
    m_activeDistance->precision = 1;   // FUN_140164850 param 11 ("scale 1")
}

void WTap::onUpdate() {
    if (!m_enabled) return;
    // Not in VapeLite.exe: module behaviour runs in the in-game component this process
    // syncs settings to (core/Sync.h, core/SettingsApi.h). Nothing to reconstruct here.
}
