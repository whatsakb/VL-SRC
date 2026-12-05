@echo off
rem Builds the payload reconstruction to a DLL.
rem Usage: build_payload.bat [<this folder> <output folder>]
rem   defaults: this script's folder, and recon\build\payload_obj for the objects.
rem   The DLL is then copied next to VapeLite.exe (..\..\..\build).
rem Paths: VS 18 Community, Temurin 21.
rem MinHook (detours: Blink, the 0x1a mouse feed, the SwapBuffers GUI host) and Dear ImGui (the
rem in-game GUI windows) default to the copies vendored in recon\third_party; set MINHOOK_DIR /
rem IMGUI_DIR to override.
setlocal
set "SRC=%~1"
if "%SRC%"=="" set "SRC=%~dp0"
set "OUT=%~2"
if "%OUT%"=="" set "OUT=%~dp0..\..\build\payload_obj"
if not defined MINHOOK_DIR set "MINHOOK_DIR=%~dp0..\..\third_party\minhook"
if not defined IMGUI_DIR set "IMGUI_DIR=%~dp0..\..\third_party\imgui"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%SRC%"
if not exist "%OUT%" mkdir "%OUT%"
set HOOKDEF=
set HOOKLIB=
if exist "%MINHOOK_DIR%\include\MinHook.h" (
  set HOOKDEF=/DVAPE_HAVE_MINHOOK /I"%MINHOOK_DIR%\include"
  set HOOKLIB="%MINHOOK_DIR%\lib\libMinHook.x64.lib"
)
set GUIDEF=
set GUISRC=
if exist "%IMGUI_DIR%\imgui.cpp" (
  set GUIDEF=/DVAPE_HAVE_IMGUI /I"%IMGUI_DIR%" /I"%IMGUI_DIR%\backends"
  set GUISRC="%IMGUI_DIR%\imgui.cpp" "%IMGUI_DIR%\imgui_draw.cpp" "%IMGUI_DIR%\imgui_tables.cpp" "%IMGUI_DIR%\imgui_widgets.cpp" "%IMGUI_DIR%\backends\imgui_impl_opengl2.cpp"
)
cl /nologo /c /std:c++17 /O2 /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS %HOOKDEF% %GUIDEF% /I"C:\Program Files\Eclipse Adoptium\jdk-21.0.11.10-hotspot\include" /I"C:\Program Files\Eclipse Adoptium\jdk-21.0.11.10-hotspot\include\win32" /Fo"%OUT%\\" Helpers.cpp Bridge.cpp Api.cpp Events.cpp Entry.cpp Macros.cpp Hooks.cpp RenderState.cpp ImGuiHost.cpp Mapping.cpp VanillaEvents.cpp modules\*.cpp %GUISRC% || exit /b 1
link /nologo /DLL /ENTRY:payloadEntry /OUT:"%OUT%\payload_recon.dll" "%OUT%\*.obj" user32.lib gdi32.lib ws2_32.lib opengl32.lib %HOOKLIB% "C:\Program Files\Eclipse Adoptium\jdk-21.0.11.10-hotspot\lib\jvm.lib" || exit /b 1
if "%~2"=="" if exist "%~dp0..\..\..\build" copy /y "%OUT%\payload_recon.dll" "%~dp0..\..\..\build\" >nul
endlocal
