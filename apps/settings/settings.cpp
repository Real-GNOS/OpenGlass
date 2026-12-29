// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 控制中心 — the desktop control panel.
//
// XJ380 ships this as /apps/system/ctrlmenu/ctrlmenu.elf: a full-screen window
// with three top areas (主页 / 应用陈列柜 / 控制台). The 控制台 area is a
// left category rail plus a right column of *row items*, and the rows are not
// hard-coded — they come from resources/ctrlmenu.settings and are rendered by
// one generic loop.
//
// This file reproduces that shape: the eight pages of the shipped
// ctrlmenu.settings (系统 网络 外观 应用 时间与位置 设备 语言 用户) and one
// row renderer that understands the same item kinds (h1/h2/h3/text/value/
// switch/dropdown/button/divider/slider). Values starting with `@` are resolved
// at paint time, so 系统版本/内核版本 come from uname(2) — the same identity
// face the shell reports.
//
// Everything the panel changes stays pixel-side (include/xjgui/settings.h): no
// mixer, no backlight ioctl. That is what keeps the headless --png self-test
// running the same code as the X11 session.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace xjapp {

using namespace xjgui;

namespace {

// -- palette ---------------------------------------------------------------
// Window content is opaque: there is nothing behind it to show through.
const uint32_t ST_BG = 0xf6f8fbff;
const uint32_t ST_SIDEBAR = 0xe9eff7ff;
const uint32_t ST_CARD = 0xffffffff;
const uint32_t ST_ACCENT = 0x2878f0ff;
const uint32_t ST_TEXT = 0x152235ff;
const uint32_t ST_MUTED = 0x607085ff;
const uint32_t ST_LINE = 0xd8e0ebff;
const uint32_t ST_WHITE = 0xffffffff;
const uint32_t ST_OK = 0x1f8a53ff;
const uint32_t ST_ERR = 0xc0342bff;

// -- geometry --------------------------------------------------------------
const int SB_W = 176;        // sidebar width
const int SB_ROW_H = 38;
const int SB_TOP = 72;
const int PAGE_PAD = 24;     // inset of the page content from the sidebar
const int CONTENT_TOP = 22;  // first row baseline inside the page
const int STATUS_H = 28;
const int BTN_H = 30;

// Row heights, mirroring the spacing ctrlmenu derives from its item kinds.
const int H_ROW = 28;        // value / text
const int H_SWITCH = 42;     // label + 说明 + switch
const int H_H1 = 60;
const int H_H2 = 38;
const int H_H3 = 32;
const int H_BTN = 38;
const int H_DIV = 18;
const int H_INPUT = 46;

// Content size of the last paint. dval() runs before State exists in this
// translation unit, so @resolution reads these instead of g.
int scr_w = 0, scr_h = 0;

enum Page {
    PAGE_SYSTEM = 0,
    PAGE_NETWORK,
    PAGE_APPEARANCE,
    PAGE_APPS,
    PAGE_TIME,
    PAGE_DEVICE,
    PAGE_LANGUAGE,
    PAGE_USER,
    PAGE_DISPLAY_SOUND,  // port-only page; not in the ctrlmenu sidebar
    PAGE_COUNT,
};

const int kVisiblePages = 8;  // the eight categories of resources/ctrlmenu.settings

struct PageInfo {
    const char* title;
    const char* subtitle;
    const char* icon;
};

// The eight categories of resources/ctrlmenu.settings, in file order (用户 is
// the one the upstream README calls the new category).
const PageInfo kPages[kVisiblePages] = {
    {"系统",       "硬件与系统信息",   "xjver"},
    {"网络",       "无线与有线",       "settings"},
    {"外观",       "壁纸、透明度与主题", "picviewer"},
    {"应用",       "默认打开方式",     "settings"},
    {"时间与位置", "时区与当前时间",   "settings"},
    {"设备",       "鼠标与键盘",       "settings"},
    {"语言",       "七种界面语言",     "settings"},
    {"用户",       "账户与权限",       "settings"},
};

// -- row items -------------------------------------------------------------
// Same taxonomy as ctrlmenu.settings. `a` is the left label (or the body text
// for headings), `b` the description / dynamic key / dropdown choices, `act`
// the action dispatched on click.
enum RowKind {
    R_H1, R_H2, R_H3, R_TEXT, R_VALUE, R_SWITCH, R_DROPDOWN, R_BUTTON, R_INPUT,
    R_DIVIDER, R_SLIDER,
};

struct Row {
    RowKind k;
    const char* a;
    const char* b;
    const char* act;
};

// -- dynamic values --------------------------------------------------------
std::string base_name(const std::string& p) {
    size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

std::string read_first_line(const char* path, const char* want_key) {
    FILE* f = std::fopen(path, "r");
    if (!f) return std::string();
    char line[256];
    std::string out;
    while (std::fgets(line, sizeof line, f)) {
        if (want_key && std::strncmp(line, want_key, std::strlen(want_key)) != 0) continue;
        out = line;
        break;
    }
    std::fclose(f);
    return out;
}

// `@`-prefixed values are resolved here; anything else is literal text.
std::string dval(const char* key) {
    if (!key) return std::string();
    std::string k = key;
    if (k.empty() || k[0] != '@') return k;

    if (k == "@os_version") return "XJ380 操作系统";
    if (k == "@release_version") return "1.0.0";
    if (k == "@system_version" || k == "@kernel_version") {
        struct utsname u;
        if (uname(&u) != 0) return "—";
        return k == "@kernel_version" ? std::string(u.release) : std::string(u.version);
    }
    if (k == "@cpu") {
        std::string s = read_first_line("/proc/cpuinfo", "model name");
        size_t c = s.find(':');
        if (c != std::string::npos) {
            s = s.substr(c + 1);
            while (!s.empty() && (s[0] == ' ' || s[0] == '\t')) s.erase(0, 1);
            while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
            return s;
        }
        return "—";
    }
    if (k == "@cpu_count") {
        long n = sysconf(_SC_NPROCESSORS_ONLN);
        return n > 0 ? std::to_string(n) : "—";
    }
    if (k == "@uptime") {
        std::string s = read_first_line("/proc/uptime", nullptr);
        double up = std::atof(s.c_str());
        int h = (int)(up / 3600), m = (int)((up - h * 3600) / 60);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%d 小时 %d 分", h, m);
        return buf;
    }
    if (k == "@memory") {
        std::string s = read_first_line("/proc/meminfo", "MemTotal:");
        long kb = 0;
        if (std::sscanf(s.c_str(), "MemTotal: %ld kB", &kb) == 1)
            return std::to_string(kb / 1024 / 1024) + " GB";
        return "—";
    }
    if (k == "@resolution") return std::to_string(scr_w) + " × " + std::to_string(scr_h);
    if (k == "@wallpaper") {
        const std::string& wp = settings().wallpaper;
        return wp.empty() ? "内置壁纸" : base_name(wp);
    }
    if (k == "@volume") return std::to_string(settings().volume) + "%";
    if (k == "@brightness") return std::to_string(settings().brightness) + "%";
    if (k == "@muted") return settings().muted ? "开" : "关";
    if (k == "@dock_visible") return settings().dock_visible ? "显示" : "隐藏";
    if (k == "@now") {
        std::time_t t = std::time(nullptr);
        struct tm tmv;
        localtime_r(&t, &tmv);
        char buf[32];
        std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tmv);
        return buf;
    }
    if (k == "@tz") return "+08:00 (CST)";
    if (k == "@language") return "中文";
    if (k == "@user") {
        const char* u = std::getenv("USER");
        return (u && *u) ? std::string(u) : "—";
    }
    if (k == "@user_type") return "管理员";
    if (k == "@network_address") return "—";
    if (k == "@network_gateway") return "—";
    if (k == "@network_dns") return "—";
    if (k == "@scroll_reverse") return "关";
    if (k == "@pointer_speed") return "正常";
    if (k == "@double_click") return "400 ms";
    if (k == "@kbd_layout") return "us";
    if (k == "@kbd_rate") return "25";
    if (k == "@kbd_delay") return "250 ms";
    if (k == "@kbd_hold") return "500 ms";
    if (k == "@dark_mode") return settings().dark_mode ? "开" : "关";
    if (k == "@taskbar_alpha") return std::to_string(settings().taskbar_alpha);
    if (k == "@shortcut_bar_alpha") return std::to_string(settings().shortcut_bar_alpha);
    if (k == "@background") {
        const std::string& wp = settings().wallpaper;
        return wp.empty() ? "内置壁纸" : wp;
    }
    if (k == "@ctrlmenu_background") {
        const std::string& b = settings().ctrlmenu_background;
        return b.empty() ? "内置背景" : b;
    }
    if (k == "@default_app_text") return "texter";
    if (k == "@default_app_image") return "picviewer";
    return "—";
}

// -- page tables -----------------------------------------------------------
// Verbatim order of resources/ctrlmenu.settings, condensed where this port has
// no backing subsystem (network, default-app map, account store). Those rows
// say so instead of pretending to be live.

const Row kSystemRows[] = {
    {R_H1, "系统", "查看 XJ380 硬件与当前显示的简要信息", nullptr},
    {R_H2, "系统信息", nullptr, nullptr},
    {R_VALUE, "产品", "@os_version", nullptr},
    {R_VALUE, "版本", "@release_version", nullptr},
    {R_VALUE, "系统版本", "@system_version", nullptr},
    {R_VALUE, "内核版本", "@kernel_version", nullptr},
    {R_H2, "设备规格", nullptr, nullptr},
    {R_VALUE, "处理器", "@cpu", nullptr},
    {R_VALUE, "CPU 核心数", "@cpu_count", nullptr},
    {R_VALUE, "运行时间", "@uptime", nullptr},
    {R_VALUE, "内存", "@memory", nullptr},
    {R_VALUE, "系统类型", "x64 操作系统（基于 x86_64 处理器）", nullptr},
    {R_H3, "显示", nullptr, nullptr},
    {R_VALUE, "当前分辨率", "@resolution", nullptr},
    {R_SWITCH, "显示硬件占用", "在桌面顶栏显示 CPU、内存与网络状态", "@show_hardware_usage"},
    {R_SWITCH, "以 MB 显示内存", "关闭时以 GB 显示", "@memory_mb"},
};

const Row kNetworkRows[] = {
    {R_H1, "网络", "无线与有线连接", nullptr},
    {R_H2, "无线", nullptr, nullptr},
    {R_TEXT, "本移植版未接入无线扫描（无 wpa_supplicant / NetworkManager）。", nullptr, nullptr},
    {R_H2, "有线设置", nullptr, nullptr},
    {R_TEXT, "原版读取 NetworkManager 导出的连接状态。", nullptr, nullptr},
    {R_H2, "运行状态", nullptr, nullptr},
    {R_VALUE, "状态文件", "/run/NetworkManager/status", nullptr},
    {R_VALUE, "当前 IP", "@network_address", nullptr},
    {R_VALUE, "网关", "@network_gateway", nullptr},
    {R_VALUE, "DNS", "@network_dns", nullptr},
    {R_BUTTON, "网络模式", "使用", "network_dhcp"},
};

const Row kAppearanceRows[] = {
    {R_H1, "外观", "调整桌面与控制中心的显示方式", nullptr},
    {R_H2, "主题", nullptr, nullptr},
    {R_SWITCH, "深色模式", "保存此偏好，外观暂不改变", "toggle_dark_mode"},
    {R_H2, "栏透明度", nullptr, nullptr},
    {R_INPUT, "任务栏透明度", "@taskbar_alpha", "apply_taskbar_alpha"},
    {R_INPUT, "快捷栏透明度", "@shortcut_bar_alpha", "apply_shortcut_alpha"},
    {R_TEXT, "程序坞透明度取值范围 0–255，255 为完全不透明。", nullptr, nullptr},
    {R_H2, "桌面背景", nullptr, nullptr},
    {R_H3, "壁纸文件", nullptr, nullptr},
    {R_INPUT, "文件路径", "@background", "edit_background"},
    {R_TEXT, "输入一段可读图片的绝对路径，桌面将使用该图片。", nullptr, nullptr},
    {R_H2, "控制中心与登录背景", nullptr, nullptr},
    {R_H3, "背景文件", nullptr, nullptr},
    {R_INPUT, "文件路径", "@ctrlmenu_background", "edit_ctrlmenu_background"},
    {R_BUTTON, "壁纸 1", "使用", "ctrl_wallpaper_1"},
    {R_BUTTON, "壁纸 2", "使用", "ctrl_wallpaper_2"},
    {R_BUTTON, "恢复默认", "恢复", "ctrl_wallpaper_default"},
    {R_TEXT, "输入控制中心与登录背景的绝对路径。", nullptr, nullptr},
};

const Row kAppsRows[] = {
    {R_H1, "应用", "默认打开方式", nullptr},
    {R_TEXT, "原版读 runfile.dat 做扩展名映射；本移植版用内置映射。", nullptr, nullptr},
    {R_H2, "默认应用", nullptr, nullptr},
    {R_VALUE, "文本文件", "@default_app_text", nullptr},
    {R_VALUE, "图片", "@default_app_image", nullptr},
};

const Row kTimeRows[] = {
    {R_H1, "时间与位置", "时区与当前时间", nullptr},
    {R_H2, "当前时间", nullptr, nullptr},
    {R_VALUE, "本地时间", "@now", nullptr},
    {R_VALUE, "时区", "@tz", nullptr},
    {R_H2, "时区调整", nullptr, nullptr},
    {R_TEXT, "原版按整小时与半小时逐档调整。", nullptr, nullptr},
    {R_DROPDOWN, "时区", "自动;UTC+8;UTC+0;UTC-5", "timezone"},
};

const Row kDeviceRows[] = {
    {R_H1, "设备", "鼠标与键盘", nullptr},
    {R_H2, "鼠标", nullptr, nullptr},
    {R_SWITCH, "反转滚轮", "向上滚动改为向下", "@scroll_reverse"},
    {R_VALUE, "指针速度", "@pointer_speed", nullptr},
    {R_VALUE, "双击最大间隔", "@double_click", nullptr},
    {R_H2, "键盘", nullptr, nullptr},
    {R_VALUE, "键盘布局", "@kbd_layout", nullptr},
    {R_VALUE, "重复率", "@kbd_rate", nullptr},
    {R_VALUE, "重复延迟", "@kbd_delay", nullptr},
    {R_VALUE, "长按判定时间", "@kbd_hold", nullptr},
};

const Row kLanguageRows[] = {
    {R_H1, "语言", "七种界面语言", nullptr},
    {R_TEXT, "原版按固定顺序提供七种语言的原生下拉选择。", nullptr, nullptr},
    {R_DROPDOWN, "界面语言", "中文;English;日本語;한국어;Deutsch;Français;Español",
     "language"},
};

const Row kUserRows[] = {
    {R_H1, "用户", "当前登录账户", nullptr},
    {R_H2, "账户", nullptr, nullptr},
    {R_VALUE, "用户名", "@user", nullptr},
    {R_VALUE, "账户类型", "@user_type", nullptr},
    {R_H2, "权限", nullptr, nullptr},
    {R_TEXT, "原版列出七项权限并支持改密（应用内掩码输入）。本移植版未接入账户库。", nullptr, nullptr},
    {R_BUTTON, "修改密码", "修改", "passwd"},
};

// The port keeps 亮度/音量/程序坞 functional, but XJ380 has no such rows in
// ctrlmenu.settings — so they live on an extra page the sidebar never lists.
const Row kDisplaySoundRows[] = {
    {R_H1, "显示与声音", "本移植版附加页：原版控制中心没有这组控件", nullptr},
    {R_H2, "显示", nullptr, nullptr},
    {R_SLIDER, "亮度", "@brightness", "set_brightness"},
    {R_TEXT, "软件亮度，叠加在最终画面上，不改动显示器。", nullptr, nullptr},
    {R_H2, "声音", nullptr, nullptr},
    {R_SLIDER, "音量", "@volume", "set_volume"},
    {R_SWITCH, "静音", "关闭全部界面音量", "toggle_mute"},
    {R_H2, "任务栏", nullptr, nullptr},
    {R_SWITCH, "显示程序坞", "桌面底部的程序坞", "toggle_dock"},
};

struct PageTable {
    const Row* rows;
    int n;
};

const PageTable kTables[PAGE_COUNT] = {
    {kSystemRows, (int)(sizeof kSystemRows / sizeof kSystemRows[0])},
    {kNetworkRows, (int)(sizeof kNetworkRows / sizeof kNetworkRows[0])},
    {kAppearanceRows, (int)(sizeof kAppearanceRows / sizeof kAppearanceRows[0])},
    {kAppsRows, (int)(sizeof kAppsRows / sizeof kAppsRows[0])},
    {kTimeRows, (int)(sizeof kTimeRows / sizeof kTimeRows[0])},
    {kDeviceRows, (int)(sizeof kDeviceRows / sizeof kDeviceRows[0])},
    {kLanguageRows, (int)(sizeof kLanguageRows / sizeof kLanguageRows[0])},
    {kUserRows, (int)(sizeof kUserRows / sizeof kUserRows[0])},
    {kDisplaySoundRows, (int)(sizeof kDisplaySoundRows / sizeof kDisplaySoundRows[0])},
};

// -- modal file browser (选择壁纸) -----------------------------------------
struct FsEntry {
    std::string name;
    bool is_dir = false;
};

struct FileDialog {
    bool open = false;
    std::string dir = ".";
    std::vector<FsEntry> entries;
    int sel = 0;
    int top = 0;
    int click_sel = -1;
};

const int DLG_HEADER_H = 44;
const int DLG_FOOTER_H = 52;
const int DLG_ROW_H = 22;

struct State {
    int w = 900, h = 560;
    int page = PAGE_SYSTEM;
    int scroll = 0;       // content scroll offset in pixels
    int content_h = 0;    // total height of the last laid-out page
    int row_y[64] = {0};  // per-row screen y, filled by draw_rows
    int row_h[64] = {0};
    int row_n = 0;

