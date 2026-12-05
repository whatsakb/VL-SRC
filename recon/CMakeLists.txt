cmake_minimum_required(VERSION 3.20)
project(VapeLite CXX)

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
