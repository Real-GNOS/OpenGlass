// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <string>

namespace xjgui {

// Resource root resolution for the framework (fonts + images). The default is
// set at build time by CMake (XJGUI_RESOURCE_ROOT). It can be overridden at
// runtime so the desktop example works both in-tree and from an install prefix.
void set_resource_root(const char* path);
const std::string& resource_root();

// Join the resource root with a relative path (e.g. "theme/skyglass/top.png").
std::string res(const char* relative);

// Convenience accessors for the canonical XJ380 desktop assets.
std::string theme_png(const char* name);       // resources/theme/skyglass/<name>
std::string wallpaper_png(const char* name);   // resources/wallpaper/<name>
std::string logo_png(const char* name);        // resources/logos/<name>
std::string icon_png(const char* name);        // resources/icons/<name>
std::string image_png(const char* name);       // resources/image/<name>
std::string font_path(const char* name);       // fonts/<name>

}  // namespace xjgui
