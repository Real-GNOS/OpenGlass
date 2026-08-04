// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// Resource root resolution for the XJGUI desktop. Default value is supplied by
// the build (CMake defines XJGUI_RESOURCE_ROOT to the framework source dir); it
// can be overridden at runtime so the desktop example also works from an
// install prefix.

#include "xjgui/resource.h"

#include <string>

#ifndef XJGUI_RESOURCE_ROOT
#define XJGUI_RESOURCE_ROOT ""
#endif

namespace xjgui {

static std::string g_root = XJGUI_RESOURCE_ROOT;

void set_resource_root(const char* path) {
    if (path) g_root = path;
}

const std::string& resource_root() { return g_root; }

std::string res(const char* relative) {
    std::string s = g_root;
    if (!s.empty() && s.back() != '/') s += '/';
    s += relative;
    return s;
}

std::string theme_png(const char* name) {
    return res(("resources/theme/skyglass/" + std::string(name)).c_str());
}
std::string wallpaper_png(const char* name) {
    return res(("resources/wallpaper/" + std::string(name)).c_str());
}
std::string logo_png(const char* name) {
    return res(("resources/logos/" + std::string(name)).c_str());
}
std::string icon_png(const char* name) {
    return res(("resources/icons/" + std::string(name)).c_str());
}
std::string image_png(const char* name) {
    return res(("resources/image/" + std::string(name)).c_str());
}
std::string font_path(const char* name) {
    return res(("fonts/" + std::string(name)).c_str());
}

}  // namespace xjgui
