// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 文件资源管理器 — a port of user/fmanager to a hosted UNIX filesystem.
//
// Every coordinate, color and label below is lifted from
// user/fmanager/fm_paint.cpp so the window is pixel-identical to the one XJ380
// draws; only the storage layer changed (xapi_SearchFile -> opendir/readdir).

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace xjapp {

using namespace xjgui;

namespace {

// fm_paint.cpp
const int FM_CONTENT_TOP = 148;
const int FM_ROW_HEIGHT = 24;
const int FM_SIDEBAR_W = 132;

struct DirNode {
    std::string name;
    bool is_dir = false;
    long long length = 0;
};

struct SidebarItem {
    const char* label;
    const char* target;
};

// paint_sidebar(): the same five entries, remapped onto the host filesystem.
// XJ380's /users, /apps and /system have no meaning here; the shortcuts point
// at the closest UNIX equivalent so the bar stays useful.
const SidebarItem kSidebar[] = {
    {"根目录", "/"},
    {"用户", "/home"},
    {"应用", "/usr"},
    {"系统", "/etc"},
    {"磁盘/分区", "/dev"},
};

struct State {
    std::string path = "/";
    std::vector<DirNode> files;
    int base = 0;         // file_count_base
    int choosing = -1;    // choosing_index, visible-relative
    bool duopage = false; // need_duopage
    int w = 800, h = 450; // fmr_width / fmr_height

    std::vector<std::string> history;
    int hist_pos = -1;

    int last_click_row = -1;
    long long last_click_ms = 0;
};

State g;

// -- geometry, verbatim from fm_paint.cpp ----------------------------------
int visible_rows() {
    int rows = (g.h - FM_CONTENT_TOP - 8) / FM_ROW_HEIGHT;
    return rows < 1 ? 1 : rows;
}
int sidebar_width() { return g.w >= 520 ? FM_SIDEBAR_W : 0; }
int list_left() { return sidebar_width() + 4; }
int name_x() { return list_left() + 24; }
int type_x() { return list_left() + 236; }
int size_x() { return list_left() + 396; }
int list_right() {
    int right = g.duopage ? g.w - 22 : g.w - 1;
    if (right < list_left() + 120) right = list_left() + 120;
    return right;
}
int max_scroll_base() {
    int m = (int)g.files.size() - visible_rows();
    return m < 0 ? 0 : m;
}
void clamp_scroll_base() {
    int m = max_scroll_base();
    if (g.base < 0) g.base = 0;
    if (g.base > m) g.base = m;
}

bool scrollbar_rect(int* x1, int* y1, int* x2, int* y2) {
    if (!g.duopage) return false;
    if (g.w < 80 || g.h <= 164) return false;
    *x1 = g.w - 22;
    *y1 = FM_CONTENT_TOP;
    *x2 = g.w - 7;
    *y2 = g.h - 10;
    return true;
}

bool scrollbar_thumb_rect(int* y1, int* y2) {
    int bx1, by1, bx2, by2;
    if (!scrollbar_rect(&bx1, &by1, &bx2, &by2)) return false;
    int rows = visible_rows();
    int count = (int)g.files.size();
    if (count <= rows) return false;
    int track_h = by2 - by1;
    if (track_h <= 0) return false;
    int thumb_h = (track_h * rows) / count;
    if (thumb_h < 28) thumb_h = track_h < 28 ? track_h : 28;
    if (thumb_h > track_h) thumb_h = track_h;

    int m = max_scroll_base();
    int travel = track_h - thumb_h;
    int ty = by1;
    if (m > 0 && travel > 0) ty += (g.base * travel + m / 2) / m;
    *y1 = ty;
    *y2 = ty + thumb_h;
    return true;
}

// -- filesystem ------------------------------------------------------------
std::string join_path(const std::string& dir, const std::string& leaf) {
    if (dir.empty() || dir == "/") return "/" + leaf;
    return dir + "/" + leaf;
}

int lower_ascii(int ch) { return (ch >= 'A' && ch <= 'Z') ? ch + ('a' - 'A') : ch; }

// fm_compare_dirnode: folders first, then case-insensitive name, ties broken by
// the case-sensitive comparison so the order is stable.
bool node_less(const DirNode& a, const DirNode& b) {
    if (a.is_dir != b.is_dir) return a.is_dir;
    const char* pa = a.name.c_str();
    const char* pb = b.name.c_str();
    while (*pa && *pb) {
        int ca = lower_ascii((unsigned char)*pa);
        int cb = lower_ascii((unsigned char)*pb);
        if (ca != cb) return ca < cb;
        ++pa;
        ++pb;
    }
    int r = lower_ascii((unsigned char)*pa) - lower_ascii((unsigned char)*pb);
    if (r != 0) return r < 0;
    return a.name < b.name;
}

void scan_dir() {
    g.files.clear();
    DIR* d = opendir(g.path.c_str());
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr && g.files.size() < 255) {
            if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
            DirNode n;
            n.name = ent->d_name;
            struct stat st;
            if (lstat(join_path(g.path, n.name).c_str(), &st) == 0) {
                n.is_dir = S_ISDIR(st.st_mode);
                n.length = (long long)st.st_size;
            }
            g.files.push_back(std::move(n));
        }
        closedir(d);
    }
    std::sort(g.files.begin(), g.files.end(), node_less);

    int rows = visible_rows();
    if ((int)g.files.size() > rows) {
        g.duopage = true;
        if (g.base + rows > (int)g.files.size()) {
            g.base = (int)g.files.size() - rows;
            clamp_scroll_base();
        }
    } else {
        g.duopage = false;
        g.base = 0;
    }
}

