// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 文本编辑器 — a port of user/texter/texter.cpp.
//
// Layout metrics, colors and button geometry are copied verbatim from the
// XJ380 application; the storage layer is plain POSIX I/O. The kernel's modal
// file dialogs are replaced by an inline path prompt in the status bar, which
// is the smallest thing that keeps 打开 / 另存为 genuinely functional.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

#include <dirent.h>
#include <sys/stat.h>
#include <cctype>

namespace xjapp {

using namespace xjgui;

namespace {

const int TXR_APPBAR_H = 58;
const int TXR_COMMAND_H = 44;
const int TXR_STATUS_H = 28;
const int TXR_MARGIN_X = 18;
const int TXR_MARGIN_Y = 14;
const int TXR_EDITOR_PAD_X = 10;
const int TXR_EDITOR_PAD_Y = 8;
const int TXR_GUTTER_W = 54;
const int TXR_SCROLLBAR_W = 10;
const int TXR_LINE_H = 18;
const int TXR_CHAR_W = 8;

const uint32_t TXR_COLOR_APPBAR = 0x0f6cbfff;
const uint32_t TXR_COLOR_APPBAR_DARK = 0x074f91ff;
const uint32_t TXR_COLOR_BG = 0xf3f7fbff;
const uint32_t TXR_COLOR_COMMAND = 0xffffffff;
const uint32_t TXR_COLOR_EDITOR = 0xffffffff;
const uint32_t TXR_COLOR_GUTTER = 0xeef6ffff;
const uint32_t TXR_COLOR_BORDER = 0xcbd9e6ff;
const uint32_t TXR_COLOR_TEXT = 0x152433ff;
const uint32_t TXR_COLOR_MUTED = 0x637184ff;
const uint32_t TXR_COLOR_BLUE = 0x0f6cbfff;
const uint32_t TXR_COLOR_BLUE_LIGHT = 0xd7ebffff;
const uint32_t TXR_COLOR_BUTTON_BORDER = 0x9fc7ebff;
const uint32_t TXR_COLOR_BUTTON_TEXT = 0x084a83ff;
const uint32_t TXR_COLOR_SELECTION = 0xb8d8f8ff;
const uint32_t TXR_COLOR_STATUS = 0xeaf2fbff;
const uint32_t TXR_COLOR_WHITE = 0xffffffff;

enum { BTN_NEW = 101, BTN_OPEN = 102, BTN_SAVE = 103, BTN_SAVE_AS = 104 };

struct TexterButton {
    int id;
    const char* label;
    int x, y, w, h;
};

const TexterButton kButtons[] = {
    {BTN_NEW, "新建", 20, 0, 66, 28},
    {BTN_OPEN, "打开", 94, 0, 66, 28},
    {BTN_SAVE, "保存", 168, 0, 66, 28},
    {BTN_SAVE_AS, "另存为", 242, 0, 78, 28},
};

enum PromptMode { PROMPT_NONE = 0, PROMPT_OPEN, PROMPT_SAVE_AS };

struct State {
    int w = 900, h = 620;
    std::string text;
    int cursor = 0;
    int select_anchor = -1;
    int scroll_x = 0, scroll_y = 0;
    bool dirty = false;
    std::string file_path;
    std::string status = "就绪";

