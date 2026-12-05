# VapeLite.exe ↔ in-game component protocol

Everything below is read from VapeLite.exe (devirtualized). The in-game component that
implements the modules is **not in VapeLite.exe**, and the code that delivers it and opens
the main connection is virtualized and was not recovered. This file is the contract the
in-game side must speak.

## Wire format (FUN_14017e130 family)

TCP, loopback. Server: getaddrinfo(NULL, port, AI_PASSIVE, AF_INET, SOCK_STREAM, TCP),
bind, listen; accept-once (FUN_14017e3a0) closes the listener.

| Primitive | Function | Encoding |
|-----------|----------|----------|
| sendLine  | FUN_14017e490 | bytes + `\n` |
| sendInt   | FUN_14017e550 | `"%i"` + `\n` |
| sendBlob  | FUN_14017e5c0 | `"%i\n"` length, then raw bytes |
| recvLine  | FUN_14017e750 | 1 byte at a time (MSG_WAITALL) until `\n` |
| recvInt   | FUN_14017e960 | atoi(recvLine) |
| recvInts  | FUN_14017e8c0 | 4-byte length, then raw bytes |

Strings are sent with sendLine unless noted otherwise.

Ids used below:
- **ctx**: the module id (module +0x08). Only ESP = 0xf is evidenced. Non-module features use negative ids (Search Blocks −6).
- **idx**: the setting index (setting +0x210).
- **Config key**: `sprintf("%s%i%i", name, ctx, idx)`.

## 1. Main connection: pushes from VapeLite.exe (main object +8)

| Id | Sender | Payload |
|----|--------|---------|
| 100 | FUN_140026fb0 | (overlay socket ping) |
| 101 | FUN_1400b37e0 | module id, `"1"/"0"` enabled, `"1"/"0"` from key; if from key, **recvInt** (0 = refused) |
| 102 | (virtualized; format from payload FUN_18015ca50) | module id, setting idx, int value. Recon: Sync::intValue |
| 103 | (virtualized; format from payload FUN_18015acf0) | module id, setting idx, `1`/`0`. Recon: Sync::boolValue |
| 104 | FUN_14002db00 | count, key (rand 10..20), then every friend name with each byte ^ key |
| 105 | FUN_1400acc80 | count, then per macro: item (lower-cased, each byte ^ 0x0B), id, delay, dc, dcdelay |
| 106 | FUN_1400aceb0 | count, macro ids to fire (skipped while main +0x31 is set) |
| 108 | FUN_14002d5d0 | (no args) → **recvLine** name; lower-case, ^ 9, toggle friend (resyncs 104) |
| 110 | FUN_140181a20 | "Sync settings": **recvInts** profile blob (60 s cooldown) |
| 111 | FUN_140029550 | ctx, idx, `"1"/"0"` enabled, count, items |
| 112 | FUN_140022840 | ctx, idx, selected option |
| 113 | FUN_14016c960 | count, then per block: block id, id, name, enabled, r·255, g·255, b·255 |
| 114 | FUN_14001ec70 | ctx, idx, hue·100, sat·100, vib·100, opacity·100, rainbow |

The exe senders for bool and int changes (FUN_14001c430, FUN_140180f30) are virtualized. Ids 102/103 and their payloads come from the payload's receivers (PAYLOAD_UNDERSTANDING.md §29). The payload also accepts **107**, an older Search Blocks format (113 without the name); no exe sender for it is known. Message 110 is answered by the payload with its in-game ImGui ini blob (ImGui::SaveIniSettingsToMemory), which is what the exe stores as the profile "guisettings".

**Startup:** see "Startup and name mapping" below. CORRECTED 2026-12-02: the exe does NOT end its initial push with 100. The payload's `initialSync` is its whole session loop; **100 on the main connection unloads the payload**.

## Startup and name mapping (main connection, base port)

Derived from the payload (FUN_180009b20 and callees); the exe's side is virtualized and is rebuilt in `src/core/MainSession.cpp` (recon substitute). Ports, from the payload: **base** (default 2000) main, **base+1** overlay/push (payload push thread FUN_18000a210 ↔ exe overlay socket FUN_140026f50), **base+2** settings API (payload outbound DAT_1802e1c48 ↔ exe FUN_14019b5f0). The payload connects base+1 and base+2 between steps 5 and 6, so the exe must already listen on all three. "xor" = every byte XOR the low byte of the 300 reply.

| Step | Payload → exe | Exe → payload | Payload source |
|---|---|---|---|
| 1 | `400`, verdict: `200` ok · `201` unsupported (stops) · `202`, n, n version strings (stops) | — | FUN_180025630, FUN_180025540 |
| 2 | `300` | int (low byte = XOR key) | FUN_180009b20 → conn+0x18 |
| 3 | `500`, version line | — | FUN_180025c80 |
| 4a | requests, no reply yet: `42` xor(class) [obfuscated vanilla only]; `8`/`43` xor(class), xor(field); `9`/`44` xor(class), xor(method) — 8/9 on Forge, 43/44 vanilla | — | FUN_180026800, FUN_180135d60, FUN_180025f00 |
| 4b | `200` | one xor line per queued request, in order: 42 → runtime class name; 8/43 → runtime field name; 9/44 → `name:descriptor` (the payload keeps the part before `:` and requires the `:`) | FUN_180026760, FUN_1800116e0, FUN_180135d60, FUN_180025f00 |
| 5 | `21`, xor(account name) | — | FUN_180009800 |
| 6 | `100` (payload now in its session loop) | section 1 messages; `100` = unload | FUN_180009b20 |

