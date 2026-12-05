#pragma once
// Startup version check + runtime-name mapping on the MAIN connection (the exe supplies the
// runtime names of obfuscated members). PAYLOAD_UNDERSTANDING.md §37. Everything here was read
// from vape_payload.dll; addresses cite the original.
//
// ======================= WIRE CONTRACT (payload <-> exe, main port) =======================
// Line protocol as everywhere: decimal text / strings + "\n" (FUN_180164c90). "xor(s)" = s with
// every byte XORed with K (FUN_180164d30: length taken once, all bytes XORed), K = low byte
// of the int the exe answered to 300. The RECEIVING side (FUN_180025f00 / FUN_180135d60 /
// FUN_180026800) XORs in place with strlen() re-evaluated each step, so a received byte that
// decodes to NUL ends the string there: the exe should pick a K that occurs in no name.
// Order of one session (FUN_180009b20 -> FUN_180171580):
//
//  1. VERSION CHECK (FUN_180025630), before anything else. payload -> exe:
//       Forge, ForgeVersion's number N is in the version map ..... 400, 200
//       Forge, N not in the map ................................. 400, 202, 12, then the 12
//          exact version strings in key order (plain lines):  1.7.10 1.8 1.8.9 1.9.4 1.10.2
//          1.11 1.11.2 1.12 1.12.2 1.14.4 1.16.4 1.16.5          -> session ends (no 300)
//       ForgeVersion class missing (vanilla): window title has 1.7.10 / 1.8.9 / 1.14.4
//          .......................................................... 400, 200
//          none of them ........................................... 400, 201 -> session ends
//     The exe sends nothing in this step.
//  2. HANDSHAKE: payload 300; exe replies one int (K = its low byte); payload 500, version
//     name line (Api::versionName). (Bridge.cpp handshake.)
//  3. NAME MAPPING (FUN_180171580 builds the class and accessor tables TWICE).
//     Forge (the only launcher mode the recon binds):
//       REQUEST PASS: for every member lookup the version's path through the accessor
//         ctors makes whose obf flag is set, in the original's call order (FUN_180104ef0's
//         ctor order -- itself version-branched -- then call order inside each ctor):
//           field  : 8,  xor(owner class), xor(member name)      (FUN_180135d60)
//           method : 9,  xor(owner class), xor(member name)      (FUN_180025f00)
//         owner class = the class-table name of the class object the binder gets, slashed
//         ("net/minecraft/client/Minecraft"; for FUN_180011ec0 / f80 lookups that is another
//         class-table entry than the ctor's own, e.g. Entity for EntityLivingBase's getLook);
//         member name = the one MCP/SRG spelling the binary passes on that version's path.
//         The payload reads NOTHING during this pass.
//       then payload sends 200                                       (FUN_180026760(ctx, 0))
//       RECEIVE PASS: the payload reads exactly ONE xor'd line per request, in request order:
//           field  : the runtime field name
//           method : "name:descriptor" -- only the text before the first ':' is used; a line
//                    without ':' yields an EMPTY name (the lookup then fails).
//         The exe may write its replies as the requests arrive or after the 200; the payload
//         only starts reading after it has sent the 200. Unknown member: reply the request's
//         own name ("name:" for methods) to keep the lookup working on a deobfuscated client.
//     Vanilla mode (ctx+0x54; bound by Api::bindTables, events in VanillaEvents.cpp):
//       before the request pass, a CLASS request pass: FUN_18000ff80(table, 0) walks the
//       class registrations in its own call order for the version (vanillaClassOrder below,
//       recovered by walking the builder's machine code per version) and, for every name not
//       containing "net/minecraftforge" / "cpw/mods" (java.* included), sends
//       42, xor(deobf class name) (FUN_1800116e0 -> FUN_180026800); then 200
//       (FUN_180026760(ctx, 1): ctx+0 = 1) -- sent even for a deobfuscated client, whose
//       class binder resolves directly and requests nothing; then FUN_18000ff80(table, 1)
//       reads one xor'd runtime class name per such call ('.' -> '/') and stores the class
//       it resolves at the call's offset (later calls overwrite earlier ones). Field/method
//       requests use 43 / 44 instead of 8 / 9; then 200 again and the member receive pass.
//  4. 21 + xor(username) (FUN_180009800), app start, 100 ... (Bridge.cpp, Entry.cpp).
//
// Which lookups run and are flagged (generated/ApiTable.inc: `when` = the exact branch
// condition from the ctor and builder decompiles, `obf` = the flag):
// every binder applies `ctx+0x21 == 0 ? flag : 0`; ctx+0x21 is set only for a deobfuscated
// vanilla client (FUN_180024bb0), so on Forge the flag is the binder argument:
//   '1' always   'V' vanilla only (DAT_1802d6f01)   'G' version < 0x1a || > 0x22   '0' never
// The recon sends exactly the original's sequence of requests for the running version.
// One difference: a lookup on a class-table entry that was not found is skipped (the original
// dereferences it unchecked and would crash).
//
// ======================= ctx flags (FUN_1800254d0 object) =================================
// FUN_180024bb0 sets the launcher modes:
//   Forge / modlauncher found ............ ctx+0x55 = 1, ctx+0 = 1
//   "net/minecraft/client/Minecraft" found by a JVMTI class scan (deobfuscated vanilla
//     client) ............................. ctx+0x54 = ctx+0x21 = ctx+0x55 = ctx+0 = 1
//   neither (obfuscated vanilla) .......... ctx+0x54 = 1, ctx+0 stays 0
// ctx+0 selects the pass: member binders (FUN_180135d60 / FUN_180025f00) REQUEST when it is
// set and RECEIVE when clear; the vanilla class binder FUN_1800116e0 is the other way round.
//
// ======================= "variant A" is dead code ==========================================
// FUN_180009b20 picks app FUN_180153f40 ("variant A") when ctx+0x20 != 0 and then sends 203 and
// "0"/"1". Nothing in the binary writes ctx+0x20 (every store after a FUN_1800254d0 call, every
// function receiving the ctx and the wide stores over +0x20 were checked; only the ctor's
// zeroing touches it), so variant A, the 203 reply and FUN_180025c80's "Unsupported" string
// are unreachable and not rebuilt. For the record, FUN_180153f40: vtable 0x1801de4e8; sets
// state+0x11 = 1; container vtable 0x1801de228 ([2] = FUN_18014fcd0); JVMTI GetLoadedClasses
// scan (FUN_1801662b0 / FUN_180138bf0); a 0xd8 state FUN_180137ff0 (+0xd0 = the reply flag);
// when +0xd0 == 0 it MinHooks opengl32!glScalef -> FUN_1801543f0 and glPopMatrix ->
// FUN_180154480 for Nametags (module id 10).
//
// Vanilla event delivery (ctx+0x54, inside variant B): FUN_180171580 starts FUN_180171d40 ->
// FUN_1801566d0, which instruments the game profiler through JVMTI (ClassFileLoadHook
// FUN_180155e70, RetransformClasses, class-file rewriter FUN_1801576f0 and helpers, natives
// FUN_180155f90 / FUN_180156140 -> slot 18). Translated in VanillaEvents.{h,cpp}.
#include "Jni.h"
#include <string>

