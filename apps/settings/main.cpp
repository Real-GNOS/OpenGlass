// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktop-settings — the XJ380 系统设置 panel as a standalone program.
//
//   xdesktop-settings [--frame] [--page wallpaper|display|sound|about]
//
// --page is the command-line twin of the desktop's open hint (xapp_open_hint),
// so "右键壁纸 -> 显示设置" and `xdesktop-settings --page display` land on the
// same screen.

#include "../common/xjgui_app.h"

#include <cstring>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--page") == 0 && i + 1 < argc) {
            xjapp::settings_open(argv[++i]);
        } else if (std::strncmp(argv[i], "--page=", 7) == 0) {
            xjapp::settings_open(argv[i] + 7);
        }
    }
    return xjapp::run_standalone(xjgui::XAPP_SETTINGS, argc, argv);
}
