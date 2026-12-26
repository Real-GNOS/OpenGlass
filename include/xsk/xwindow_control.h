// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// XJ380's additive window-control ABI. XSKKPI answers -ENOSYS for it today; the
// header exists so an application that uses it still compiles against libxsk.

#pragma once

#include "libsys.h"

#define XAPI_WINDOW_CONTROL 7510
#define XWIN_CLIENT_DECORATED 0x20
