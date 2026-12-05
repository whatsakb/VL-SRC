# Payload reconstruction (`LiteDLL.dll`)

Reconstruction of the **injected in-game payload**, the half of Vape Lite that implements
module behaviour. `VapeLite.exe` (the rest of `recon/`) is only the loader / UI / settings
server; it contains no module logic.

Full analysis narrative: `dumps/javaw_inject/PAYLOAD_UNDERSTANDING.md`.
Extraction tooling + the class table: `dumps/payload_decomp/reference/`.
Whole-DLL decompile (3,065 bodies): `dumps/payload_decomp/functions/`.

## Architecture in one paragraph

The DLL is manually mapped into `javaw.exe` and driven through JNI. It connects two localhost
TCP channels back to the exe and **pulls** every module name, description and setting value
from it over the 27-opcode settings API — which is why no module names appear as strings in
the DLL. Modules are constructed locally with hardcoded ids (`+0x20c`, the same `ctx` the exe
uses). It registers handlers on Forge's event bus; each handler iterates the module container
and invokes a vtable slot **only on enabled modules** (`+0x08`). Rendering goes through its
own OpenGL calls and an embedded Dear ImGui.

## Layout of this directory

| file | contents |
|---|---|
| `Entry.cpp` | `tim` / DllMain → init thread (`FUN_180009b20`): attach, binder, handshake, registry, events, session loop, teardown (§31) |
| `Api.{h,cpp}` + `generated/*.inc` | class loading, version map, the 112-accessor binder (§30.1–30.2) |
| `Events.{h,cpp}` + `generated/ListenerClass.inc` | Forge listener class, RegisterNatives, event → slot dispatch (§30.3) |
| `Bridge.{h,cpp}` | exe connection: handshake, messages 101–114, overlay 1000–1004, username report (§29, §32) |
| `Macros.{h,cpp}` | macro executor (message 106, §32.1) |
| `Hooks.{h,cpp}` | detour installer (MinHook) + glfwPollEvents detour (§34) |
| `Helpers.{h,cpp}`, `Jni.h`, `PayloadModule.h` | shared helpers, JNI layer, module base + setting model |
| `modules/*` | all 22 registry entries (see Status), plus `ClickerBase`, `Raytrace`, `ModuleUtil`, `EntityClassify.h` |

## Slot → event map (variant B; §30.3)

| slot | hook | driven by |
|---|---|---|
| 1 / 2 | `onEnableJni` / `onEnable` | toggle on (slot 2, then slot 1) |
| 3 / 4 | `onDisableJni` / `onDisable` | toggle off (slot 4, then slot 3) |
| 5 | `onMouseEvent` | `MouseEvent` (< 0x1a) / `InputEvent$ClickInputEvent` (> 0x22) / glfwPollEvents detour (== 0x1a) |
| 6 | `onLivingUpdate` | `LivingUpdateEvent`, local player only |
| 7 | `onRender3D` | `RenderWorldLastEvent` |
| 10 / 11 | `onClientTick` / `onClientTick2` | `ClientTickEvent` START / END |
| 12 | `onPlayerTick` | `PlayerTickEvent` START, local player |
| 13 / 14 | `onRenderTickStart` / `onRenderTick` | `RenderTickEvent` START / END, player present |
| 16 / 23 | `holdOutgoing` / `onReceive` | WSASend / WSARecv detours (Blink), `Hooks.cpp` |
| 18 | `onProfilerSection` | variant A profiler sections only |
| 19 | `onRenderLiving` | `RenderLivingEvent$Specials$Pre` / `RenderNameplateEvent` |
| 20 | `onRenderOverlay2D` | `RenderGameOverlayEvent$Post`, type ALL |
| 0 | AimAssist `onSlot0` | **dispatcher not found** |
| 25 | destructor | — |
| 26–32 | clicker predicates (`ClickerBase`) | consulted by the click core `FUN_180015150` |

## Status

**Every payload module and feature is translated, and the whole tree builds and links with
`build_payload.bat` (MSVC, warning-clean).** It has run in real Forge 1.8.9 (see Testing).

Registry (FUN_1800285b0 order): -8 InGameGui, -4 GuiSettings (text GUI), 1 AutoClicker,
2 AimAssist, 3 Reach, 4 Velocity, 5 Throwpot, 6 Refill, 7 WTap, 8 Search, 0xa Nametags,
0xb Sprint, 0xc Tracers, 0xd Fullbright, 0xe Scaffold, 0xf ESP, 0x10 ChestSteal, 0x11 Hitboxes,
0x12 StorageESP, 0x13 RightClicker, 0x14 Blink, 0x15 JumpReset.

