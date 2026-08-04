// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xjgui-fmanager — the XJ380 文件资源管理器 as a standalone program.
//
//   xjgui-fmanager [--frame] [DIRECTORY]

#include "../common/xjgui_app.h"

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i][0] == '-') continue;
        xjapp::filemanager_open(argv[i]);
        break;
    }
    return xjapp::run_standalone(xjgui::XAPP_FILE, argc, argv);
}