    // dropdown selection index per page, only used where the port has no
    // backing store (语言 / 时区).
    int drop_language = 0;
    int drop_timezone = 0;

    // switch states the port owns itself (not part of DesktopSettings).
    int editing = -1;      // row index being edited, -1 = none
    std::string ebuf;      // editor buffer

    bool show_hardware_usage = false;
    bool memory_mb = false;
    bool scroll_reverse = false;

    std::string status;
    uint32_t status_col = ST_MUTED;

    FileDialog dlg;
};

State g;

// -- small paint helpers ---------------------------------------------------
void t(Pixmap& c, int x, int y, const char* s, uint32_t col, int size) {
    tx(c, x, y, s, kcolor(col), size);
}

void slider(Pixmap& c, int x1, int x2, int cy, int value) {
    box(c, x1, cy, x2, cy, kcolor(ST_LINE));
    int px = x1 + (x2 - x1) * std::clamp(value, 0, 100) / 100;
    box(c, x1, cy, px, cy, kcolor(ST_ACCENT));
    box(c, px - 6, cy - 6, px + 6, cy + 6, kcolor(ST_ACCENT));
    box(c, px - 4, cy - 4, px + 4, cy + 4, kcolor(ST_WHITE));
}

void button(Pixmap& c, const Rect& r, const char* label, bool primary) {
    box(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1,
        kcolor(primary ? ST_ACCENT : ST_WHITE));
    outline(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1,
            kcolor(primary ? ST_ACCENT : ST_LINE));
    int tw = 0;
    for (const char* p = label; *p; ++p) tw += 7;
    t(c, r.x + (r.w - tw) / 2, r.y + (r.h - 15) / 2, label,
      primary ? ST_WHITE : ST_TEXT, 13);
}

void switch_box(Pixmap& c, const Rect& r, bool on) {
    box(c, r.x, r.y, r.x + r.w - 1, r.y + r.h - 1,
        kcolor(on ? ST_ACCENT : 0xc8d2e0ff));
    int kx = on ? r.x + r.w - r.h / 2 - 3 : r.x + r.h / 2 + 3;
    box(c, kx - 7, r.y + r.h / 2 - 7, kx + 7, r.y + r.h / 2 + 7, kcolor(ST_WHITE));
}

bool hit_rect(const Rect& r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

int page_x() { return SB_W + PAGE_PAD; }
int page_w() { return std::max(200, g.w - page_x() - PAGE_PAD); }

void set_status(const std::string& s, uint32_t col) {
    g.status = s;
    g.status_col = col;
}

// -- row layout ------------------------------------------------------------
// Button captions follow the upstream action names rather than one generic
// "open" — ctrlmenu.settings says 使用 / 编辑 / 应用 per row.
// ctrlmenu.settings carries the caption in the fourth field of a button row, so
// `b` wins when it is set; otherwise fall back to the action.
const char* blabel(const Row& r) {
    if (r.b && *r.b) return r.b;
    std::string a = r.act ? r.act : "";
    if (a == "network_dhcp") return "使用";
    if (a == "passwd") return "修改";
    return "打开";
}

const char* ilabel(const char* act) {
    std::string a = act ? act : "";
    if (a == "edit_background" || a == "edit_ctrlmenu_background") return "更改";
    return "应用";
}

// UTF-8 aware width estimate for right-aligned values. Counting bytes would
// bill every Chinese glyph as three 12px "characters" and push the value into
// the middle of the row.
int str_px(const char* s, int cjk = 14, int ascii = 9) {
    int w = 0;
    for (const unsigned char* p = (const unsigned char*)s; *p;) {
        if (*p < 0x80) { w += ascii; ++p; }
        else if ((*p >> 5) == 0x6) { w += cjk; p += 2; }
        else if ((*p >> 4) == 0xE) { w += cjk; p += 3; }
        else { w += cjk; p += 4; }
    }
    return w;
}

int row_h(const Row& r) {
    switch (r.k) {
        case R_H1: return H_H1;
        case R_H2: return H_H2;
        case R_H3: return H_H3;
        case R_SWITCH: return H_SWITCH;
        case R_BUTTON: return H_BTN;
        case R_INPUT: return H_INPUT;
        case R_DIVIDER: return H_DIV;
        default: return H_ROW;
    }
}

Rect row_switch_rect(int y) { return {page_x() + page_w() - 50, y + 11, 42, 22}; }

Rect row_button_rect(int y) {
    const char* lbl = "选择";
    int w = 0;
    for (const char* p = lbl; *p; ++p) w += 7;
    (void)w;
    return {page_x() + page_w() - 108, y + 4, 108, BTN_H};
}

Rect row_drop_rect(int y) { return {page_x() + page_w() - 150, y + 5, 150, 26}; }

Rect row_input_box(int y) {
    return {page_x() + 150, y + 8, std::max(120, page_w() - 150 - 116), 24};
}

Rect row_input_button(int y) {
    Rect vb = row_input_box(y);
    return {vb.x + vb.w + 8, y + 5, 100, 28};
}

Rect row_slider_track(int y) {
    return {page_x() + 140, y + 20, std::max(80, page_w() - 140 - 120), 1};
}

// -- one row ---------------------------------------------------------------
void draw_row(Pixmap& c, int x, int y, int w, const Row& r) {
    switch (r.k) {
        case R_H1: {
            t(c, x, y + 2, r.a, ST_TEXT, 20);
            if (r.b) t(c, x, y + 33, r.b, ST_MUTED, 12);
            break;
        }
        case R_H2: {
            t(c, x, y + 13, r.a, ST_ACCENT, 14);
            box(c, x, y + 31, x + w - 1, y + 31, kcolor(ST_LINE));
            break;
        }
        case R_H3: {
            t(c, x, y + 8, r.a, ST_TEXT, 13);
            break;
        }
        case R_TEXT: {
            tx_clip(c, x, y + 4, r.a, kcolor(ST_MUTED), 12, w);
            break;
        }
        case R_VALUE: {
            t(c, x, y + 7, r.a, ST_TEXT, 13);
            std::string v = dval(r.b);
            int vw = str_px(v.c_str());
            t(c, x + w - vw - 4, y + 7, v.c_str(), ST_MUTED, 13);
            break;
        }
        case R_SWITCH: {
            t(c, x, y + 6, r.a, ST_TEXT, 13);
            if (r.b) tx_clip(c, x, y + 24, r.b, kcolor(ST_MUTED), 11, w - 70);
            bool on = false;
            std::string a = r.act ? r.act : "";
            if (a == "toggle_hardware_usage") on = g.show_hardware_usage;
            else if (a == "toggle_memory_unit") on = g.memory_mb;
            else if (a == "toggle_scroll") on = g.scroll_reverse;
            else if (a == "toggle_dark_mode") on = settings().dark_mode;
            else if (a == "toggle_mute") on = settings().muted;
            else if (a == "toggle_dock") on = settings().dock_visible;
            switch_box(c, row_switch_rect(y), on);
            break;
        }
        case R_DROPDOWN: {
            t(c, x, y + 9, r.a, ST_TEXT, 13);
            Rect d = row_drop_rect(y);
            box(c, d.x, d.y, d.x + d.w - 1, d.y + d.h - 1, kcolor(ST_WHITE));
            outline(c, d.x, d.y, d.x + d.w - 1, d.y + d.h - 1, kcolor(ST_LINE));
            const char* cur = "中文";
            int idx = 0;
            if (r.act && std::strcmp(r.act, "timezone") == 0) {
                static const char* kTz[] = {"自动", "UTC+8", "UTC+0", "UTC-5"};
                idx = std::clamp(g.drop_timezone, 0, 3);
                cur = kTz[idx];
            } else {
                static const char* kLang[] = {"中文", "English", "日本語", "한국어",
                                              "Deutsch", "Français", "Español"};
                idx = std::clamp(g.drop_language, 0, 6);
                cur = kLang[idx];
            }
            t(c, d.x + 8, d.y + 5, cur, ST_TEXT, 13);
            t(c, d.x + d.w - 14, d.y + 5, "v", ST_MUTED, 12);
            break;
        }
        case R_BUTTON: {
            t(c, x, y + 11, r.a, ST_TEXT, 13);
            button(c, row_button_rect(y), blabel(r), true);
            break;
        }
        case R_INPUT: {
            t(c, x, y + 10, r.a, ST_TEXT, 13);
            Rect vb = row_input_box(y);
            bool editing = (g.editing == g.row_n);
            box(c, vb.x, vb.y, vb.x + vb.w - 1, vb.y + vb.h - 1,
                kcolor(editing ? 0xffffffff : 0xfbfcfeff));
            outline(c, vb.x, vb.y, vb.x + vb.w - 1, vb.y + vb.h - 1,
                    kcolor(editing ? ST_ACCENT : ST_LINE));
            std::string v = editing ? g.ebuf : dval(r.b);
            tx_clip(c, vb.x + 8, vb.y + 6, v.c_str(), kcolor(ST_TEXT), 12, vb.w - 16);
            if (editing) {
                int cw = std::min(vb.w - 18, 8 + str_px(g.ebuf.c_str(), 7, 7));
                box(c, vb.x + cw, vb.y + 4, vb.x + cw, vb.y + vb.h - 5, kcolor(ST_ACCENT));
            }
            button(c, row_input_button(y), ilabel(r.act), false);
            break;
        }
        case R_SLIDER: {
            t(c, x, y + 7, r.a, ST_TEXT, 13);
            std::string v = dval(r.b);
            t(c, x + 96, y + 7, v.c_str(), ST_MUTED, 13);
            Rect tr = row_slider_track(y);
            int val = 0;
            if (r.act) {
                std::string a = r.act;
                if (a == "set_brightness") val = settings().brightness;
                else if (a == "set_volume") val = settings().volume;
            }
            slider(c, tr.x, tr.x + tr.w, tr.y, val);
            break;
        }
        case R_DIVIDER: {
            box(c, x, y + 8, x + w - 1, y + 8, kcolor(ST_LINE));
            break;
        }
        default:
            break;
    }
}

// Lay out and paint one page, recording row geometry for hit-testing.
void draw_rows(Pixmap& c, const PageTable& tbl) {
    int x = page_x(), w = page_w();
    int y = CONTENT_TOP - g.scroll;
    g.row_n = 0;
    for (int i = 0; i < tbl.n; ++i) {
        const Row& r = tbl.rows[i];
        int h = row_h(r);
        if (g.row_n < 64) {
            g.row_y[g.row_n] = y;
            g.row_h[g.row_n] = h;
            if (y >= CONTENT_TOP - 2 && y + h <= g.h - STATUS_H)
                draw_row(c, x, y, w, r);
        }
        ++g.row_n;
        y += h;
    }
    g.content_h = (y + g.scroll) - CONTENT_TOP;
}

// -- chrome ---------------------------------------------------------------
Rect sidebar_row(int page) { return {0, SB_TOP + page * SB_ROW_H, SB_W, SB_ROW_H}; }

void draw_sidebar(Pixmap& c) {
    box(c, 0, 0, SB_W - 1, g.h - 1, kcolor(ST_SIDEBAR));
    box(c, SB_W - 1, 0, SB_W - 1, g.h - 1, kcolor(ST_LINE));
    t(c, 20, 24, "控制中心", ST_TEXT, 17);
    t(c, 20, 46, "XJ380 系统设置", ST_MUTED, 11);

    for (int i = 0; i < kVisiblePages; ++i) {
        Rect r = sidebar_row(i);
        if (i == g.page) {
            box(c, 6, r.y + 2, SB_W - 12, r.y + r.h - 3, kcolor(ST_WHITE));
            box(c, 6, r.y + 2, 9, r.y + r.h - 3, kcolor(ST_ACCENT));
        }
        icon(c, 16, r.y + (SB_ROW_H - 20) / 2, kPages[i].icon, 20);
        t(c, 46, r.y + (SB_ROW_H - 16) / 2, kPages[i].title,
          i == g.page ? ST_ACCENT : ST_TEXT, 14);
    }
}

void draw_status(Pixmap& c) {
    box(c, SB_W, g.h - STATUS_H, g.w - 1, g.h - 1, kcolor(ST_CARD));
    box(c, SB_W, g.h - STATUS_H, g.w - 1, g.h - STATUS_H, kcolor(ST_LINE));
    if (!g.status.empty()) {
        t(c, SB_W + PAGE_PAD, g.h - STATUS_H + 7, g.status.c_str(), g.status_col, 12);
    } else {
        bool overflow = g.content_h > (g.h - CONTENT_TOP - STATUS_H);
        std::string hint = overflow
                               ? "↑ ↓ 滚动查看更多"
                               : (g.page < kVisiblePages ? kPages[g.page].subtitle : "附加页面");
        t(c, SB_W + PAGE_PAD, g.h - STATUS_H + 7, hint.c_str(), ST_MUTED, 12);
    }
}

// -- file dialog ----------------------------------------------------------
Rect dlg_rect() {
    int w = std::min(560, g.w - 80), h = std::min(420, g.h - 80);
    return {(g.w - w) / 2, (g.h - h) / 2, w, h};
}

int dlg_list_top() { return dlg_rect().y + DLG_HEADER_H + 6; }
int dlg_list_bottom() { return dlg_rect().y + dlg_rect().h - DLG_FOOTER_H - 6; }

Rect dlg_pick_button() {
    Rect d = dlg_rect();
    return {d.x + d.w - 220, d.y + d.h - DLG_FOOTER_H + 12, 96, BTN_H};
}

Rect dlg_cancel_button() {
    Rect d = dlg_rect();
    return {d.x + d.w - 112, d.y + d.h - DLG_FOOTER_H + 12, 96, BTN_H};
}

bool looks_like_image(const std::string& n) {
    static const char* exts[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp"};
    std::string low = n;
    for (char& ch : low) ch = (char)std::tolower((unsigned char)ch);
    for (const char* e : exts) {
        size_t el = std::strlen(e);
        if (low.size() >= el && low.compare(low.size() - el, el, e) == 0) return true;
    }
    return false;
}

void dlg_refresh() {
    g.dlg.entries.clear();
    DIR* d = ::opendir(g.dlg.dir.c_str());
    if (!d) return;
    struct dirent* de;
    while ((de = ::readdir(d)) != nullptr) {
        std::string n = de->d_name;
        if (n == "." || n == "..") continue;
        struct stat st;
        std::string full = g.dlg.dir + "/" + n;
        bool is_dir = ::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        if (!is_dir && !looks_like_image(n)) continue;
        g.dlg.entries.push_back({n, is_dir});
    }
    ::closedir(d);
    std::sort(g.dlg.entries.begin(), g.dlg.entries.end(),
              [](const FsEntry& a, const FsEntry& b) {
                  if (a.is_dir != b.is_dir) return a.is_dir;
                  return a.name < b.name;
              });
    if (g.dlg.sel >= (int)g.dlg.entries.size()) g.dlg.sel = (int)g.dlg.entries.size() - 1;
    if (g.dlg.sel < 0) g.dlg.sel = 0;
}

void dlg_open() {
    const char* home = std::getenv("HOME");
    g.dlg.open = true;
    g.dlg.dir = (home && *home) ? home : ".";
    g.dlg.sel = 0;
    g.dlg.top = 0;
    g.dlg.click_sel = -1;
    dlg_refresh();
}

void dlg_pick() {
    if (g.dlg.sel < 0 || g.dlg.sel >= (int)g.dlg.entries.size()) return;
    const FsEntry& e = g.dlg.entries[g.dlg.sel];
    std::string full = g.dlg.dir + "/" + e.name;
    if (e.is_dir) {
        g.dlg.dir = full;
        g.dlg.sel = 0;
        g.dlg.top = 0;
        g.dlg.click_sel = -1;
        dlg_refresh();
        return;
    }
    std::string copied = import_wallpaper(full.c_str());
    if (copied.empty()) {
        set_status("无法导入 " + e.name, ST_ERR);
        return;
    }
    if (!set_wallpaper(copied.c_str())) {
        set_status("无法解码 " + e.name + "，已保留原壁纸", ST_ERR);
    } else {
        set_status("已应用 " + base_name(copied), ST_OK);
    }
    g.dlg.open = false;
}

void dlg_up() {
    if (g.dlg.dir == "." || g.dlg.dir == "/") {
        g.dlg.dir = ".";
    } else {
        size_t p = g.dlg.dir.find_last_of('/');
        if (p == std::string::npos) g.dlg.dir = ".";
        else if (p == 0) g.dlg.dir = "/";
        else g.dlg.dir = g.dlg.dir.substr(0, p);
    }
    g.dlg.sel = 0;
    g.dlg.top = 0;
    g.dlg.click_sel = -1;
    dlg_refresh();
}

void draw_dialog(Pixmap& c) {
    Rect dr = dlg_rect();
    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(ST_WHITE));
    outline(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(0x5b7aa0ff));

    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + DLG_HEADER_H - 1, kcolor(ST_ACCENT));
    t(c, dr.x + 16, dr.y + 5, "选择壁纸图片", ST_WHITE, 14);
    tx_clip(c, dr.x + 16, dr.y + 23, g.dlg.dir.c_str(), kcolor(0xd8ecffff), 12, dr.w - 32);

    int lt = dlg_list_top(), lb = dlg_list_bottom();
    outline(c, dr.x + 8, lt - 4, dr.x + dr.w - 9, lb + 3, kcolor(ST_LINE));

    int visible = (lb - lt) / DLG_ROW_H;
    if (g.dlg.sel < g.dlg.top) g.dlg.top = g.dlg.sel;
    if (g.dlg.sel >= g.dlg.top + visible) g.dlg.top = g.dlg.sel - visible + 1;
    if (g.dlg.top < 0) g.dlg.top = 0;
    for (int i = 0; i < visible; ++i) {
        int idx = g.dlg.top + i;
        if (idx >= (int)g.dlg.entries.size()) break;
        int y = lt + i * DLG_ROW_H;
        const FsEntry& e = g.dlg.entries[idx];
        if (idx == g.dlg.sel)
            box(c, dr.x + 10, y, dr.x + dr.w - 11, y + DLG_ROW_H - 1, kcolor(0xe8f1ffff));
        std::string label = (e.is_dir ? "[目录] " : "        ") + e.name;
        tx_clip(c, dr.x + 16, y + 3, label.c_str(),
                kcolor(e.is_dir ? ST_ACCENT : ST_TEXT), 13, dr.w - 40);
    }
    if (g.dlg.entries.empty())
        t(c, dr.x + 16, lt + 6, "此目录下没有图片。", ST_MUTED, 13);

    int fy = dr.y + dr.h - DLG_FOOTER_H;
    box(c, dr.x, fy, dr.x + dr.w - 1, fy, kcolor(ST_LINE));
    button(c, dlg_pick_button(), "选择", true);
    button(c, dlg_cancel_button(), "取消", false);
    t(c, dr.x + 16, fy + 17, "↑↓选择  Enter打开/选择  Backspace上级  Esc取消", ST_MUTED, 12);
}

// -- actions --------------------------------------------------------------
void run_action(const Row& r) {
    std::string a = r.act ? r.act : "";
    if (a == "toggle_hardware_usage") {
        g.show_hardware_usage = !g.show_hardware_usage;
        set_status(g.show_hardware_usage ? "顶栏显示硬件占用" : "顶栏不显示硬件占用",
                   ST_MUTED);
        return;
    }
    if (a == "toggle_memory_unit") {
        g.memory_mb = !g.memory_mb;
        set_status(g.memory_mb ? "内存以 MB 显示" : "内存以 GB 显示", ST_MUTED);
        return;
    }
    if (a == "toggle_scroll") {
        g.scroll_reverse = !g.scroll_reverse;
        set_status(g.scroll_reverse ? "滚轮已反转" : "滚轮方向已恢复", ST_MUTED);
        return;
    }
    if (a == "toggle_dark_mode") {
        set_dark_mode(!settings().dark_mode);
        set_status(settings().dark_mode ? "深色模式偏好已保存" : "已关闭深色模式偏好", ST_MUTED);
        return;
    }
    if (a == "toggle_mute") {
        set_muted(!settings().muted);
        set_status(settings().muted ? "已静音" : "已取消静音", ST_MUTED);
        return;
    }
    if (a == "toggle_dock") {
        set_dock_visible(!settings().dock_visible);
        set_status(settings().dock_visible ? "程序坞已显示" : "程序坞已隐藏", ST_MUTED);
        return;
    }
    if (a == "ctrl_wallpaper_1" || a == "ctrl_wallpaper_2" || a == "ctrl_wallpaper_default") {
        std::vector<std::string> lib = wallpaper_library();
        if (a == "ctrl_wallpaper_default") {
            set_wallpaper(nullptr);
            set_status("已恢复内置壁纸", ST_OK);
            return;
        }
        size_t idx = (a == "ctrl_wallpaper_1") ? 0 : 1;
        if (lib.size() <= idx) {
            set_status("壁纸库不足两张", ST_ERR);
            return;
        }
        if (set_wallpaper(lib[idx].c_str()))
            set_status("已应用 " + base_name(lib[idx]), ST_OK);
        else
            set_status("无法解码 " + base_name(lib[idx]), ST_ERR);
        return;
    }
    if (a == "select_wallpaper") {
        dlg_open();
        return;
    }
    if (a == "reset_wallpaper") {
        set_wallpaper(nullptr);
        set_status("已恢复内置壁纸", ST_OK);
        return;
    }
    if (a == "language") {
        g.drop_language = (g.drop_language + 1) % 7;
        set_status("界面语言切换需要 i18n 表，本移植版仅记录选择", ST_MUTED);
        return;
    }
    if (a == "timezone") {
        g.drop_timezone = (g.drop_timezone + 1) % 4;
        set_status("时区写入需要 /etc/localtime，本移植版仅记录选择", ST_MUTED);
        return;
    }
    if (a == "network_dhcp") {
        set_status("本移植版没有 NetworkManager", ST_ERR);
        return;
    }
    if (a == "passwd") {
        set_status("账户库未接入", ST_ERR);
        return;
    }
}

// Apply an in-place editor buffer onto the row that opened it.
void commit_edit() {
    if (g.editing < 0) return;
    const PageTable& tbl = kTables[g.page];
    int idx = g.editing;
    g.editing = -1;
    if (idx >= tbl.n) return;
    const Row& r = tbl.rows[idx];
    std::string a = r.act ? r.act : "";
    std::string v = g.ebuf;
    if (a == "apply_taskbar_alpha") {
        set_taskbar_alpha(std::atoi(v.c_str()));
        set_status("任务栏透明度 = " + std::to_string(settings().taskbar_alpha), ST_OK);
    } else if (a == "apply_shortcut_alpha") {
        set_shortcut_bar_alpha(std::atoi(v.c_str()));
        set_status("快捷栏透明度 = " + std::to_string(settings().shortcut_bar_alpha), ST_OK);
    } else if (a == "edit_background") {
        if (set_wallpaper(v.empty() ? nullptr : v.c_str()))
            set_status("壁纸已应用", ST_OK);
        else
            set_status("无法解码该图片，已保留原壁纸", ST_ERR);
    } else if (a == "edit_ctrlmenu_background") {
        set_ctrlmenu_background(v.c_str());
        set_status("控制中心背景路径已保存（本移植版不渲染）", ST_MUTED);
    }
}

}  // namespace