    PromptMode prompt = PROMPT_NONE;
    std::string prompt_buf;
};

State g;

// -- modal file-open dialog -------------------------------------------------
// A lightweight file explorer so "打开" shows a navigable list instead of the
// hidden inline path prompt. The XJ380 kernel used xfileexplorer for this; we
// render our own because the framework has no modal-dialog primitive.
struct FsEntry {
    std::string name;
    bool is_dir = false;
};

struct FileDialog {
    bool open = false;
    std::string dir = ".";
    std::vector<FsEntry> entries;
    int sel = 0;     // selected entry index
    int top = 0;     // first visible entry index
    int click_sel = -1;  // last single-clicked index (for double-click open)
};

FileDialog g_dlg;

// Forward declaration: defined in the file-I/O section below.
void do_open(const std::string& path);

void dlg_refresh() {
    g_dlg.entries.clear();
    DIR* d = ::opendir(g_dlg.dir.c_str());
    if (!d) return;
    struct dirent* de;
    while ((de = ::readdir(d)) != nullptr) {
        std::string n = de->d_name;
        if (n == "." || n == "..") continue;
        bool is_dir = false;
        struct stat st;
        std::string full = g_dlg.dir + "/" + n;
        if (::stat(full.c_str(), &st) == 0) is_dir = S_ISDIR(st.st_mode);
        g_dlg.entries.push_back({n, is_dir});
    }
    ::closedir(d);
    std::sort(g_dlg.entries.begin(), g_dlg.entries.end(),
              [](const FsEntry& a, const FsEntry& b) {
                  if (a.is_dir != b.is_dir) return a.is_dir;  // folders first
                  return a.name < b.name;
              });
    if (g_dlg.sel >= (int)g_dlg.entries.size()) g_dlg.sel = (int)g_dlg.entries.size() - 1;
    if (g_dlg.sel < 0) g_dlg.sel = 0;
}

void dlg_open() {
    g_dlg.open = true;
    g_dlg.dir = ".";
    g_dlg.sel = 0;
    g_dlg.top = 0;
    g_dlg.click_sel = -1;
    dlg_refresh();
}

void dlg_enter() {
    if (g_dlg.sel < 0 || g_dlg.sel >= (int)g_dlg.entries.size()) return;
    const FsEntry& e = g_dlg.entries[g_dlg.sel];
    std::string full = g_dlg.dir + "/" + e.name;
    if (e.is_dir) {
        g_dlg.dir = full;
        g_dlg.sel = 0;
        g_dlg.top = 0;
        g_dlg.click_sel = -1;
        dlg_refresh();
    } else {
        do_open(full);
        g_dlg.open = false;
    }
}

void dlg_up() {
    if (g_dlg.dir == "." || g_dlg.dir == "/") {
        g_dlg.dir = ".";
    } else {
        size_t p = g_dlg.dir.find_last_of('/');
        if (p == std::string::npos) g_dlg.dir = ".";
        else if (p == 0) g_dlg.dir = "/";
        else g_dlg.dir = g_dlg.dir.substr(0, p);
    }
    g_dlg.sel = 0;
    g_dlg.top = 0;
    g_dlg.click_sel = -1;
    dlg_refresh();
}

// Dialog geometry, shared by paint and hit-testing.
struct DlgRect {
    int x, y, w, h;
};
DlgRect dlg_rect() {
    int w = g.w - 160;
    if (w < 440) w = 440;
    int h = g.h - 160;
    if (h < 320) h = 320;
    return {(g.w - w) / 2, (g.h - h) / 2, w, h};
}

const int DLG_ROW_H = 22;
const int DLG_HEADER_H = 40;
const int DLG_FOOTER_H = 48;

int dlg_list_top() { return dlg_rect().y + DLG_HEADER_H + 6; }
int dlg_list_bottom() { return dlg_rect().y + dlg_rect().h - DLG_FOOTER_H - 6; }

// Footer buttons "打开"/"取消". Geometry is shared by paint and hit-testing.
struct DlgBtn {
    int x, y, w, h;
};
void dlg_footer_buttons(DlgBtn* open_btn, DlgBtn* cancel_btn) {
    DlgRect dr = dlg_rect();
    int fy = dr.y + dr.h - DLG_FOOTER_H;
    int by = fy + (DLG_FOOTER_H - 28) / 2;
    int margin = 16;
    int cw = 80, ow = 80;
    cancel_btn->x = dr.x + dr.w - margin - cw;
    cancel_btn->w = cw;
    cancel_btn->y = by;
    cancel_btn->h = 28;
    open_btn->x = cancel_btn->x - 10 - ow;
    open_btn->w = ow;
    open_btn->y = by;
    open_btn->h = 28;
}


// -- layout, verbatim ------------------------------------------------------
int command_top() { return TXR_APPBAR_H; }
int editor_frame_top() { return TXR_APPBAR_H + TXR_COMMAND_H + TXR_MARGIN_Y; }
int editor_frame_bottom() { return g.h - TXR_STATUS_H - TXR_MARGIN_Y; }
int editor_frame_left() { return TXR_MARGIN_X; }
int editor_frame_right() { return g.w - TXR_MARGIN_X - 1; }
int text_area_top() { return editor_frame_top() + TXR_EDITOR_PAD_Y; }
int text_area_bottom() { return editor_frame_bottom() - TXR_EDITOR_PAD_Y; }
int text_area_left() { return editor_frame_left() + TXR_GUTTER_W + TXR_EDITOR_PAD_X; }
int text_area_right() { return editor_frame_right() - TXR_SCROLLBAR_W - TXR_EDITOR_PAD_X; }
int gutter_left() { return editor_frame_left(); }
int gutter_right() { return editor_frame_left() + TXR_GUTTER_W - 1; }
int scrollbar_left() { return editor_frame_right() - TXR_SCROLLBAR_W + 1; }
int scrollbar_right() { return editor_frame_right(); }

int visible_rows() {
    int h = g.h - TXR_APPBAR_H - TXR_COMMAND_H - TXR_STATUS_H - TXR_MARGIN_Y * 2 -
            TXR_EDITOR_PAD_Y * 2;
    int rows = h / TXR_LINE_H;
    return rows < 1 ? 1 : rows;
}

int visible_cols() {
    int w = g.w - TXR_MARGIN_X * 2 - TXR_GUTTER_W - TXR_SCROLLBAR_W - TXR_EDITOR_PAD_X * 2;
    int cols = w / TXR_CHAR_W;
    return cols < 1 ? 1 : cols;
}

// The kernel draws chrome text with xapi_DrawSWText, the built-in 8x16 face.
// Logical size 8 gives TTFont the same 16px cell height.
void sw(Pixmap& c, int x, int y, const char* s, uint32_t col) {
    tx(c, x, y, s, kcolor(col), 8);
}

// -- editing ---------------------------------------------------------------
void set_status(const std::string& s) { g.status = s; }

void cursor_line_col(int pos, int* line, int* col) {
    int l = 0, cc = 0;
    if (pos < 0) pos = 0;
    if (pos > (int)g.text.size()) pos = (int)g.text.size();
    for (int i = 0; i < pos; ++i) {
        if (g.text[i] == '\n') {
            ++l;
            cc = 0;
        } else {
            ++cc;
        }
    }
    *line = l;
    *col = cc;
}

void normalize_selection(int* start, int* end) {
    if (g.select_anchor < 0 || g.select_anchor == g.cursor) {
        *start = -1;
        *end = -1;
        return;
    }
    *start = g.select_anchor < g.cursor ? g.select_anchor : g.cursor;
    *end = g.select_anchor < g.cursor ? g.cursor : g.select_anchor;
}

void ensure_cursor_visible() {
    int line, col;
    cursor_line_col(g.cursor, &line, &col);
    int rows = visible_rows();
    int cols = visible_cols();
    if (line < g.scroll_y) g.scroll_y = line;
    if (line >= g.scroll_y + rows) g.scroll_y = line - rows + 1;
    if (col < g.scroll_x) g.scroll_x = col;
    if (col >= g.scroll_x + cols) g.scroll_x = col - cols + 1;
    if (g.scroll_y < 0) g.scroll_y = 0;
    if (g.scroll_x < 0) g.scroll_x = 0;
}

void move_cursor_to(int pos, bool keep_selection) {
    if (pos < 0) pos = 0;
    if (pos > (int)g.text.size()) pos = (int)g.text.size();
    if (!keep_selection) g.select_anchor = -1;
    else if (g.select_anchor < 0) g.select_anchor = g.cursor;
    g.cursor = pos;
    ensure_cursor_visible();
}

void delete_selection() {
    int s, e;
    normalize_selection(&s, &e);
    if (s < 0) return;
    g.text.erase(s, e - s);
    g.cursor = s;
    g.select_anchor = -1;
    g.dirty = true;
}

void insert_bytes(const char* t, int len) {
    if (!t || len <= 0) return;
    delete_selection();
    g.text.insert(g.cursor, t, len);
    g.cursor += len;
    g.dirty = true;
    ensure_cursor_visible();
}

void backspace() {
    int s, e;
    normalize_selection(&s, &e);
    if (s >= 0) {
        delete_selection();
        ensure_cursor_visible();
        return;
    }
    if (g.cursor <= 0) return;
    g.text.erase(g.cursor - 1, 1);
    --g.cursor;
    g.dirty = true;
    ensure_cursor_visible();
}

void delete_forward() {
    int s, e;
    normalize_selection(&s, &e);
    if (s >= 0) {
        delete_selection();
        return;
    }
    if (g.cursor >= (int)g.text.size()) return;
    g.text.erase(g.cursor, 1);
    g.dirty = true;
}

int line_start(int pos) {
    while (pos > 0 && g.text[pos - 1] != '\n') --pos;
    return pos;
}

int line_end(int pos) {
    while (pos < (int)g.text.size() && g.text[pos] != '\n') ++pos;
    return pos;
}

int offset_for(int line, int col) {
    int pos = 0, l = 0;
    while (l < line && pos < (int)g.text.size()) {
        if (g.text[pos] == '\n') ++l;
        ++pos;
    }
    int end = line_end(pos);
    int target = pos + col;
    return target > end ? end : target;
}

// -- file I/O --------------------------------------------------------------
void do_new() {
    g.text.clear();
    g.cursor = 0;
    g.select_anchor = -1;
    g.scroll_x = g.scroll_y = 0;
    g.file_path.clear();
    g.dirty = false;
    set_status("新建文档");
}

void do_open(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        set_status("无法打开：" + path);
        return;
    }
    std::string buf;
    char tmp[4096];
    size_t n;
    while ((n = std::fread(tmp, 1, sizeof(tmp), f)) > 0) buf.append(tmp, n);
    std::fclose(f);
    g.text = std::move(buf);
    g.file_path = path;
    g.cursor = 0;
    g.select_anchor = -1;
    g.scroll_x = g.scroll_y = 0;
    g.dirty = false;
    char msg[192];
    std::snprintf(msg, sizeof(msg), "已打开 %d 字节", (int)g.text.size());
    set_status(msg);
}

void do_save(const std::string& path) {
    if (path.empty()) {
        g.prompt = PROMPT_SAVE_AS;
        g.prompt_buf.clear();
        set_status("请输入保存路径");
        return;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        set_status("无法写入：" + path);
        return;
    }
    std::fwrite(g.text.data(), 1, g.text.size(), f);
    std::fclose(f);
    g.file_path = path;
    g.dirty = false;
    set_status("已保存");
}

void activate_button(int id) {
    switch (id) {
        case BTN_NEW:
            do_new();
            break;
        case BTN_OPEN:
            dlg_open();
            break;
        case BTN_SAVE:
            do_save(g.file_path);
            break;
        case BTN_SAVE_AS:
            g.prompt = PROMPT_SAVE_AS;
            g.prompt_buf = g.file_path;
            set_status("输入另存为路径，回车确认");
            break;
        default:
            break;
    }
}

// -- painting --------------------------------------------------------------
void draw_command_button(Pixmap& c, const TexterButton& b) {
    int y = command_top() + b.y + 8;
    box(c, b.x, y, b.x + b.w, y + b.h, kcolor(TXR_COLOR_BLUE_LIGHT));
    outline(c, b.x, y, b.x + b.w, y + b.h, kcolor(TXR_COLOR_BUTTON_BORDER));
    sw(c, b.x + 15, y + 7, b.label, TXR_COLOR_BUTTON_TEXT);
}

int hit_command_button(int x, int y) {
    for (const TexterButton& b : kButtons) {
        int by = command_top() + b.y + 8;
        if (x >= b.x && x <= b.x + b.w && y >= by && y <= by + b.h) return b.id;
    }
    return 0;
}

void render_layout(Pixmap& c) {
    box(c, 0, 0, g.w - 1, g.h - 1, kcolor(TXR_COLOR_BG));
    box(c, 0, 0, g.w - 1, TXR_APPBAR_H - 1, kcolor(TXR_COLOR_APPBAR));
    box(c, 0, TXR_APPBAR_H - 3, g.w - 1, TXR_APPBAR_H - 1, kcolor(TXR_COLOR_APPBAR_DARK));
    box(c, 0, command_top(), g.w - 1, command_top() + TXR_COMMAND_H - 1, kcolor(TXR_COLOR_COMMAND));
    hline(c, 0, g.w - 1, command_top() + TXR_COMMAND_H - 1, kcolor(TXR_COLOR_BORDER));
    box(c, 0, g.h - TXR_STATUS_H, g.w - 1, g.h - 1, kcolor(TXR_COLOR_STATUS));
    hline(c, 0, g.w - 1, g.h - TXR_STATUS_H, kcolor(TXR_COLOR_BORDER));

    sw(c, 20, 12, "文本编辑器", TXR_COLOR_WHITE);
    sw(c, 20, 34, g.file_path.empty() ? "未命名文档" : g.file_path.c_str(), 0xd8ecffff);

    for (const TexterButton& b : kButtons) draw_command_button(c, b);
    sw(c, 350, command_top() + 13, "UTF-8 纯文本", TXR_COLOR_MUTED);
}

void render_text_area(Pixmap& c) {
    box(c, editor_frame_left(), editor_frame_top(), editor_frame_right(), editor_frame_bottom(),
        kcolor(TXR_COLOR_EDITOR));
    box(c, gutter_left(), editor_frame_top(), gutter_right(), editor_frame_bottom(),
        kcolor(TXR_COLOR_GUTTER));
    vline(c, editor_frame_top(), editor_frame_bottom(), gutter_right(), kcolor(TXR_COLOR_BORDER));
    box(c, scrollbar_left(), editor_frame_top(), scrollbar_right(), editor_frame_bottom(),
        kcolor(0xe7eef6ff));

    int sel_start, sel_end;
    normalize_selection(&sel_start, &sel_end);

    int rows = visible_rows();
    int cols = visible_cols();

    for (int row = 0; row < rows; ++row) {
        int y = text_area_top() + row * TXR_LINE_H;
        if (y + TXR_LINE_H > text_area_bottom()) break;
        char label[16];
        std::snprintf(label, sizeof(label), "%d", g.scroll_y + 1 + row);
        sw(c, gutter_left() + 10, y, label, TXR_COLOR_MUTED);
    }

    int line_no = 0, col = 0;
    bool cursor_drawn = false;
    int len = (int)g.text.size();
    for (int i = 0; i <= len; ++i) {
        bool end = (i == len);
        char ch = end ? '\0' : g.text[i];

        if (line_no >= g.scroll_y && line_no < g.scroll_y + rows) {
            int visible_col = col - g.scroll_x;
            if (!end && ch != '\n' && visible_col >= 0 && visible_col < cols) {
                int x = text_area_left() + visible_col * TXR_CHAR_W;
                int y = text_area_top() + (line_no - g.scroll_y) * TXR_LINE_H;
                if (sel_start >= 0 && i >= sel_start && i < sel_end)
                    box(c, x - 1, y, x + TXR_CHAR_W, y + TXR_LINE_H - 1, kcolor(TXR_COLOR_SELECTION));
                char buf[2] = {ch, '\0'};
                sw(c, x, y, buf, TXR_COLOR_TEXT);
            }
            if (i == g.cursor && !cursor_drawn) {
                int cx = text_area_left() + (col - g.scroll_x) * TXR_CHAR_W;
                int cy = text_area_top() + (line_no - g.scroll_y) * TXR_LINE_H;
                if (cx < text_area_left()) cx = text_area_left();
                if (cx > text_area_right()) cx = text_area_right();
                vline(c, cy, cy + TXR_LINE_H - 2, cx, kcolor(TXR_COLOR_BLUE));
                cursor_drawn = true;
            }
        }

        if (end) break;
        if (ch == '\n') {
            ++line_no;
            col = 0;
        } else {
            ++col;
        }
    }

    int total_lines = 1;
    for (char ch : g.text)
        if (ch == '\n') ++total_lines;
    if (total_lines > rows) {
        int track_top = editor_frame_top() + 8;
        int track_bottom = editor_frame_bottom() - 8;
        int track_h = track_bottom - track_top;
        if (track_h < 1) track_h = 1;
        int thumb_h = track_h * rows / total_lines;
        if (thumb_h < 24) thumb_h = 24;
        int max_scroll = total_lines - rows;
        if (max_scroll < 1) max_scroll = 1;
        int thumb_y = track_top + (track_h - thumb_h) * g.scroll_y / max_scroll;
        box(c, scrollbar_left() + 2, thumb_y, scrollbar_right() - 2, thumb_y + thumb_h,
            kcolor(TXR_COLOR_BLUE));
    }
}

void render_status_bar(Pixmap& c) {
    box(c, 0, g.h - TXR_STATUS_H, g.w - 1, g.h - 1, kcolor(TXR_COLOR_STATUS));
    hline(c, 0, g.w - 1, g.h - TXR_STATUS_H, kcolor(TXR_COLOR_BORDER));

    if (g.prompt != PROMPT_NONE) {
        std::string line = (g.prompt == PROMPT_OPEN ? "打开: " : "另存为: ") + g.prompt_buf + "_";
        sw(c, 14, g.h - 22, line.c_str(), TXR_COLOR_BLUE);
        return;
    }

    int line, col;
    cursor_line_col(g.cursor, &line, &col);
    char info[320];
    std::snprintf(info, sizeof(info), "%s | 行 %d，列 %d | %d 字节 | %s%s",
                  g.file_path.empty() ? "未命名" : g.file_path.c_str(), line + 1, col + 1,
                  (int)g.text.size(), g.dirty ? "未保存 | " : "", g.status.c_str());
    sw(c, 14, g.h - 22, info, TXR_COLOR_MUTED);
}

void render_dialog(Pixmap& c) {
    DlgRect dr = dlg_rect();
    // Modal panel.
    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(0xffffff));
    outline(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + dr.h - 1, kcolor(0x5b7aa0ff));
    // Header.
    box(c, dr.x, dr.y, dr.x + dr.w - 1, dr.y + DLG_HEADER_H - 1, kcolor(TXR_COLOR_APPBAR));
    sw(c, dr.x + 16, dr.y + 11, "打开文件", TXR_COLOR_WHITE);
    std::string path = (g_dlg.dir == "." ? "./" : g_dlg.dir);
    sw(c, dr.x + 16, dr.y + 25, path.c_str(), 0xd8ecffff);
    // List area.
    int lt = dlg_list_top();
    int lb = dlg_list_bottom();
    box(c, dr.x + 8, lt - 4, dr.x + dr.w - 9, lb + 3, kcolor(0xffffff));
    outline(c, dr.x + 8, lt - 4, dr.x + dr.w - 9, lb + 3, kcolor(TXR_COLOR_BORDER));

