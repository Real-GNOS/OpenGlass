// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

// Umbrella header for the XJGUI cross-platform GUI framework.
//
// XJGUI is a small, portable GUI framework that runs on multiple UNIX-like
// systems and includes an independent, hosted replica of the XJ380 desktop
// shell. The core (pixmap/draw/font/event/widget/window) is 100% portable;
// only the Platform Abstraction Layer (platform.h) is implemented per system.
// To port to a new OS you implement six methods -- see PORTING.md. The default
// UNIX backend is X11.

#include "xjgui/pixmap.h"
#include "xjgui/colors.h"
#include "xjgui/event.h"
#include "xjgui/font.h"
#include "xjgui/draw.h"
#include "xjgui/widget.h"
#include "xjgui/platform.h"
#include "xjgui/window.h"
#include "xjgui/theme.h"
#include "xjgui/settings.h"
#include "xjgui/desktop.h"
#include "xjgui/apps.h"
#include "xjgui/image.h"
#include "xjgui/resource.h"
#include "xjgui/cursor.h"

namespace xjgui {
// Re-export the most common helper into the namespace root for convenience.
using default_font_t = Font;
}  // namespace xjgui