Obfuscated vanilla runs 4a/4b twice (classes, then members). A request is only sent for members whose obf flag is set: ctx+0x21 == 0, i.e. any client that is not a deobfuscated (MCP-named) vanilla client. On Forge (classes deobfuscated, members SRG) the exe supplies SRG names; class lookups on Forge never ask.

The original exe's mapping tables are virtualized. The recon loads `<exe dir>\mappings\<version line>\` — `joined.srg` (≤ 1.12) or `joined.tsrg` (tsrg v1, 1.13+) plus MCP `fields.csv` / `methods.csv` — and answers every name it does not find with the requested name itself (right for a deobfuscated development client). Members are matched on the requested owner, else on the first class declaring that MCP name. The 300 key (random 10..20), the initial push (104, 105, 113, then 103/102/112/114/111 per setting, then 101 for enabled modules) and the module ids filled in by name are recon choices; the original's are virtualized.

**When each push is sent**

- **101:** every queued toggle, from the GUI click or a bind.
  - Bind press (FUN_1400b80c0): toggles, or enables in hold mode.
  - Bind release (FUN_1400b8140): disables in hold mode.
- **104:** friend add or remove with resync.
- **105:** the macro list changed (Macros +0x52a).
- **106:** a macro's bind fired (FUN_1400acf90).
  - From the keyboard: key-down only.
  - From the mouse: both press and release.
- **108:** middle click while "Middleclick friends" is on.
- **111:** whitelist edit, profile load, or remove(…, resync).
- **112:** enum or Team Color change.
- **113:** Search Blocks page edit, or profile load.
- **114:** colour edit, or every rainbow tick while the module is enabled.

## 2. Settings API channel (FUN_14019b5f0, port DAT_1404fe158)

The in-game side sends a request id, then its arguments, and reads the reply.
- Loop: FUN_14017bae0. Id 0 ends the loop; an unknown id sleeps forever.

| Id | Request → reply |
|----|-----------------|
| 1 | setEnabled(module, v) |
| 2 | module name |
| 3 | module description (+0x234) |
| 4 | getBool(mod, idx) → name, key, value (`"-"`,`"-"`,0 if missing) |
| 5 | getInt(mod, idx) → name, key, min, max, float flag (+0x25a), value |
| 6 | setBool |
| 7 | setInt (vtable +0x40(v, 1)) |
| 8 | getMacro(id) → key name, delay, dc, dcdelay |
| 9 | addMacro(id, item, bind) |
| 10 | removeMacro(id) |
| 11 | updateMacro(id, delay, dc, dcdelay) |
| 12 | getSearchBlock(id) → name, block id, h, s, v ·100 |
| 13 | setSearchBlockColor |
| 14 | removeSearchBlock |
| 15 | addSearchBlock(id, name) |
| 16 | addFriend (no resync) |
| 17 | removeFriend (no resync) |
| 20 | profile `"guisettings"` JSON blob |
| 21 | getWhitelist → string (+0x350) |
| 22 | setWhitelist(mod, idx, on, n, items) |
| 23 | getEnum → name, key, selected, count, options |
| 24 | setEnum |
| 25 | module category (+0x4a8: 0 Combat, 1 Render, 2 Utility) |
| 26 | getColor → name, key, hue·100, sat·100, vib·100 |
| 27 | setColor: reads 4 ints, does nothing |

Per-module setting lists are keyed on idx:
- +0x490 enum and colour
- +0x4b0 int
- +0x4c8 bool
- +0x4e0 whitelist

## 3. Overlay feeds (socket DAT_1404fced8, FUN_140026f50(port))

| Id | Sender | Condition |
|----|--------|-----------|
| 1000 | FUN_14016b730 | Search X markers, Overlay mode |
| 1001 / 1002 | FUN_1400bc200 | Nametags list / GL matrices address, Overlay mode |
| 1003 | FUN_140152500 | Text GUI, Mode ≠ External, when dirty: x, y, module list |
| 1004 | FUN_140027c60 | ESP 2D boxes, Mode == "2D External" |

Payload side (PAYLOAD_UNDERSTANDING.md §32.2): 1000, 1001, 1002 and 1004 are requests that the
payload answers with an int32 byte length followed by int32 words (Search markers, Nametags
entities, the address of its render snapshot + 0x28, ESP boxes). 1003 is a line message: x, y,
then, the first time only, the payload replies "1" and the exe sends count × (module id,
colour, display name).

## Loader relay (FUN_14017ae60), auth side, not rebuilt

- Loops until id 0x65. An unknown id prints "unhandled packet %i" and sleeps forever.
- Status ids:
  - 200 → loading stage 8;
  - 0xc9 → "Minecraft Forge is required to run";
  - 0xca → unsupported Forge list;
  - 0xcb → compatibility mode.
