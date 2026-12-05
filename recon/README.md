# VapeLite reconstruction

Source of the VapeLite.exe reconstruction (`src/`) and its in-game payload DLL (`src/payload/`).
Message protocol between the two: `PROTOCOL.md`.

## Build (Visual Studio 18, x64; Temurin JDK 21 for the payload's JNI headers)

    cmake -S recon -B recon/build -G "Visual Studio 18 2026" -A x64
    cmake --build recon/build --config Release
    recon\src\payload\build_payload.bat

Both land in `build/` at the repository root: `VapeLite.exe`, `mappings/` and `payload_recon.dll`.
`recon/build` holds only intermediates and can be deleted at any time.
MinHook and the payload's Dear ImGui are vendored in `third_party/`.
