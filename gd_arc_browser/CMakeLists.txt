cmake_minimum_required(VERSION 3.20)
project(gd_arc_browser CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Single-config generators (MinGW Makefiles, Ninja) have no build type until
# one is named, and an unset type means no optimisation and no debug info --
# the worst of both. Multi-config generators (Visual Studio, Ninja Multi-Config)
# pick per-build and are left alone.
get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _multi_config AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Debug or Release" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# ---------------------------------------------------------------------------
# gd_core -- the format layer
#
# Everything that parses a Grim Dawn file and nothing that opens a window. The
# console harnesses in tools/ and the GUI browser both link this, so a parser
# fix reaches the tool that tests it without a second copy of the source list.
# ---------------------------------------------------------------------------
add_library(gd_core STATIC
    src/arc.cpp
    src/arz.cpp
    src/tpl.cpp
    src/texture.cpp
    src/mesh.cpp
    src/shaderpack.cpp
    src/map.cpp
    src/gameres.cpp
    src/qst.cpp
    src/cnv.cpp
    src/fnt.cpp
    src/pfx.cpp
    src/anm.cpp
    src/scriptable.cpp
    src/media.cpp
    src/audio.cpp
    src/ogg.cpp
    src/video.cpp
    src/theora.cpp
    src/third_party/stb_vorbis_impl.cpp
)

target_include_directories(gd_core PUBLIC src)

target_compile_definitions(gd_core PUBLIC
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(gd_core PUBLIC winmm shell32 ole32 uuid)

# ---------------------------------------------------------------------------
# the GUI browser
# ---------------------------------------------------------------------------
add_executable(gd_arc_browser WIN32
    src/main.cpp
    src/hexview.cpp
    src/imageview.cpp
    src/mediaview.cpp
    src/mapview.cpp
    src/meshview.cpp
    src/panel.cpp
    src/gizmo.cpp
)

target_link_libraries(gd_arc_browser PRIVATE
    gd_core comctl32 gdi32 msimg32 comdlg32 d3d11 dxgi)

if(NOT MSVC)
    target_link_options(gd_arc_browser PRIVATE -municode)
endif()

# ---------------------------------------------------------------------------
# console harnesses
#
# Each one is a single .cpp over gd_core. They are how the format work gets
# verified against a real install -- see docs/ for what each one checks.
# ---------------------------------------------------------------------------
set(GDARC_TOOLS
    arctest arcget arztest maptest reftest mattest mediatest
    meshdump mshscan scanall semscan sshtest texdump
    anmtest fnttest pfxtest qsttest
)

# meshdump and texdump take a narrow main(); every other harness takes wmain().
# -municode picks the wide entry point, so it goes on per target rather than
# globally -- applied to a narrow main() it leaves the entry symbol unresolved.
set(GDARC_NARROW_MAIN meshdump texdump)

foreach(tool IN LISTS GDARC_TOOLS)
    add_executable(${tool} tools/${tool}.cpp)
    target_include_directories(${tool} PRIVATE tools)
    target_link_libraries(${tool} PRIVATE gd_core)
    if(NOT MSVC AND NOT tool IN_LIST GDARC_NARROW_MAIN)
        target_link_options(${tool} PRIVATE -municode)
    endif()
    list(APPEND GDARC_TOOL_TARGETS ${tool})
endforeach()

# Build every harness with one target.
add_custom_target(tools DEPENDS ${GDARC_TOOL_TARGETS})

# ---------------------------------------------------------------------------
# compiler settings
# ---------------------------------------------------------------------------
# stb_vorbis is vendored third-party C compiled as C++; its warnings are not
# ours to fix, so the one file that builds it opts out of the noise.
set_source_files_properties(src/third_party/stb_vorbis_impl.cpp PROPERTIES
    COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>")

if(MSVC)
    target_compile_options(gd_core PUBLIC /W4 /permissive-)
    target_compile_options(gd_core PUBLIC "$<$<CONFIG:Debug>:/Od;/Zi>")
    target_compile_options(gd_core PUBLIC "$<$<CONFIG:Release>:/O2>")
else()
    target_compile_options(gd_core PUBLIC -Wall -Wextra -Wno-unknown-pragmas)
    target_compile_options(gd_core PUBLIC "$<$<CONFIG:Debug>:-O0;-g3>")
    target_compile_options(gd_core PUBLIC "$<$<CONFIG:Release>:-O2>")

    # Static-linking the runtime lets the .exe run without the MinGW DLLs
    # alongside it. The wide entry point (-municode) is per target, above.
    target_link_options(gd_core INTERFACE
        -static -static-libgcc -static-libstdc++)
endif()
