// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// An XJ380 application, as it is written, against libxsk.
//
// Only XJ380's own include names are used. Nothing here mentions xskkpi, XJGUI
// or Linux: if this file builds and links, a ported application does not need a
// single source edit beyond providing main().

#include "libsys.h"
#include "xguiapi.h"
#include "xwindow_control.h"

#include <cstdio>
#include <cstring>

static HDLE g_win = nullptr;
static int g_events = 0;

static void on_message(UINT64 type, UINT64 h, UINT64 l) {
    (void)h;
    (void)l;
    ++g_events;
    if (type == MSG_CLOSE) {
        xapi_CloseWindow(g_win);
        g_win = nullptr;
    }
}

int main(int argc, char** argv) {
    const bool headless = argc > 1 && std::strcmp(argv[1], "--headless") == 0;

    if (!headless) {
        XWINDOW w{};
        w.width = 320;
        w.height = 200;
        w.title = (char*)"compat";
        xapi_CreateWindow(&g_win, &w);
        if (!g_win) return 1;
        xapi_SetMsgProc(g_win, on_message);
        xapi_DrawText(g_win, 12, 12, (char*)"libxsk", 14, 0x1F6FB2);
        xapi_RefreshWindow(g_win);
        xapi_Sleep(200);
        xapi_CloseWindow(g_win);
    }

    char version[128] = {0};
    xapi_GetSystemVersion(version);
    XApiNotificationRequest note{};
    note.title = (char*)"libxsk";
    note.text = (char*)"header compatibility test";
    note.builtin_icon = XNOTIFY_ICON_INFO;
    const uint64_t id = xapi_SendNotification(&note);

    std::printf("libxsk headers OK: %s (window events %d, notification %lld)\n", version, g_events,
                (long long)id);
    return std::strstr(version, "XSKKPI") ? 0 : 1;
}
