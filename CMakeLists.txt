cmake_minimum_required(VERSION 3.16)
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

# XSKKPI: the XJ380 API compatibility layer (xapi_* -> Linux syscalls + XJGUI).
option(XJGUI_BUILD_XSKKPI "Build the XSKKPI XJ380 API compatibility layer" ON)
if(XJGUI_BUILD_XSKKPI)
    # The library is libxsk: an application links -lxsk and gets the whole XJ380
    # API - enter_syscall's replacement, every xapi_* entry point, and headers
    # that keep their original names - without touching its source.
    add_library(xskkpi STATIC
        src/xskkpi/xskkpi.cpp
        src/xskkpi/console.cpp
        src/xskkpi/fs.cpp
        src/xskkpi/proc.cpp
        src/xskkpi/sys.cpp
        src/xskkpi/notify.cpp
        src/xskkpi/gui.cpp
        src/xskkpi/xapi_c.cpp)
    set_target_properties(xskkpi PROPERTIES OUTPUT_NAME xsk)
    add_library(xsk ALIAS xskkpi)
    target_link_libraries(xskkpi PUBLIC xjgui)
    target_include_directories(xskkpi PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include/xsk>
        $<INSTALL_INTERFACE:include>
        $<INSTALL_INTERFACE:include/xsk>)
    target_compile_features(xskkpi PUBLIC cxx_std_17)

    include(GNUInstallDirs)
    # libxjgui is static-only, so the window-system libraries it needs are not
    # "private": a consumer linking -lxjgui must link them too, and expecting
    # every consumer to know that is how pkg-config files become lies.
    set(XJGUI_PC_X11_LIBS "")
    if(XJGUI_BACKEND STREQUAL "x11")
        foreach(lib ${X11_LIBRARIES})
            string(APPEND XJGUI_PC_X11_LIBS " ${lib}")
        endforeach()
    endif()

    # xjgui.pc exists so that xsk.pc's "Requires: xjgui" resolves for consumers.
    configure_file(cmake/xjgui.pc.in ${CMAKE_CURRENT_BINARY_DIR}/xjgui.pc @ONLY)
    install(TARGETS xjgui ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(DIRECTORY include/xjgui DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/xjgui.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
    install(TARGETS xskkpi ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(DIRECTORY include/xskkpi include/xsk DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    configure_file(cmake/xsk.pc.in ${CMAKE_CURRENT_BINARY_DIR}/xsk.pc @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/xsk.pc
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

# The desktop environment, the dock and the applications.
option(XJGUI_BUILD_APPS "Build the XJGUI desktop, dock and applications" ON)
if(XJGUI_BUILD_APPS)
    add_subdirectory(apps)
endif()

if(XJGUI_BUILD_XSKKPI)
    add_subdirectory(tests)
endif()

option(XJGUI_BUILD_EXAMPLES "Build XJGUI examples" ON)
if(XJGUI_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()