    int list_h = lb - lt;
    int visible = list_h / DLG_ROW_H;
    if (g_dlg.sel < g_dlg.top) g_dlg.top = g_dlg.sel;
    if (g_dlg.sel >= g_dlg.top + visible) g_dlg.top = g_dlg.sel - visible + 1;
    if (g_dlg.top < 0) g_dlg.top = 0;
    for (int i = 0; i < visible; ++i) {
        int idx = g_dlg.top + i;
        if (idx >= (int)g_dlg.entries.size()) break;
        int y = lt + i * DLG_ROW_H;
        if (idx == g_dlg.sel)
            box(c, dr.x + 10, y, dr.x + dr.w - 11, y + DLG_ROW_H - 1,
                kcolor(TXR_COLOR_BLUE_LIGHT));
        const FsEntry& e = g_dlg.entries[idx];
        std::string label = (e.is_dir ? "[DIR] " : "      ") + e.name;
        sw(c, dr.x + 16, y + 4, label.c_str(), e.is_dir ? TXR_COLOR_BLUE : TXR_COLOR_TEXT);
    }
    // Footer.
    int fy = dr.y + dr.h - DLG_FOOTER_H;
    hline(c, dr.x, dr.x + dr.w - 1, fy, kcolor(TXR_COLOR_BORDER));
    DlgBtn ob, cb;
    dlg_footer_buttons(&ob, &cb);
    box(c, ob.x, ob.y, ob.x + ob.w - 1, ob.y + ob.h - 1, kcolor(TXR_COLOR_BLUE));
    sw(c, ob.x + 24, ob.y + 8, "打开", TXR_COLOR_WHITE);
    box(c, cb.x, cb.y, cb.x + cb.w - 1, cb.y + cb.h - 1, kcolor(0xffffff));
    outline(c, cb.x, cb.y, cb.x + cb.w - 1, cb.y + cb.h - 1, kcolor(TXR_COLOR_BUTTON_BORDER));
    sw(c, cb.x + 24, cb.y + 8, "取消", TXR_COLOR_BUTTON_TEXT);
    sw(c, dr.x + 16, ob.y + 9, "↑↓选择  Enter打开  Backspace上级", TXR_COLOR_MUTED);
}

}  // namespace