void navigate(const std::string& to, bool record = true) {
    struct stat st;
    if (stat(to.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return;
    if (record && g.path != to) {
        // record_current_path(): forward history is dropped on a new branch.
        if (g.hist_pos + 1 < (int)g.history.size())
            g.history.resize(g.hist_pos + 1);
        if (g.history.empty()) g.history.push_back(g.path);
        g.history.push_back(to);
        g.hist_pos = (int)g.history.size() - 1;
    }
    g.path = to;
    g.base = 0;
    g.choosing = -1;
    scan_dir();
}

void go_back() {
    if (g.hist_pos <= 0) return;
    --g.hist_pos;
    navigate(g.history[g.hist_pos], false);
}

void go_forward() {
    if (g.hist_pos < 0 || g.hist_pos + 1 >= (int)g.history.size()) return;
    ++g.hist_pos;
    navigate(g.history[g.hist_pos], false);
}

void go_parent() {
    if (g.path == "/") return;
    size_t slash = g.path.find_last_of('/');
    navigate(slash == 0 ? "/" : g.path.substr(0, slash));
}

// -- file typing, mirroring paint_item() -----------------------------------
bool get_file_type(const std::string& name, std::string& out) {
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return false;
    out = name.substr(dot + 1);
    for (char& c : out) c = (char)lower_ascii((unsigned char)c);
    return true;
}

struct TypeStyle {
    const char* label;
    const char* icon;
};

TypeStyle style_for(const std::string& name) {
    std::string t;
    if (!get_file_type(name, t)) return {"未知类型文件", "unknowfile"};
    if (t == "elf" || t == "epf" || t == "so" || t == "km") return {"可执行文件", "unknowexe"};
    if (t == "txt") return {"文本文件", "texter"};
    if (t == "png") return {"PNG 图片文件", "picviewer"};
    if (t == "jpg" || t == "jpeg") return {"JPEG 图片文件", "picviewer"};
    if (t == "bmp") return {"位图文件", "picviewer"};
    if (t == "svg") return {"矢量图文件", "picviewer"};
    if (t == "md") return {"Markdown", "texter"};
    return {nullptr, "unknowfile"};  // "<ext> 文件"
}

bool path_is_prefix(const std::string& p, const char* prefix) {
    size_t len = std::strlen(prefix);
    return p == prefix || (p.compare(0, len, prefix) == 0 && p.size() > len && p[len] == '/');
}

// -- painting --------------------------------------------------------------
// Stand-in for xapi_DrawFA(handle, x, y, 8, "chevron-left"/"chevron-right").
void draw_chevron(Pixmap& c, int cx, int cy, bool left, uint32_t col) {
    for (int i = 0; i < 5; ++i) {
        int dx = left ? i : -i;
        for (int t = 0; t < 2; ++t) {
            int px = cx + dx + (left ? t : -t);
            c.set_pixel(px, cy - i, col);
            c.set_pixel(px, cy + i, col);
        }
    }
}

void paint_sidebar_item(Pixmap& c, int index, const SidebarItem& item) {
    int x = 8;
    int y = FM_CONTENT_TOP + index * 34;
    int w = sidebar_width() - 16;
    bool selected = std::strcmp(item.target, "/") == 0 ? g.path == "/"
                                                       : path_is_prefix(g.path, item.target);
    box(c, x, y, x + w, y + 28, selected ? kcolor(0xe5f3ffff) : kcolor(0xf8f8f8ff));
    outline(c, x, y, x + w, y + 28, selected ? kcolor(0x9cc7f4ff) : kcolor(0xe4e4e4ff));
    tx(c, x + 10, y + 7, item.label, selected ? kcolor(0x005a9eff) : kcolor(0x333333ff), 10);
}

void paint_sidebar(Pixmap& c) {
    int width = sidebar_width();
    if (width <= 0) return;
    box(c, 0, 120, width, g.h - 1, kcolor(0xf8f8f8ff));
    vline(c, 120, g.h - 1, width, kcolor(0xd6d6d6ff));
    tx(c, 12, 124, "常用位置", kcolor(0x333333ff), 10);
    for (int i = 0; i < (int)(sizeof(kSidebar) / sizeof(kSidebar[0])); ++i)
        paint_sidebar_item(c, i, kSidebar[i]);
}

void paint_fm_back(Pixmap& c) {
    box(c, 0, 0, g.w - 1, 25, kcolor(0xeaeaeaff));
    box(c, 52, 4, g.w - 5, 22, kcolor(0xffffffff));

    // xapi_DrawPNG(handle, 0, 26, fmr_width - 1, 94, ".../fm_bg.png")
    static Pixmap banner;
    static int banner_w = -1;
    if (banner_w != g.w) {
        Pixmap src;
        if (load_png(image_png("fm_bg.png").c_str(), src) && src.width > 0)
            banner = resize_png(src, g.w, 69);
        banner_w = g.w;
    }
    if (banner.width > 0)
        blend_png(c, 0, 26, banner);
    else
        box(c, 0, 26, g.w - 1, 94, kcolor(0x2878f0ff));

    draw_chevron(c, 9, 10, true, kcolor(0x333333ff));
    draw_chevron(c, 37, 10, false, kcolor(0x333333ff));
    tx_clip(c, 56, 2, g.path.c_str(), kcolor(0x000000ff), 11, g.w - 66);

    int bx1, by1, bx2, by2, ty1, ty2;
    if (scrollbar_rect(&bx1, &by1, &bx2, &by2) && scrollbar_thumb_rect(&ty1, &ty2))
        scrollbar_v(c, bx1, by1, bx2, by2, ty1, ty2);
}

void paint_item(Pixmap& c, int index, const DirNode& node, bool is_choosing) {
    int left = list_left();
    int y = FM_CONTENT_TOP + FM_ROW_HEIGHT * index;
    int right = list_right();
    box(c, left, y - 4, right, y + FM_ROW_HEIGHT - 4, kcolor(0xffffffff));
    if (is_choosing) box(c, left, y - 4, right, y + FM_ROW_HEIGHT - 4, kcolor(0xe5f3ffff));

    tx_clip(c, name_x(), y - 3, node.name.c_str(), kcolor(0x000000ff), 10,
            type_x() - name_x() - 8);

    if (node.is_dir) {
        icon(c, left + 4, y - 1, "folder", 16);
        tx(c, type_x(), y - 3, "文件夹", kcolor(0x6d6d6dff), 10);
        return;
    }

    TypeStyle st = style_for(node.name);
    icon(c, left + 5, y - 1, st.icon, 15);
    if (st.label) {
        tx(c, type_x(), y - 3, st.label, kcolor(0x6d6d6dff), 10);
    } else {
        std::string t;
        get_file_type(node.name, t);
        tx(c, type_x(), y - 3, (t + " 文件").c_str(), kcolor(0x6d6d6dff), 10);
    }

    char buf[32];
    long long kb = (node.length + 1023) / 1024;
    std::snprintf(buf, sizeof(buf), "%lld KB", kb);
    tx(c, size_x(), y - 3, buf, kcolor(0x6d6d6dff), 10);
}

long long now_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

}  // namespace

void filemanager_open(const char* path) {
    if (path && *path) navigate(path);
}

void filemanager_draw(Pixmap& c) {
    bool resized = (g.w != c.width || g.h != c.height);
    g.w = c.width;
    g.h = c.height;
    if (g.files.empty() && g.history.empty()) {
        const char* home = getenv("HOME");
        navigate(home && *home ? home : "/");
    } else if (resized) {
        clamp_scroll_base();
        g.duopage = (int)g.files.size() > visible_rows();
    }

    // paint_dir()
    box(c, 0, 0, g.w - 1, g.h - 1, kcolor(0xffffffff));
    paint_fm_back(c);
    paint_sidebar(c);

    hline(c, 0, g.w - 1, 141, kcolor(0xc4c4c4ff));
    tx(c, list_left() + 12, 120, "文件名称", kcolor(0x000000ff), 10);
    tx(c, type_x(), 120, "类型", kcolor(0x000000ff), 10);
    tx(c, size_x(), 120, "大小", kcolor(0x000000ff), 10);

    if (g.files.empty()) {
        // 视觉上居中偏左，与内核保持一致
        tx(c, g.w / 2 - 32, 154, "空文件夹", kcolor(0x6d6d6dff), 10);
        return;
    }

    int rows = visible_rows();
    int last = std::min((int)g.files.size(), g.base + rows);
    for (int i = g.base; i < last; ++i)
        paint_item(c, i - g.base, g.files[i], g.choosing == i - g.base);
}

void filemanager_click(int x, int y, int button) {
    if (button != 0) return;

    // Navigation chevrons in the address bar.
    if (y <= 25) {
        if (x < 28) {
            go_back();
            return;
        }
        if (x < 52) {
            go_forward();
            return;
        }
        return;
    }

    // Sidebar shortcuts.
    int sw = sidebar_width();
    if (sw > 0 && x < sw && y >= FM_CONTENT_TOP) {
        for (int i = 0; i < (int)(sizeof(kSidebar) / sizeof(kSidebar[0])); ++i) {
            int iy = FM_CONTENT_TOP + i * 34;
            if (x >= 8 && x <= 8 + sw - 16 && y >= iy && y <= iy + 28) {
                navigate(kSidebar[i].target);
                return;
            }
        }
        return;
    }

    // Scroll-bar track: page up / page down like the kernel widget.
    int bx1, by1, bx2, by2, ty1, ty2;
    if (scrollbar_rect(&bx1, &by1, &bx2, &by2) && x >= bx1 && x <= bx2 && y >= by1 && y <= by2) {
        if (scrollbar_thumb_rect(&ty1, &ty2)) {
            if (y < ty1) g.base -= visible_rows();
            else if (y > ty2) g.base += visible_rows();
            clamp_scroll_base();
        }
        return;
    }

    if (y < FM_CONTENT_TOP - 4) return;
    int row = (y - (FM_CONTENT_TOP - 4)) / FM_ROW_HEIGHT;
    int index = g.base + row;
    if (row < 0 || row >= visible_rows() || index >= (int)g.files.size()) {
        g.choosing = -1;
        return;
    }

    long long t = now_ms();
    bool dbl = (row == g.last_click_row) && (t - g.last_click_ms < 400);
    g.last_click_row = row;
    g.last_click_ms = t;
    g.choosing = row;

    if (!dbl) return;

    const DirNode& node = g.files[index];
    std::string full = join_path(g.path, node.name);
    if (node.is_dir) {
        navigate(full);
    } else {
        std::string t2;
        get_file_type(node.name, t2);
        // Text-ish files open in the built-in editor, matching the kernel's
        // "open with texter" default association.
        if (t2 != "png" && t2 != "jpg" && t2 != "jpeg" && t2 != "bmp") texter_open(full.c_str());
    }
}

void filemanager_key(int key, int mods) {
    (void)mods;
    int rows = visible_rows();
    switch (key) {
        case KEY_UP:
            if (g.choosing > 0) --g.choosing;
            else if (g.base > 0) --g.base;
            break;
        case KEY_DOWN:
            if (g.choosing + 1 < rows && g.base + g.choosing + 1 < (int)g.files.size()) ++g.choosing;
            else if (g.base + rows < (int)g.files.size()) ++g.base;
            break;
        case KEY_PAGE_UP:
            g.base -= rows;
            clamp_scroll_base();
            break;
        case KEY_PAGE_DOWN:
            g.base += rows;
            clamp_scroll_base();
            break;
        case KEY_BACKSPACE:
            go_parent();
            break;
        case KEY_ENTER: {
            int index = g.base + g.choosing;
            if (g.choosing < 0 || index >= (int)g.files.size()) break;
            const DirNode& node = g.files[index];
            std::string full = join_path(g.path, node.name);
            if (node.is_dir) navigate(full);
            else texter_open(full.c_str());
            break;
        }
        default:
            break;
    }
}

}  // namespace xjapp
