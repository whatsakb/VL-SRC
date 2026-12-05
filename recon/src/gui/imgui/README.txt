Place Dear ImGui source files here.

Required files (from https://github.com/ocornut/imgui, any recent release):
  imgui.h
  imgui.cpp
  imgui_draw.cpp
  imgui_tables.cpp
  imgui_widgets.cpp
  imgui_internal.h
  imconfig.h
  imstb_rectpack.h
  imstb_textedit.h
  imstb_truetype.h
  backends/imgui_impl_opengl2.h  -> copy to this folder as imgui_impl_opengl2.h
  backends/imgui_impl_opengl2.cpp-> copy to this folder as imgui_impl_opengl2.cpp
  backends/imgui_impl_win32.h    -> copy to this folder as imgui_impl_win32.h
  backends/imgui_impl_win32.cpp  -> copy to this folder as imgui_impl_win32.cpp

The binary embeds ImGui (confirmed from decompilation of rendering functions).
VapeLite was built with MSVC and links opengl32.lib, so the opengl2 backend is correct.
