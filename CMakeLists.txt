cmake_minimum_required(VERSION 3.16)

# A configure run inside the source tree puts executables next to the source
# directories that share their names — apps/xskkpi-demo is both a directory of
# sources and, in older trees, a target, so the link step fails with "cannot open
# output file xskkpi-demo: is a directory". Refuse, and say what to type instead.
if(CMAKE_BINARY_DIR STREQUAL CMAKE_SOURCE_DIR)
    message(FATAL_ERROR
        "Refusing to configure inside the source tree.\n"
        "Use an out-of-source build directory:\n"
        "  rm -f CMakeCache.txt Makefile cmake_install.cmake && rm -rf CMakeFiles apps/CMakeFiles\n"
        "  cmake -S . -B build && make -C build\n"
        "or simply: make            (the root GNUmakefile does this)")
endif()

project(XJGUI CXX)

# ---------------------------------------------------------------------------
# XJGUI: a small, self-contained, cross-platform GUI framework for UNIX-like
# systems. The portable core has zero OS/display dependencies; only the
# Platform Abstraction Layer (platform.h) is implemented per system.
#
# Backend selection:
#   -DXJGUI_BACKEND=x11   -> X11 (default when libX11 is available)
#   -DXJGUI_BACKEND=sdl2  -> SDL2
#   -DXJGUI_BACKEND=sdl3  -> SDL3
#   -DXJGUI_BACKEND=stub  -> headless template backend (always builds)
#   -DXJGUI_BACKEND=auto  -> x11 if found, else sdl2, else stub (default)
# ---------------------------------------------------------------------------

# Every executable lands in <build>/bin, so a target name can never collide with
# a source directory of the same name and the paths are worth documenting.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(XJGUI_BACKEND "auto" CACHE STRING "x11 | sdl2 | sdl3 | stub | auto")

if(XJGUI_BACKEND STREQUAL "auto")
    find_package(X11 QUIET)
    if(X11_FOUND)
        set(XJGUI_BACKEND "x11")
    else()
        find_package(SDL2 QUIET)
        if(SDL2_FOUND)
            set(XJGUI_BACKEND "sdl2")
        else()
            set(XJGUI_BACKEND "stub")
        endif()
    endif()
endif()

find_package(Python3 REQUIRED)
find_package(ZLIB REQUIRED)

# Embed the bundled bitmap font as a C array (keeps the framework self-contained).
set(FONT_BIN "${CMAKE_CURRENT_SOURCE_DIR}/fonts/hankaku.bin")
set(FONT_INC "${CMAKE_CURRENT_BINARY_DIR}/font_data.inc")
add_custom_command(
    OUTPUT "${FONT_INC}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_font.py"
            "${FONT_BIN}" "${FONT_INC}"
    DEPENDS "${FONT_BIN}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_font.py"
    VERBATIM)

set(CORE_SRC
    src/draw.cpp
    src/simd.cpp
    src/font.cpp
    src/font_ttf.cpp
    src/widget.cpp
    src/window.cpp
    src/desktop.cpp
    src/resource.cpp
    src/cursor.cpp
    src/theme.cpp
    src/settings.cpp
    src/config.cpp
    src/freedesktop.cpp
    src/desktop_entry.cpp
    src/app_registry.cpp
    src/image/png.cpp
    src/image/png_write.cpp
    "${FONT_INC}")