void texter_open(const char* path) {
    if (path && *path) do_open(path);
}

void texter_draw(Pixmap& c) {
    g.w = c.width;
    g.h = c.height;
    render_layout(c);
    render_text_area(c);
    render_status_bar(c);
    if (g_dlg.open) render_dialog(c);
}

void texter_click(int x, int y, int button) {
    if (button != 0) return;

    if (g_dlg.open) {
        DlgRect dr = dlg_rect();
        if (x < dr.x || x > dr.x + dr.w || y < dr.y || y > dr.y + dr.h) return;
        DlgBtn ob, cb;
        dlg_footer_buttons(&ob, &cb);
        if (y >= ob.y && y <= ob.y + ob.h - 1) {
            if (x >= ob.x && x <= ob.x + ob.w - 1) {
                dlg_enter();
                return;
            }
            if (x >= cb.x && x <= cb.x + cb.w - 1) {
                g_dlg.open = false;
                return;
            }
        }
        int lt = dlg_list_top();
        int lb = dlg_list_bottom();
        if (y >= lt && y <= lb) {
            int idx = g_dlg.top + (y - lt) / DLG_ROW_H;
            if (idx >= 0 && idx < (int)g_dlg.entries.size()) {
                if (idx == g_dlg.click_sel) {
                    g_dlg.click_sel = -1;
                    dlg_enter();  // second click on the same row opens it
                } else {
                    g_dlg.sel = idx;
                    g_dlg.click_sel = idx;
                }
            }
        }
        return;
    }

    int id = hit_command_button(x, y);
    if (id) {
        activate_button(id);
        return;
    }

    if (x < text_area_left() - TXR_EDITOR_PAD_X || y < text_area_top()) return;
    if (y > text_area_bottom() || x > text_area_right()) return;

    int row = (y - text_area_top()) / TXR_LINE_H;
    int col = (x - text_area_left() + TXR_CHAR_W / 2) / TXR_CHAR_W;
    if (col < 0) col = 0;
    move_cursor_to(offset_for(g.scroll_y + row, g.scroll_x + col), false);
}

