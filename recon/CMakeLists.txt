cmake_minimum_required(VERSION 3.20)
project(VapeLite C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT MSVC)
    message(FATAL_ERROR "VapeLite requires MSVC (Visual Studio)")
endif()

# Architecture must be x64
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "VapeLite requires a 64-bit build (x64)")
endif()

# The finished build goes to <repo>/build (VapeLite.exe + mappings; the payload script copies
# payload_recon.dll there too). Intermediates stay in the CMake binary dir (recon/build).
set(VAPE_OUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../build)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${VAPE_OUT_DIR})
foreach(cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${cfg} ${VAPE_OUT_DIR})
endforeach()

add_compile_definitions(
    _WIN32_WINNT=0x0601
    WINVER=0x0601
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

# FreeType 2.9.0 (third_party/freetype, the official release, stock ftoption.h / ftmodule.h):
# the version and module set linked into the original (FT_New_Library stores 2.9.0; module
# table PTR_DAT_140408a60 = the stock ftmodule.h list). Used by the overlay font
# (render/OverlayFont.cpp, freetype-gl port). Source list = FreeType 2.9's own CMakeLists
# BASE_SRCS for WIN32, minus src/cache and src/bzip2 (not referenced).
set(FT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/freetype)
add_library(freetype STATIC
    ${FT_DIR}/src/autofit/autofit.c
    ${FT_DIR}/src/base/ftbase.c
    ${FT_DIR}/src/base/ftbbox.c
    ${FT_DIR}/src/base/ftbdf.c
    ${FT_DIR}/src/base/ftbitmap.c
    ${FT_DIR}/src/base/ftcid.c
    ${FT_DIR}/src/base/ftfntfmt.c
    ${FT_DIR}/src/base/ftfstype.c
    ${FT_DIR}/src/base/ftgasp.c
    ${FT_DIR}/src/base/ftglyph.c
    ${FT_DIR}/src/base/ftgxval.c
    ${FT_DIR}/src/base/ftinit.c
    ${FT_DIR}/src/base/ftlcdfil.c
    ${FT_DIR}/src/base/ftmm.c
    ${FT_DIR}/src/base/ftotval.c
    ${FT_DIR}/src/base/ftpatent.c
    ${FT_DIR}/src/base/ftpfr.c
    ${FT_DIR}/src/base/ftstroke.c
    ${FT_DIR}/src/base/ftsynth.c
    ${FT_DIR}/src/base/ftsystem.c
    ${FT_DIR}/src/base/fttype1.c
    ${FT_DIR}/src/base/ftwinfnt.c
    ${FT_DIR}/src/bdf/bdf.c
    ${FT_DIR}/src/cff/cff.c
    ${FT_DIR}/src/cid/type1cid.c
    ${FT_DIR}/src/gzip/ftgzip.c
    ${FT_DIR}/src/lzw/ftlzw.c
    ${FT_DIR}/src/pcf/pcf.c
    ${FT_DIR}/src/pfr/pfr.c
    ${FT_DIR}/src/psaux/psaux.c
    ${FT_DIR}/src/pshinter/pshinter.c
    ${FT_DIR}/src/psnames/psnames.c
    ${FT_DIR}/src/raster/raster.c
    ${FT_DIR}/src/sfnt/sfnt.c
    ${FT_DIR}/src/smooth/smooth.c
    ${FT_DIR}/src/truetype/truetype.c
    ${FT_DIR}/src/type1/type1.c
    ${FT_DIR}/src/type42/type42.c
    ${FT_DIR}/src/winfonts/winfnt.c
    ${FT_DIR}/builds/windows/ftdebug.c
)
target_include_directories(freetype PUBLIC ${FT_DIR}/include)
target_compile_definitions(freetype PRIVATE FT2_BUILD_LIBRARY)
# /Zc:__STDC__: with __STDC__ defined, ftconfig.h leaves FT_LONG64 undefined, which selects the
# 32-bit code paths (ftgrays' FT_UDIV cell walker, ftcalc fallbacks). The original's FreeType was
# built that way: its glyph bitmaps (read live from the original's atlas, 2026-12-05, sizes 12
# and 20, chars 32..126) match this build byte for byte, and differ by +-1 coverage on ~2% of
# pixels with the FT_LONG64 paths.
target_compile_options(freetype PRIVATE /W0 /Zc:__STDC__)

# Dear ImGui source (bundled under src/gui/imgui/)
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/gui/imgui)
set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_impl_opengl2.cpp
    ${IMGUI_DIR}/imgui_impl_win32.cpp
)

file(GLOB_RECURSE APP_SOURCES
    "src/*.cpp"
    "src/*.cc"
)

# Remove the ImGui sources from APP_SOURCES to avoid double compilation
list(REMOVE_ITEM APP_SOURCES ${IMGUI_SOURCES})
# src/payload is the in-game DLL (built by src/payload/build_payload.bat), not part of the exe.
list(FILTER APP_SOURCES EXCLUDE REGEX ".*/src/payload/.*")

# Textures (PE "PNG" resources, as in the original) and the embedded fonts
set(APP_RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/assets/resources.rc)

add_executable(VapeLite WIN32 ${APP_SOURCES} ${IMGUI_SOURCES} ${APP_RESOURCES})
# Runtime name mappings (<exe dir>\mappings\<version>\, MainSession.cpp)
add_custom_command(TARGET VapeLite POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets/mappings
            $<TARGET_FILE_DIR:VapeLite>/mappings)

target_include_directories(VapeLite PRIVATE
    include
    src
    ${IMGUI_DIR}
)

target_link_libraries(VapeLite PRIVATE
    freetype
    kernel32
    user32
    gdi32
    opengl32
    ole32
    windowscodecs
    ws2_32
    winhttp
    wininet
    advapi32
    shell32
    imm32
    bcrypt
    dwmapi
    iphlpapi
    ole32
)

target_compile_options(VapeLite PRIVATE
    /W3
    /MP
    /EHsc
    /Zi
)

target_link_options(VapeLite PRIVATE
    /SUBSYSTEM:WINDOWS
    /MACHINE:X64
    /DEBUG
)