add_library(xjgui STATIC ${CORE_SRC})
target_include_directories(xjgui PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_include_directories(xjgui PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_compile_definitions(xjgui PRIVATE
    "XJGUI_RESOURCE_ROOT=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
target_link_libraries(xjgui PUBLIC ZLIB::ZLIB)
target_compile_features(xjgui PUBLIC cxx_std_17)

if(XJGUI_BACKEND STREQUAL "x11")
    find_package(X11 REQUIRED)
    target_sources(xjgui PRIVATE src/platform/x11/platform_x11.cpp src/platform/x11/wm_x11.cpp)
    target_include_directories(xjgui PRIVATE ${X11_INCLUDE_DIR})
    target_link_libraries(xjgui PUBLIC ${X11_LIBRARIES})
    target_compile_definitions(xjgui PRIVATE XJGUI_BACKEND_X11=1)
    # libXext/Shape is optional: without a compositor a transparent panel window
    # cannot be ARGB, and a 1-bit shape mask is the only way to let the desktop
    # show through. Everything still builds (opaque panel) when it is missing.
    if(X11_Xext_FOUND)
        target_include_directories(xjgui PRIVATE ${X11_Xext_INCLUDE_PATH})
        target_link_libraries(xjgui PUBLIC ${X11_Xext_LIB})
        target_compile_definitions(xjgui PRIVATE XJGUI_HAVE_SHAPE=1)
        message(STATUS "XJGUI backend: x11 (shape mask available)")
    endif()
    message(STATUS "XJGUI backend: x11")
elseif(XJGUI_BACKEND STREQUAL "sdl2")
    find_package(SDL2 REQUIRED)
    target_sources(xjgui PRIVATE src/platform/sdl2/platform_sdl2.cpp)
    target_include_directories(xjgui PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(xjgui PUBLIC ${SDL2_LIBRARIES})
    target_compile_definitions(xjgui PRIVATE XJGUI_BACKEND_SDL2=1)
    message(STATUS "XJGUI backend: sdl2")
elseif(XJGUI_BACKEND STREQUAL "sdl3")
    find_package(SDL3 REQUIRED)
    target_sources(xjgui PRIVATE src/platform/sdl3/platform_sdl3.cpp)
    target_include_directories(xjgui PRIVATE ${SDL3_INCLUDE_DIRS})
    target_link_libraries(xjgui PUBLIC ${SDL3_LIBRARIES})
    target_compile_definitions(xjgui PRIVATE XJGUI_BACKEND_SDL3=1)
    message(STATUS "XJGUI backend: sdl3")
else()
    target_sources(xjgui PRIVATE src/platform/stub/platform_stub.cpp)
    target_compile_definitions(xjgui PRIVATE XJGUI_BACKEND_STUB=1)
    message(STATUS "XJGUI backend: stub")
endif()

# The XJ380 API compatibility layer lives in its own repository —
#   https://github.com/Real-GNOS/libxsk
# Point XSK_DIR at a checkout and it is built against this tree; the demo and
# self-tests ship with it, not here.
set(XSK_DIR "" CACHE PATH "libxsk checkout (Real-GNOS/libxsk)")
if(XSK_DIR)
    add_subdirectory(${XSK_DIR} ${CMAKE_BINARY_DIR}/libxsk)
endif()

# --- installing the toolkit --------------------------------------------------
# Unconditional on purpose. These rules used to sit inside `if(XSK_DIR)`, so
# installing libxsk from its own tree (XSK_XJGUI_DIR pointing here) produced
# /usr/local/lib/libxsk.a and nothing else: no libxjgui.a, no xjgui.pc, and a
# consumer's `-lxsk` then failed with hundreds of `undefined reference to
# xjgui::…` that pointed at the wrong repository. Whichever tree is the top
# level, `cmake --install` puts both archives and both .pc files in place.
option(XJGUI_INSTALL "Install libxjgui, its headers and xjgui.pc" ON)
if(XJGUI_INSTALL)
    include(GNUInstallDirs)
    # A static xjgui archive does not carry its system libraries with it, so the
    # .pc file publishes them; duplicates are collapsed because CMake's X11 lists
    # overlap (Xext appears in both X11_LIBRARIES and X11_Xext_LIB).
    set(xjgui_pc_libs "")
    if(XJGUI_BACKEND STREQUAL "x11")
        foreach(lib ${X11_LIBRARIES} ${X11_Xext_LIB})
            if(IS_ABSOLUTE ${lib})
                get_filename_component(name ${lib} NAME_WE)
                string(REGEX REPLACE "^lib" "" name ${name})
                set(lib "-l${name}")
            endif()
            list(FIND xjgui_pc_libs "${lib}" already)
            if(already EQUAL -1)
                list(APPEND xjgui_pc_libs "${lib}")
            endif()
        endforeach()
    endif()
    set(XJGUI_PC_X11_LIBS "")
    foreach(lib ${xjgui_pc_libs})
        string(APPEND XJGUI_PC_X11_LIBS " ${lib}")
    endforeach()
    configure_file(cmake/xjgui.pc.in ${CMAKE_CURRENT_BINARY_DIR}/xjgui.pc @ONLY)
    install(TARGETS xjgui ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(DIRECTORY include/xjgui DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/xjgui.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

# The desktop environment, the dock and the applications.
option(XJGUI_BUILD_APPS "Build the XJGUI desktop, dock and applications" ON)
if(XJGUI_BUILD_APPS)
    add_subdirectory(apps)
endif()

option(XJGUI_BUILD_EXAMPLES "Build XJGUI examples" ON)
if(XJGUI_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
