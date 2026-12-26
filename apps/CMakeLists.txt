# The XJGUI application tree.
#
# Two core binaries plus one binary per application:
#   xdesktopcore        background + start menu + window manager
#   xdesktop-dock       top shortcut bar + bottom dock panel
#   xdesktop-terminal   终端
#   xdesktop-texter     文本编辑器
#   xdesktop-fmanager   文件资源管理器
#   xdesktop-settings   系统设置
#   xdesktop-calc       计算器
#   xdesktop-about      关于 XJ380
#
# Everything shares apps/common, which holds the desktop<->application contract
# (content callbacks, the opener, the standalone runner).

add_library(xjguiapps STATIC
    common/app_shell.cpp
    terminal/terminal.cpp
    texter/texter.cpp
    filemanager/filemanager.cpp
    settings/settings.cpp
    calc/calc.cpp
    about/about.cpp)
target_link_libraries(xjguiapps PUBLIC xjgui)
target_compile_features(xjguiapps PUBLIC cxx_std_17)

function(xjgui_app target)
    add_executable(${target} ${ARGN})
    target_link_libraries(${target} PRIVATE xjguiapps)
endfunction()

xjgui_app(xdesktopcore      desktop/main.cpp)
xjgui_app(xdesktop-dock     dock/main.cpp)
xjgui_app(xdesktop-terminal terminal/main.cpp)
xjgui_app(xdesktop-texter   texter/main.cpp)
xjgui_app(xdesktop-fmanager filemanager/main.cpp)
xjgui_app(xdesktop-settings settings/main.cpp)
xjgui_app(xdesktop-calc     calc/main.cpp)
xjgui_app(xdesktop-about    about/main.cpp)
# The XSKKPI demo links the compatibility layer instead of the app contract: it is
# written against the XJ380 xapi_* API and never touches an XJGUI header.
if(TARGET xskkpi)
    add_executable(xskkpi-demo xskkpi-demo/main.cpp)
    target_link_libraries(xskkpi-demo PRIVATE xskkpi)   # -lxsk
endif()