// --------------------------------------------------------------------------
// Public entry points
// --------------------------------------------------------------------------
void settings_open(const char* page) {
    g.scroll = 0;
    if (!page || !*page) return;
    std::string p = page;
    if (p == "system") g.page = PAGE_SYSTEM;
    else if (p == "network") g.page = PAGE_NETWORK;
    else if (p == "appearance" || p == "wallpaper") g.page = PAGE_APPEARANCE;
    else if (p == "display" || p == "sound") g.page = PAGE_DISPLAY_SOUND;
    else if (p == "apps") g.page = PAGE_APPS;
    else if (p == "time") g.page = PAGE_TIME;
    else if (p == "device") g.page = PAGE_DEVICE;
    else if (p == "language") g.page = PAGE_LANGUAGE;
    else if (p == "user") g.page = PAGE_USER;
    else if (p == "wallpaper-import") {
        g.page = PAGE_APPEARANCE;
        dlg_open();
    }
}

void settings_draw(Pixmap& c) {
    g.w = c.width;
    g.h = c.height;
    scr_w = c.width;
    scr_h = c.height;
    c.clear(kcolor(ST_BG));

    draw_sidebar(c);
    draw_rows(c, kTables[g.page]);
    draw_status(c);
    if (g.dlg.open) draw_dialog(c);
}

