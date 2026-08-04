// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xjgui-texter — the XJ380 文本编辑器 as a standalone program.
//
//   xjgui-texter [--frame] [FILE]

#include "../common/xjgui_app.h"

#include <cstring>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i][0] == '-') continue;
        xjapp::texter_open(argv[i]);
        break;
    }
    return xjapp::run_standalone(xjgui::XAPP_TEXTER, argc, argv);
}