Known gaps (each marked `UNTRANSLATED:` or `NOTE` in the source):
- **Not rebuilt on purpose (stealth / anti-detection, documented only):** the reflective
  loader export `tim` (in-memory load, no module-list entry) and the legacy LWJGL listener
  detour (§30.3). Load the recon DLL with `LoadLibrary`; the port defaults to 2000. Test aid: put
  `payload_recon.dll` next to `VapeLite.exe` and start it with `--load-payload` (exe-side
  `core/TestLoader`, logs to `testloader.log`; not part of the original).
- **Vanilla mode:** translated (`VanillaEvents.*`). Not rebuilt: the random profiler-subclass
  name (anti-detection; recon uses a fixed name), the Windows 10+ jvm.dll-internals class-name
  path (recon uses JVMTI), and one last `loadClass` fallback.
- **Name tables (exe side):** the original exe's runtime-name tables are virtualized. The exe
  recon answers mapping requests from MCP/SRG files in `<exe>\mappings\<version>\`
  (joined.srg or joined.tsrg + fields.csv / methods.csv), else with the requested name, which
  only works on a deobfuscated (dev) client. A production Forge client needs those files.
- **Optional libraries:** detours need MinHook (`MINHOOK_DIR`), the in-game GUI needs
  Dear ImGui >= 1.91 (`IMGUI_DIR`, older falls back to stock widgets). Without MinHook,
  Blink, the 0x1a mouse feed and the GUI are inert.
- Nametags' slot 20 is unreachable in the original (entry count never raised). 1002 replies
  with the low 32 bits of the 0x110-byte GL snapshot (mv/proj/viewport) Nametags slot 7 fills
  (original: RenderState +0x28, 0x18015d39b); the exe reads it with ReadProcessMemory.
- Original bugs kept and commented (e.g. accessor 61 +0x98 never bound; accessor 24 static
  called as instance on >= 0x11). Recon safety guards where the original would crash are NOTE.
- **Testing (Forge 1.8.9, Java 8, MCP mappings installed; PAYLOAD_UNDERSTANDING §39):**
  load, handshake, mapping (286/286 lookups bound), event registration and delivery on the
  game thread, session, and a clean unload with the game still running -- repeated in the
  same JVM, with and without MinHook + ImGui. Not yet exercised: modules inside a world, the
  in-game GUI (the exe has no path that toggles feature -8 yet), vanilla mode, other versions.
- **Debug tracing:** build with `/DVAPE_TRACE` (`Trace.h`) to log stage markers to
  `%TEMP%\vape_trace.log`. Compiled out otherwise.

## How the payload reaches Java (the key to reading any hook)

Two tables hang off the app object:

| | contents |
|---|---|
| `app+0x38` (`app[7]`) | 0x558-byte **class** table — `FindClass` results, built by `FUN_18000ff80` |
| `app+0x40` (`app[8]`) | 0x380-byte **accessor** table — built by `FUN_180104ef0` |

Each accessor is a per-class object bound to a jclass by `FUN_180011cd0(self, *(classTable) + off)`,
caching ids **by name** via `FUN_180011e00` (GetMethodID), `FUN_180012040` / `FUN_180135d60`
(GetFieldID, the latter obf-aware). A hook therefore reads
`*(*(app+0x40) + accessorIdx*8) + slotOffset`.

**`reference/api_map.txt` resolves all of this to real Java names** — 85 accessors, 370 ids,
regenerable with `reference/apimap.py`. Accessor indices seen so far: **2** = `entity/Entity`,
**3** = `EntityLivingBase`, **10** = `world/World`.

JNI call wrappers: `FUN_18000acd0` CallObjectMethodV, `FUN_1800edb80` CallBooleanMethodV,
`FUN_1800edbb0` CallFloatMethodV.

## Build

`build_payload.bat <src dir> <obj dir>` (MSVC; links ws2_32 and opengl32). Not part of the
exe's CMake target. The accessor table is regenerated with
`python -I dumps/payload_decomp/reference/apitable.py dumps/payload_decomp/functions recon/src/payload/generated`.

## Bridge (exe connection)
`Bridge.{h,cpp}`: wire primitives, the startup handshake (300 / 500 / version line), the
username report (21), and handlers for every exe→payload message: 101–114 and overlay
1000–1004. Channels: base port (default 2000), port+1 (push thread), port+2 (outbound).