void settings_click(int x, int y, int button_id) {
    if (button_id != kMouseLeft) return;

    // The dialog is modal: it swallows every click while it is open.
    if (g.dlg.open) {
        if (hit_rect(dlg_cancel_button(), x, y)) {
            g.dlg.open = false;
            return;
        }
        if (hit_rect(dlg_pick_button(), x, y)) {
            dlg_pick();
            return;
        }
        int lt = dlg_list_top(), lb = dlg_list_bottom();
        if (y >= lt && y < lb) {
            int idx = g.dlg.top + (y - lt) / DLG_ROW_H;
            if (idx >= 0 && idx < (int)g.dlg.entries.size()) {
                if (idx == g.dlg.click_sel) {
                    g.dlg.click_sel = -1;
                    dlg_pick();
                } else {
                    g.dlg.sel = idx;
                    g.dlg.click_sel = idx;
                }
            }
        }
        return;
    }

    if (x < SB_W) {
        for (int i = 0; i < kVisiblePages; ++i) {
            if (hit_rect(sidebar_row(i), x, y)) {
                g.page = i;
                g.scroll = 0;
                g.status.clear();
                return;
            }
        }
        return;
    }

    // Row hits. row_y was recorded during the last paint, in the same units.
    const PageTable& tbl = kTables[g.page];
    for (int i = 0; i < g.row_n && i < tbl.n; ++i) {
        const Row& r = tbl.rows[i];
        int ry = g.row_y[i], rh = g.row_h[i];
        if (y < ry || y >= ry + rh) continue;

        switch (r.k) {
            case R_SWITCH:
                run_action(r);
                return;
            case R_INPUT: {
                if (hit_rect(row_input_box(ry), x, y) || hit_rect(row_input_button(ry), x, y)) {
                    g.editing = i;
                    std::string act = r.act ? r.act : "";
                    // Numeric fields start empty (the old value would just be
                    // appended to); path fields keep theirs so a small fix does
                    // not mean retyping the whole path.
                    if (act == "apply_taskbar_alpha" || act == "apply_shortcut_alpha") {
                        g.ebuf.clear();
                    } else {
                        g.ebuf = dval(r.b);
                        if (g.ebuf == "内置壁纸" || g.ebuf == "内置背景") g.ebuf.clear();
                    }
                }
                return;
            }
            case R_BUTTON: {
                if (hit_rect(row_button_rect(ry), x, y) || x > page_x() + page_w() - 130)
                    run_action(r);
                return;
            }
            case R_DROPDOWN: {
                Rect d = row_drop_rect(ry);
                if (x >= d.x - 8 && x <= d.x + d.w && y >= d.y && y <= d.y + d.h)
                    run_action(r);
                return;
            }
            case R_SLIDER: {
                Rect tr = row_slider_track(ry);
                if (y >= tr.y - 12 && y <= tr.y + 12 && x >= tr.x - 8 &&
                    x <= tr.x + tr.w + 8) {
                    int pct = (x - tr.x) * 100 / std::max(1, tr.w);
                    std::string a = r.act ? r.act : "";
                    if (a == "set_brightness")
                        set_brightness(kMinBrightness + pct * (100 - kMinBrightness) / 100);
                    else if (a == "set_volume")
                        set_volume(pct);
                    return;
                }
                return;
            }
            default:
                return;
        }
    }
}

