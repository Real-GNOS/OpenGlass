// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// xdesktop-calc — the XJ380 计算器 (user/calc/calc.rs) as a standalone program.

#include "../common/xjgui_app.h"

int main(int argc, char** argv) { return xjapp::run_standalone(xjgui::XAPP_CALC, argc, argv); }