void texter_key(int key, int mods) {
    // The file dialog is modal: it swallows all keys while open.
    if (g_dlg.open) {
        switch (key) {
            case KEY_UP:
                if (g_dlg.sel > 0) --g_dlg.sel;
                break;
            case KEY_DOWN:
                if (g_dlg.sel < (int)g_dlg.entries.size() - 1) ++g_dlg.sel;
                break;
            case KEY_ENTER:
                dlg_enter();
                break;
            case KEY_BACKSPACE:
                dlg_up();
                break;
            case KEY_ESC:
                g_dlg.open = false;
                break;
            default:
                if (key >= 32 && key < 127) {
                    char ch = (char)key;
                    for (size_t i = 0; i < g_dlg.entries.size(); ++i) {
                        if (std::tolower((unsigned char)g_dlg.entries[i].name[0]) ==
                            std::tolower((unsigned char)ch)) {
                            g_dlg.sel = (int)i;
                            break;
                        }
                    }
                }
                break;
        }
        return;
    }

    const bool shift = (mods & 1) != 0;
    const bool ctrl = (mods & 2) != 0;

    if (g.prompt != PROMPT_NONE) {
        if (key == KEY_ENTER) {
            std::string p = g.prompt_buf;
            PromptMode mode = g.prompt;
            g.prompt = PROMPT_NONE;
            if (!p.empty()) {
                if (mode == PROMPT_OPEN) do_open(p);
                else do_save(p);
            }
        } else if (key == KEY_BACKSPACE) {
            if (!g.prompt_buf.empty()) g.prompt_buf.pop_back();
        } else if (key == KEY_ESC) {
            g.prompt = PROMPT_NONE;
            set_status("已取消");
        } else if (key >= 32 && key < 127) {
            g.prompt_buf.push_back((char)key);
        }
        return;
    }

    if (ctrl) {
        switch (key) {
            case 's':
            case 'S':
                do_save(g.file_path);
                return;
            case 'o':
            case 'O':
                activate_button(BTN_OPEN);
                return;
            case 'n':
            case 'N':
                do_new();
                return;
            case 'a':
            case 'A':
                g.select_anchor = 0;
                move_cursor_to((int)g.text.size(), true);
                return;
            default:
                return;
        }
    }

    int line, col;
    switch (key) {
        case KEY_LEFT:
            move_cursor_to(g.cursor - 1, shift);
            return;
        case KEY_RIGHT:
            move_cursor_to(g.cursor + 1, shift);
            return;
        case KEY_UP:
            cursor_line_col(g.cursor, &line, &col);
            if (line > 0) move_cursor_to(offset_for(line - 1, col), shift);
            return;
        case KEY_DOWN:
            cursor_line_col(g.cursor, &line, &col);
            move_cursor_to(offset_for(line + 1, col), shift);
            return;
        case KEY_HOME:
            move_cursor_to(line_start(g.cursor), shift);
            return;
        case KEY_END:
            move_cursor_to(line_end(g.cursor), shift);
            return;
        case KEY_PAGE_UP:
            cursor_line_col(g.cursor, &line, &col);
            move_cursor_to(offset_for(line - visible_rows() < 0 ? 0 : line - visible_rows(), col),
                           shift);
            return;
        case KEY_PAGE_DOWN:
            cursor_line_col(g.cursor, &line, &col);
            move_cursor_to(offset_for(line + visible_rows(), col), shift);
            return;
        case KEY_BACKSPACE:
            backspace();
            return;
        case KEY_DELETE:
            delete_forward();
            return;
        case KEY_ENTER: {
            char nl = '\n';
            insert_bytes(&nl, 1);
            return;
        }
        case KEY_TAB: {
            const char* spaces = "    ";
            insert_bytes(spaces, 4);
            return;
        }
        default:
            break;
    }

    if (key >= 32 && key < 127) {
        char ch = (char)key;
        if (shift) {
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            else {
                static const char* kLower = "`1234567890-=[]\\;',./";
                static const char* kUpper = "~!@#$%^&*()_+{}|:\"<>?";
                const char* p = std::strchr(kLower, ch);
                if (p) ch = kUpper[p - kLower];
            }
        }
        insert_bytes(&ch, 1);
    }
}

}  // namespace xjapp
