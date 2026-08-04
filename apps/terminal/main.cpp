// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktop-terminal — the XJ380 终端 as a standalone program.
//
//   xdesktop-terminal [--frame]

#include "../common/xjgui_app.h"

int main(int argc, char** argv) {
    return xjapp::run_standalone(xjgui::XAPP_TERMINAL, argc, argv);
}