namespace payload {

class Connection;

namespace mapping {

struct LauncherFlags {
    bool requestMode = false;   // ctx+0x00 (see above for its two polarities)
    bool deobfClient = false;   // ctx+0x21
    bool vanilla     = false;   // ctx+0x54 (DAT_1802d6f01)
    int  version     = 0;       // ctx+0x50
};

// FUN_180024800 + the title probe of FUN_180025630: "Minecraft 1." then " Client" in this
// process's windows; "1.7.10" -> 0xd, "1.8.9" -> 0xf, "1.14.4" -> 0x1c, else 0.
int versionFromWindowTitle();

// FUN_180025630. forgeVersion = FUN_180025b30's number, 0 when the ForgeVersion class is
// missing (-> flags.vanilla, window path). Sends 400 + verdict; false = the session ends.
bool checkVersion(Connection& main, LauncherFlags& flags, bool forgeClassFound, int forgeVersion);

// FUN_18000ff80's registrations in call order for a vanilla version (window-title versions
// 0xd / 0xf / 0x1c only; nullptr otherwise). off = class-table byte offset.
struct VanillaClass { int off; const char* name; };
const VanillaClass* vanillaClassOrder(int version, size_t& count);
// FUN_1800116e0 vanilla branch: names it neither requests nor resolves (no table entry).
bool vanillaClassSkipped(const char* name);

// Does a lookup with this obf char ask the exe? (binder gate `ctx+0x21 == 0 ? flag : 0`)
bool needsMapping(char obf, const LauncherFlags& f);

class MappingSession {
public:
    MappingSession(Connection& main, LauncherFlags& flags) : m_c(main), m_f(flags) {}

    void switchPass(bool requestMode);                                  // FUN_180026760

    void requestClass(const std::string& deobfName);                    // FUN_180026800 (42)
    std::string receiveClass();                                         // FUN_1800116e0

    void requestField(const std::string& owner, const std::string& name);   // 8 / 43
    void requestMethod(const std::string& owner, const std::string& name);  // 9 / 44
    std::string receiveField();                                         // FUN_180135d60
    std::string receiveMethod();                                        // FUN_180025f00

private:
    std::string recvXor();
    Connection& m_c;
    LauncherFlags& m_f;
};

} // namespace mapping
} // namespace payload