void settings_key(int key, int mods) {
    (void)mods;

    // The in-place editor swallows keys ahead of both the dialog and scrolling.
    if (g.editing >= 0) {
        if (key == KEY_ENTER) {
            commit_edit();
            return;
        }
        if (key == KEY_ESC) {
            g.editing = -1;
            return;
        }
        if (key == KEY_BACKSPACE) {
            if (!g.ebuf.empty()) g.ebuf.pop_back();
            return;
        }
        if (key >= 32 && key < 127) {
            g.ebuf.push_back((char)key);
            return;
        }
        return;
    }

    if (g.dlg.open) {
        switch (key) {
            case KEY_UP:
                if (g.dlg.sel > 0) --g.dlg.sel;
                return;
            case KEY_DOWN:
                if (g.dlg.sel < (int)g.dlg.entries.size() - 1) ++g.dlg.sel;
                return;
            case KEY_ENTER:
                dlg_pick();
                return;
            case KEY_BACKSPACE:
                dlg_up();
                return;
            case KEY_ESC:
                g.dlg.open = false;
                return;
            default:
                if (key >= 32 && key < 127) {
                    for (size_t i = 0; i < g.dlg.entries.size(); ++i) {
                        if (std::tolower((unsigned char)g.dlg.entries[i].name[0]) ==
                            std::tolower(key)) {
                            g.dlg.sel = (int)i;
                            break;
                        }
                    }
                }
                return;
        }
    }

    // Scrolling. Page switching stays on the sidebar, so the arrow keys are free
    // for content that is taller than the window (系统 is).
    int max_scroll = std::max(0, g.content_h - (g.h - CONTENT_TOP - STATUS_H));
    switch (key) {
        case KEY_UP:
            g.scroll = std::max(0, g.scroll - 24);
            break;
        case KEY_DOWN:
            g.scroll = std::min(max_scroll, g.scroll + 24);
            break;
        case 0xFF55:  // XK_Prior
            g.scroll = 0;
            break;
        case 0xFF56:  // XK_Next
            g.scroll = max_scroll;
            break;
        default:
            break;
    }
}

}  // namespace xjapp
