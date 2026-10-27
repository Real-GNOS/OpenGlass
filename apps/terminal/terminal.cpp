// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 终端 — a real PTY terminal emulator for XJGUI.
//
// Inspired by SpaceTerminal (user-provided reference), but rendered directly
// into an XJGUI Pixmap so it can be hosted by xdesktopcore or run standalone.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

#include <fcntl.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace xjapp {

using namespace xjgui;

namespace {

// user/busyterm.rs: 9x16 cells, 8/4/8/16 padding and the same dark palette.
const int CELL_W = 9;
const int CELL_H = 16;
const int PAD_LEFT = 8;
const int PAD_TOP = 4;
const int PAD_RIGHT = 8;
const int PAD_BOTTOM = 16;
const int SCROLLBAR_W = 4;
// XJ380 renders the shell terminal with the 8x16 bitmap face; logical size 8
// gives TTFont the same 16px cell height.
const int TERM_FONT_SIZE = 8;

inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) { return pack_rgba(r, g, b, 255); }

const uint32_t COLOR_BG = rgb(0x0b, 0x0f, 0x14);
const uint32_t COLOR_FG = rgb(0xe6, 0xed, 0xf3);
const uint32_t COLOR_MUTED = rgb(0x7d, 0x8b, 0x9c);
const uint32_t COLOR_SCROLL_TRACK = rgb(0x11, 0x18, 0x20);
const uint32_t COLOR_SCROLL_THUMB = rgb(0x3b, 0x4a, 0x5a);

uint32_t color256(int n) {
    static uint32_t pal[256];
    static bool ready = false;
    if (!ready) {
        const uint8_t base[16][3] = {
            {0,0,0},{205,49,49},{13,188,121},{229,229,16},
            {36,114,200},{188,63,188},{17,168,205},{229,229,229},
            {102,102,102},{241,67,67},{34,200,135},{245,245,67},
            {59,142,234},{214,112,214},{41,184,219},{255,255,255},
        };
        for (int i = 0; i < 16; i++)
            pal[i] = rgb(base[i][0], base[i][1], base[i][2]);
        static const uint8_t lv[6] = {0,95,135,175,215,255};
        for (int i = 0; i < 216; i++)
            pal[16 + i] = rgb(lv[(i/36)%6], lv[(i/6)%6], lv[i%6]);
        for (int i = 0; i < 24; i++) {
            uint8_t v = 8 + i * 10;
            pal[232 + i] = rgb(v, v, v);
        }
        ready = true;
    }
    if (n < 0 || n >= 256) return COLOR_FG;
    return pal[n];
}

uint32_t lighten(uint32_t c) {
    uint8_t r = (c >> 24) & 0xff, g = (c >> 16) & 0xff, b = (c >> 8) & 0xff, a = c & 0xff;
    r = (uint8_t)std::min(255, (int)r + 40);
    g = (uint8_t)std::min(255, (int)g + 40);
    b = (uint8_t)std::min(255, (int)b + 40);
    return pack_rgba(r, g, b, a);
}

int char_cells(uint32_t cp) {
    if (cp >= 0x20 && cp <= 0x7e) return 1;
    if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0)) return 0;
    // Combining marks and variation selectors attach to the previous cell.
    if ((cp >= 0x0300 && cp <= 0x036f) ||
        (cp >= 0x1ab0 && cp <= 0x1aff) ||
        (cp >= 0x1dc0 && cp <= 0x1dff) ||
        (cp >= 0x20d0 && cp <= 0x20ff) ||
        (cp >= 0xfe20 && cp <= 0xfe2f) ||
        cp == 0x200d || (cp >= 0xfe00 && cp <= 0xfe0f))
        return 0;
    if ((cp >= 0x1100 && cp <= 0x115f) ||
        (cp >= 0x2600 && cp <= 0x27bf) ||
        (cp >= 0x2b00 && cp <= 0x2bff) ||
        (cp >= 0x2e80 && cp <= 0x303e) ||
        (cp >= 0x3040 && cp <= 0x33bf) ||
        (cp >= 0x3400 && cp <= 0x4dbf) ||
        (cp >= 0x4e00 && cp <= 0xa4cf) ||
        (cp >= 0xac00 && cp <= 0xd7af) ||
        (cp >= 0xf900 && cp <= 0xfaff) ||
        (cp >= 0xfe30 && cp <= 0xfe4f) ||
        (cp >= 0xff01 && cp <= 0xff60) ||
        (cp >= 0xffe0 && cp <= 0xffe6) ||
        (cp >= 0x1f000 && cp <= 0x1faff) ||
        (cp >= 0x20000 && cp <= 0x2fa1f) ||
        (cp >= 0x30000 && cp <= 0x323af))
        return 2;
    return 1;
}

struct Cell {
    uint32_t ch = ' ';
    uint32_t fg = COLOR_FG;
    uint32_t bg = COLOR_BG;
    bool bold = false;
    bool underline = false;
    bool reverse = false;
    bool conceal = false;
    bool wide = false;
    bool wide_tail = false;
};

struct State {
    int cols = 80, rows = 24;
    std::vector<std::vector<Cell>> screen;
    std::deque<std::vector<Cell>> scrollback;
    int scroll_offset = 0;
    int cursor_x = 0, cursor_y = 0;
    bool cursor_visible = true;

    uint32_t cur_fg = COLOR_FG;
    uint32_t cur_bg = COLOR_BG;
    bool cur_bold = false, cur_underline = false, cur_reverse = false, cur_conceal = false;

    int scroll_top = 0, scroll_bottom = 0;
    bool app_cursor = false;
    bool auto_wrap = true;
    bool origin_mode = false;
    bool alt_screen = false;
    std::vector<std::vector<Cell>> saved_screen;
    int saved_cursor_x = 0, saved_cursor_y = 0;

    enum class Mode { Ground, Esc, Csi, Osc } mode = Mode::Ground;
    std::string seq;
    bool skip_next = false;
    bool bracketed_paste = false;

    int pty_fd = -1;
    pid_t child_pid = -1;
    bool closed = false;
    std::string title = "终端";

    int utf8_stage = 0;
    int utf8_need = 0;
    unsigned char utf8_buf[4];

    State() { screen.assign(rows, std::vector<Cell>(cols)); }
};

State& st() { static State s; return s; }

// XJ380C carries the CJK companion face. Its 16px outlines are much cleaner
// than the full-face's complex CJK glyphs at terminal size; XJ380F remains the
// fallback for characters the companion does not cover.
const Font* terminal_cjk_font() {
    static const Font* cached = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        cached = load_ttf_font(font_path("XJ380C.ttf").c_str(),
                               font_path("XJ380F.ttf").c_str());
    }
    return cached;
}

int visible_cols(int w) { return std::max(1, (w - PAD_LEFT - PAD_RIGHT) / CELL_W); }
int visible_rows(int h) { return std::max(1, (h - PAD_TOP - PAD_BOTTOM) / CELL_H); }

void set_cell_default(Cell& c) {
    c.ch = ' ';
    c.fg = COLOR_FG;
    c.bg = COLOR_BG;
    c.bold = c.underline = c.reverse = c.conceal = false;
    c.wide = c.wide_tail = false;
}

void clear_row(std::vector<Cell>& row) {
    State& s = st();
    for (auto& c : row) {
        c.ch = ' ';
        c.fg = s.cur_fg;
        c.bg = s.cur_bg;
        c.bold = s.cur_bold;
        c.underline = s.cur_underline;
        c.reverse = s.cur_reverse;
        c.conceal = s.cur_conceal;
        c.wide = c.wide_tail = false;
    }
}

void resize_screen(int cols, int rows) {
    State& s = st();
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    if (s.cols == cols && s.rows == rows) return;

    const int old_cols = s.cols;
    const int old_rows = s.rows;
    std::vector<std::vector<Cell>> old = std::move(s.screen);
    s.screen.assign(rows, std::vector<Cell>(cols));
    for (auto& row : s.screen)
        for (auto& cell : row) set_cell_default(cell);

    if (rows < old_rows) {
        const int drop = old_rows - rows;
        for (int r = 0; r < drop; r++) {
            std::vector<Cell> line = std::move(old[r]);
            line.resize(cols);
            for (int c = old_cols; c < cols; c++) set_cell_default(line[c]);
            s.scrollback.push_back(std::move(line));
            if (s.scrollback.size() > 5000) {
                s.scrollback.pop_front();
                if (s.scroll_offset > 0) s.scroll_offset--;
            }
        }
        if (s.scroll_offset > 0) s.scroll_offset += drop;
        s.cursor_y -= drop;
    }

    const int copy_rows = std::min(rows, old_rows);
    const int src_row = rows < old_rows ? old_rows - rows : 0;
    for (int r = 0; r < copy_rows; r++) {
        const int copy_cols = std::min(cols, old_cols);
        for (int c = 0; c < copy_cols; c++)
            s.screen[r][c] = old[src_row + r][c];
    }

    s.cols = cols; s.rows = rows;
    if (s.cursor_x < 0) s.cursor_x = 0;
    if (s.cursor_y < 0) s.cursor_y = 0;
    if (s.cursor_x >= cols) s.cursor_x = cols - 1;
    if (s.cursor_y >= rows) s.cursor_y = rows - 1;
    s.scroll_top = 0;
    s.scroll_bottom = rows;
    if (s.scroll_offset > (int)s.scrollback.size())
        s.scroll_offset = (int)s.scrollback.size();
}

bool spawn_shell() {
    State& s = st();
    if (s.pty_fd >= 0) return true;

    const char* shell = getenv("SHELL");
    if (!shell || !*shell || access(shell, X_OK) != 0) shell = "/bin/bash";
    if (access(shell, X_OK) != 0) shell = "/bin/sh";

    struct winsize ws = {};
    ws.ws_row = (unsigned short)s.rows;
    ws.ws_col = (unsigned short)s.cols;
    ws.ws_xpixel = (unsigned short)(s.cols * CELL_W);
    ws.ws_ypixel = (unsigned short)(s.rows * CELL_H);
    s.child_pid = forkpty(&s.pty_fd, nullptr, nullptr, &ws);
    if (s.child_pid < 0) { s.closed = true; return false; }
    if (s.child_pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTSTP, SIG_DFL);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        setenv("LANG", "C.UTF-8", 1);
        // Login shells on some systems print nothing under a bare PTY; an
        // interactive shell gives the user a prompt immediately.
        execl(shell, shell, "-i", (char*)nullptr);
        _exit(127);
    }
    int flags = fcntl(s.pty_fd, F_GETFL, 0);
    fcntl(s.pty_fd, F_SETFL, flags | O_NONBLOCK);
    return true;
}

void write_pty(const char* buf, int len) {
    State& s = st();
    if (s.pty_fd >= 0 && len > 0) {
        int r = (int)::write(s.pty_fd, buf, len);
        (void)r;
    }
}

void process_data(const char* data, int len);

void resize_pty(int cols, int rows) {
    State& s = st();
    if (s.pty_fd < 0) return;
    struct winsize ws = {};
    ws.ws_row = (unsigned short)rows;
    ws.ws_col = (unsigned short)cols;
    ws.ws_xpixel = (unsigned short)(cols * CELL_W);
    ws.ws_ypixel = (unsigned short)(rows * CELL_H);
    ioctl(s.pty_fd, TIOCSWINSZ, &ws);
}

void close_pty() {
    State& s = st();
    if (s.pty_fd >= 0) ::close(s.pty_fd);
    s.pty_fd = -1;
    s.closed = true;
    if (s.child_pid > 0) {
        int status = 0;
        waitpid(s.child_pid, &status, WNOHANG);
        s.child_pid = -1;
    }
}

void read_pty() {
    State& s = st();
    if (s.pty_fd < 0) return;
    char buf[8192];
    for (;;) {
        int n = (int)::read(s.pty_fd, buf, sizeof(buf));
        if (n > 0) process_data(buf, n);
        else if (n == 0) { close_pty(); break; }
        else if (errno != EAGAIN && errno != EINTR) { close_pty(); break; }
        else break;
    }
}

void clamp_cursor() {
    State& s = st();
    if (s.cursor_x < 0) s.cursor_x = 0;
    if (s.cursor_y < 0) s.cursor_y = 0;
    if (s.cursor_x >= s.cols) s.cursor_x = s.cols - 1;
    if (s.cursor_y >= s.rows) s.cursor_y = s.rows - 1;
}

void reset_attributes() {
    State& s = st();
    s.cur_fg = COLOR_FG;
    s.cur_bg = COLOR_BG;
    s.cur_bold = s.cur_underline = s.cur_reverse = s.cur_conceal = false;
}

int scroll_top_row() {
    State& s = st();
    return std::max(0, std::min(s.scroll_top, s.rows - 1));
}

int scroll_bottom_row() {
    State& s = st();
    return s.scroll_bottom > 0 ? std::max(1, std::min(s.scroll_bottom, s.rows)) : s.rows;
}

void scroll_region_up(int top, int bot) {
    State& s = st();
    if (bot - top <= 0) return;
    if (top == 0 && bot == s.rows) {
        s.scrollback.push_back(std::move(s.screen[top]));
        if (s.scrollback.size() > 5000) {
            s.scrollback.pop_front();
            if (s.scroll_offset > 0) s.scroll_offset--;
        }
        if (s.scroll_offset > 0) s.scroll_offset++;
    }
    for (int r = top; r < bot - 1; r++) s.screen[r] = std::move(s.screen[r + 1]);
    s.screen[bot - 1].assign(s.cols, Cell());
    clear_row(s.screen[bot - 1]);
}

void scroll_region_down(int top, int bot) {
    State& s = st();
    if (bot - top <= 0) return;
    for (int r = bot - 1; r > top; r--) s.screen[r] = std::move(s.screen[r - 1]);
    s.screen[top].assign(s.cols, Cell());
    clear_row(s.screen[top]);
}

void new_line() {
    State& s = st();
    s.cursor_x = 0;
    s.cursor_y++;
    int bot = scroll_bottom_row();
    int top = scroll_top_row();
    if (s.cursor_y >= bot) {
        s.cursor_y = bot - 1;
        scroll_region_up(top, bot);
    }
    if (s.scroll_offset > (int)s.scrollback.size())
        s.scroll_offset = (int)s.scrollback.size();
}

void put_char(uint32_t cp) {
    State& s = st();
    int w = char_cells(cp);
    if (w == 0) return;
    if (s.cursor_x >= s.cols || (w == 2 && s.cursor_x + 1 >= s.cols)) new_line();
    if (s.cursor_y >= s.rows) s.cursor_y = s.rows - 1;

    Cell c;
    c.ch = cp;
    c.fg = s.cur_fg; c.bg = s.cur_bg;
    c.bold = s.cur_bold; c.underline = s.cur_underline; c.reverse = s.cur_reverse;
    c.conceal = s.cur_conceal;
    c.wide = (w == 2);
    s.screen[s.cursor_y][s.cursor_x] = c;
    if (w == 2 && s.cursor_x + 1 < s.cols) {
        s.screen[s.cursor_y][s.cursor_x + 1] = Cell();
        s.screen[s.cursor_y][s.cursor_x + 1].wide_tail = true;
        s.screen[s.cursor_y][s.cursor_x + 1].fg = s.cur_fg;
        s.screen[s.cursor_y][s.cursor_x + 1].bg = s.cur_bg;
    }
    s.cursor_x += w;
    if (s.cursor_x >= s.cols) {
        if (s.auto_wrap) new_line();
        else s.cursor_x = s.cols - 1;
    }
}

void dispatch_control(unsigned char b) {
    State& s = st();
    switch (b) {
        case '\r': s.cursor_x = 0; break;
        case '\n': new_line(); break;
        case '\b': if (s.cursor_x > 0) s.cursor_x--; break;
        case '\t': {
            int next = (s.cursor_x + 8) & ~7;
            s.cursor_x = next >= s.cols ? s.cols - 1 : next;
            break;
        }
        case 0x07: break;
        case 0x0b: case 0x0c: new_line(); break;
        default: break;
    }
}

void set_sgr(const std::vector<int>& p) {
    State& s = st();
    for (size_t i = 0; i < p.size(); i++) {
        int n = p[i];
        switch (n) {
            case 0: reset_attributes(); break;
            case 1: s.cur_bold = true; break;
            case 22: s.cur_bold = false; break;
            case 4: s.cur_underline = true; break;
            case 24: s.cur_underline = false; break;
            case 7: s.cur_reverse = true; break;
            case 27: s.cur_reverse = false; break;
            case 8: s.cur_conceal = true; break;
            case 28: s.cur_conceal = false; break;
            case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37:
                s.cur_fg = color256(n - 30); break;
            case 39: s.cur_fg = COLOR_FG; break;
            case 40: case 41: case 42: case 43: case 44: case 45: case 46: case 47:
                s.cur_bg = color256(n - 40); break;
            case 49: s.cur_bg = COLOR_BG; break;
            case 90: case 91: case 92: case 93: case 94: case 95: case 96: case 97:
                s.cur_fg = color256(n - 90 + 8); break;
            case 100: case 101: case 102: case 103: case 104: case 105: case 106: case 107:
                s.cur_bg = color256(n - 100 + 8); break;
            case 38:
                if (i + 2 < p.size() && p[i + 1] == 5) { s.cur_fg = color256(p[i + 2]); i += 2; }
                else if (i + 4 < p.size() && p[i + 1] == 2) {
                    s.cur_fg = rgb((uint8_t)p[i + 2], (uint8_t)p[i + 3], (uint8_t)p[i + 4]); i += 4;
                }
                break;
            case 48:
                if (i + 2 < p.size() && p[i + 1] == 5) { s.cur_bg = color256(p[i + 2]); i += 2; }
                else if (i + 4 < p.size() && p[i + 1] == 2) {
                    s.cur_bg = rgb((uint8_t)p[i + 2], (uint8_t)p[i + 3], (uint8_t)p[i + 4]); i += 4;
                }
                break;
        }
    }
}

void save_cursor() {
    State& s = st();
    s.saved_cursor_x = s.cursor_x;
    s.saved_cursor_y = s.cursor_y;
}

void restore_cursor() {
    State& s = st();
    s.cursor_x = s.saved_cursor_x;
    s.cursor_y = s.saved_cursor_y;
    clamp_cursor();
}

void enter_alt_screen() {
    State& s = st();
    if (s.alt_screen) return;
    s.saved_screen = s.screen;
    save_cursor();
    s.alt_screen = true;
    for (auto& row : s.screen)
        for (auto& cell : row) set_cell_default(cell);
    s.cursor_x = s.cursor_y = 0;
    s.scroll_offset = 0;
    s.scroll_top = 0;
    s.scroll_bottom = s.rows;
}

void leave_alt_screen() {
    State& s = st();
    if (!s.alt_screen) return;
    for (int r = 0; r < s.rows; r++) {
        for (int c = 0; c < s.cols; c++) {
            if (r < (int)s.saved_screen.size() && c < (int)s.saved_screen[r].size())
                s.screen[r][c] = s.saved_screen[r][c];
            else
                set_cell_default(s.screen[r][c]);
        }
    }
    s.saved_screen.clear();
    s.alt_screen = false;
    restore_cursor();
    s.scroll_offset = 0;
    s.scroll_top = 0;
    s.scroll_bottom = s.rows;
}

void execute_csi(const std::string& seq) {
    State& s = st();
    char cmd = seq.back();
    std::string params = seq.substr(0, seq.size() - 1);
    bool priv = !params.empty() && (params[0] == '?' || params[0] == '>' || params[0] == '!');
    if (priv) params.erase(params.begin());

    std::vector<int> p;
    int cur = 0; bool has = false;
    for (char ch : params) {
        if (ch >= '0' && ch <= '9') { cur = cur * 10 + (ch - '0'); has = true; }
        else if (ch == ';' || ch == ':') { p.push_back(has ? cur : 0); cur = 0; has = false; }
    }
    p.push_back(has ? cur : 0);
    auto param = [&](size_t i, int def) -> int { return i < p.size() && p[i] > 0 ? p[i] : def; };
    auto blank = [&]() {
        Cell c;
        c.fg = s.cur_fg; c.bg = s.cur_bg;
        c.bold = s.cur_bold; c.underline = s.cur_underline;
        c.reverse = s.cur_reverse; c.conceal = s.cur_conceal;
        return c;
    };
    auto erase_cells = [&](int row, int from, int to) {
        if (row < 0 || row >= s.rows) return;
        from = std::max(0, from);
        to = std::min(s.cols - 1, to);
        for (int c = from; c <= to; c++) s.screen[row][c] = blank();
    };

    int top = scroll_top_row();
    int bot = scroll_bottom_row();
    switch (cmd) {
        case 'H': case 'f': {
            int row = param(0, 1) - 1;
            if (s.origin_mode) row += top;
            s.cursor_y = row;
            s.cursor_x = param(1, 1) - 1;
            if (s.origin_mode) {
                s.cursor_y = std::max(top, std::min(s.cursor_y, bot - 1));
            }
            break;
        }
        case 'A': s.cursor_y -= param(0, 1); break;
        case 'B': s.cursor_y += param(0, 1); break;
        case 'C': s.cursor_x += param(0, 1); break;
        case 'D': s.cursor_x -= param(0, 1); break;
        case 'E': s.cursor_y += param(0, 1); s.cursor_x = 0; break;
        case 'F': s.cursor_y -= param(0, 1); s.cursor_x = 0; break;
        case 'G': s.cursor_x = param(0, 1) - 1; break;
        case 'd': {
            int row = param(0, 1) - 1;
            if (s.origin_mode) row += top;
            s.cursor_y = row;
            break;
        }
        case 'J': {
            int mode = p.empty() ? 0 : p[0];
            if (mode == 0) {
                erase_cells(s.cursor_y, s.cursor_x, s.cols - 1);
                for (int r = s.cursor_y + 1; r < s.rows; r++) clear_row(s.screen[r]);
            } else if (mode == 1) {
                for (int r = 0; r < s.cursor_y; r++) clear_row(s.screen[r]);
                erase_cells(s.cursor_y, 0, s.cursor_x);
            } else if (mode == 2) {
                for (auto& row : s.screen) clear_row(row);
            } else if (mode == 3) {
                s.scrollback.clear();
                s.scroll_offset = 0;
            }
            break;
        }
        case 'K': {
            int mode = p.empty() ? 0 : p[0];
            if (mode == 0) erase_cells(s.cursor_y, s.cursor_x, s.cols - 1);
            else if (mode == 1) erase_cells(s.cursor_y, 0, s.cursor_x);
            else if (mode == 2) erase_cells(s.cursor_y, 0, s.cols - 1);
            break;
        }
        case '@': {
            int n = std::min(param(0, 1), s.cols);
            auto& row = s.screen[s.cursor_y];
            for (int i = 0; i < n; i++) row.insert(row.begin() + s.cursor_x, blank());
            row.resize(s.cols);
            break;
        }
        case 'P': {
            int n = std::min(param(0, 1), s.cols);
            auto& row = s.screen[s.cursor_y];
            for (int i = 0; i < n && s.cursor_x < (int)row.size(); i++) row.erase(row.begin() + s.cursor_x);
            while ((int)row.size() < s.cols) row.push_back(blank());
            break;
        }
        case 'X': erase_cells(s.cursor_y, s.cursor_x,
                              s.cursor_x + param(0, 1) - 1); break;
        case 'L': {
            int n = std::min(param(0, 1), bot - s.cursor_y);
            if (n <= 0) break;
            for (int i = 0; i < n; i++) {
                for (int r = bot - 1; r > s.cursor_y; r--)
                    s.screen[r] = std::move(s.screen[r - 1]);
                s.screen[s.cursor_y].assign(s.cols, Cell());
                clear_row(s.screen[s.cursor_y]);
            }
            break;
        }
        case 'M': {
            int n = std::min(param(0, 1), bot - s.cursor_y);
            if (n <= 0) break;
            for (int i = 0; i < n; i++) {
                for (int r = s.cursor_y; r < bot - 1; r++)
                    s.screen[r] = std::move(s.screen[r + 1]);
                s.screen[bot - 1].assign(s.cols, Cell());
                clear_row(s.screen[bot - 1]);
            }
            break;
        }
        case 'S': for (int i = 0; i < param(0, 1); i++) scroll_region_up(top, bot); break;
        case 'T': for (int i = 0; i < param(0, 1); i++) scroll_region_down(top, bot); break;
        case 'Z': s.cursor_x -= param(0, 1) * 8; break;
        case 'm': set_sgr(p); break;
        case 'r': {
            int nt = param(0, 1) - 1;
            int nb = param(1, s.rows);
            if (nt >= 0 && nb > nt && nb <= s.rows) {
                s.scroll_top = nt;
                s.scroll_bottom = nb;
                s.cursor_x = 0;
                s.cursor_y = nt;
            }
            break;
        }
        case 's': save_cursor(); break;
        case 'u': restore_cursor(); break;
        case 'h':
        case 'l': {
            bool on = cmd == 'h';
            for (int mode : p) {
                switch (mode) {
                    case 1: s.app_cursor = on; break;
                    case 6: s.origin_mode = on; s.cursor_x = 0;
                            s.cursor_y = on ? top : 0; break;
                    case 7: s.auto_wrap = on; break;
                    case 25: s.cursor_visible = on; break;
                    case 47: case 1047: case 1049:
                        if (on) enter_alt_screen(); else leave_alt_screen();
                        break;
                    case 2004: s.bracketed_paste = on; break;
                    default: break;
                }
            }
            break;
        }
        case 'n':
            if (p.empty() || p[0] == 6) {
                char r[32];
                snprintf(r, sizeof(r), "\x1b[%d;%dR", s.cursor_y + 1, s.cursor_x + 1);
                write_pty(r, (int)std::strlen(r));
            }
            break;
        case 'c':
            write_pty("\x1b[?6c", 5);
            break;
        default: break;
    }
    clamp_cursor();
}

void process_data(const char* data, int len);

void dispatch_byte(unsigned char b) {
    State& s = st();
    switch (s.mode) {
        case State::Mode::Ground:
            if (s.skip_next) { s.skip_next = false; break; }
            if (b == 0x1b) { s.mode = State::Mode::Esc; s.seq.clear(); }
            else if (b < 32 || b == 127) dispatch_control(b);
            else put_char(b);
            break;
        case State::Mode::Esc:
            if (b == '[') { s.mode = State::Mode::Csi; s.seq.clear(); }
            else if (b == ']') { s.mode = State::Mode::Osc; s.seq.clear(); }
            else if (b == 'c') {
                reset_attributes();
                for (auto& row : s.screen)
                    for (auto& cell : row) set_cell_default(cell);
                s.scrollback.clear();
                s.scroll_offset = 0;
                s.cursor_x = s.cursor_y = 0;
                s.cursor_visible = true;
                s.auto_wrap = true;
                s.app_cursor = false;
                s.origin_mode = false;
                s.scroll_top = 0;
                s.scroll_bottom = s.rows;
                s.alt_screen = false;
                s.saved_screen.clear();
                s.skip_next = false;
                s.bracketed_paste = false;
                s.mode = State::Mode::Ground;
            } else if (b == '7') { save_cursor(); s.mode = State::Mode::Ground; }
            else if (b == '8') { restore_cursor(); s.mode = State::Mode::Ground; }
            else if (b == 'D') {
                int bot = scroll_bottom_row(), top = scroll_top_row();
                if (s.cursor_y == bot - 1) scroll_region_up(top, bot);
                else if (s.cursor_y + 1 < s.rows) s.cursor_y++;
                s.mode = State::Mode::Ground;
            } else if (b == 'M') {
                int top = scroll_top_row(), bot = scroll_bottom_row();
                if (s.cursor_y == top) scroll_region_down(top, bot);
                else if (s.cursor_y > 0) s.cursor_y--;
                s.mode = State::Mode::Ground;
            } else if (b == 'E') {
                s.cursor_x = 0;
                int bot = scroll_bottom_row(), top = scroll_top_row();
                if (s.cursor_y == bot - 1) scroll_region_up(top, bot);
                else if (s.cursor_y + 1 < s.rows) s.cursor_y++;
                s.mode = State::Mode::Ground;
            } else if (b == '(' || b == ')' || b == '*' || b == '+' ||
                       b == '#' || b == '%') {
                s.skip_next = true;
                s.mode = State::Mode::Ground;
            } else if (b == 0x1b) {
                s.seq.clear();
            } else {
                s.mode = State::Mode::Ground;
            }
            break;
        case State::Mode::Csi:
            if (b >= 0x40 && b <= 0x7e) {
                s.seq.push_back((char)b);
                execute_csi(s.seq);
                s.mode = State::Mode::Ground;
            } else if (b == 0x1b) { s.mode = State::Mode::Esc; s.seq.clear(); }
            else if (b >= 0x20 && b <= 0x3f) s.seq.push_back((char)b);
            else s.mode = State::Mode::Ground;
            break;
        case State::Mode::Osc:
            if (b == 0x07 || b == 0x1b) {
                if (s.seq.size() > 2 && s.seq[0] == '0' && s.seq[1] == ';')
                    s.title = s.seq.substr(2);
                s.mode = (b == 0x1b) ? State::Mode::Esc : State::Mode::Ground;
                s.seq.clear();
            } else if (b == '\r' || b == '\n') {
                s.mode = State::Mode::Ground;
            } else {
                s.seq.push_back((char)b);
            }
            break;
    }
}

void feed_codepoint(uint32_t cp) {
    if (cp < 32) dispatch_control((unsigned char)cp);
    else put_char(cp);
}

void process_data(const char* data, int len) {
    State& s = st();
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        if (s.utf8_need == 0) {
            if (c < 0x80) dispatch_byte(c);
            else if ((c & 0xe0) == 0xc0) { s.utf8_need = 2; s.utf8_stage = 1; s.utf8_buf[0] = c; }
            else if ((c & 0xf0) == 0xe0) { s.utf8_need = 3; s.utf8_stage = 1; s.utf8_buf[0] = c; }
            else if ((c & 0xf8) == 0xf0) { s.utf8_need = 4; s.utf8_stage = 1; s.utf8_buf[0] = c; }
            else dispatch_byte(c);
        } else {
            if ((c & 0xc0) != 0x80) { s.utf8_need = 0; dispatch_byte(c); continue; }
            s.utf8_buf[s.utf8_stage++] = c;
            if (s.utf8_stage == s.utf8_need) {
                uint32_t cp = 0;
                if (s.utf8_need == 2)
                    cp = ((s.utf8_buf[0] & 0x1f) << 6) | (s.utf8_buf[1] & 0x3f);
                else if (s.utf8_need == 3)
                    cp = ((s.utf8_buf[0] & 0x0f) << 12) | ((s.utf8_buf[1] & 0x3f) << 6) | (s.utf8_buf[2] & 0x3f);
                else
                    cp = ((s.utf8_buf[0] & 0x07) << 18) | ((s.utf8_buf[1] & 0x3f) << 12) |
                         ((s.utf8_buf[2] & 0x3f) << 6) | (s.utf8_buf[3] & 0x3f);
                feed_codepoint(cp);
                s.utf8_need = 0;
                s.utf8_stage = 0;
            }
        }
    }
}

void cp_to_utf8(uint32_t cp, char out[5]);

void send_key(int key, int mods) {
    State& s = st();
    const bool shift = (mods & 1) != 0;
    const bool ctrl = (mods & 2) != 0;
    const bool alt = (mods & 4) != 0;
    const int xmod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    auto send = [&](const char* data, int n) { if (data && n > 0) write_pty(data, n); };
    auto send_byte = [&](uint8_t b) {
        char ch = (char)b;
        send(&ch, 1);
    };
    auto send_ascii = [&](uint32_t cp) {
        char u8[5];
        cp_to_utf8(cp, u8);
        send(u8, (int)std::strlen(u8));
    };
    auto send_csi = [&](char final, int n, char prefix) {
        char out[24];
        if (xmod <= 1) {
            if (prefix) snprintf(out, sizeof(out), "\x1b%c%c", prefix, final);
            else snprintf(out, sizeof(out), "\x1b[%c", final);
        } else {
            snprintf(out, sizeof(out), "\x1b[1;%d%c", xmod, final);
        }
        send(out, (int)std::strlen(out));
        (void)n;
    };
    auto send_tilde = [&](int code) {
        char out[24];
        snprintf(out, sizeof(out), "\x1b[%d;%d~", code, xmod);
        if (xmod <= 1) snprintf(out, sizeof(out), "\x1b[%d~", code);
        send(out, (int)std::strlen(out));
    };

    switch (key) {
        case KEY_UP:    send_csi('A', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_DOWN:  send_csi('B', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_RIGHT: send_csi('C', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_LEFT:  send_csi('D', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_HOME:  send_csi('H', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_END:   send_csi('F', 0, s.app_cursor ? 'O' : 0); return;
        case KEY_INSERT: send_tilde(2); return;
        case KEY_DELETE: send_tilde(3); return;
        case KEY_PAGE_UP: send_tilde(5); return;
        case KEY_PAGE_DOWN: send_tilde(6); return;
        case KEY_F1: send_csi('P', 0, 'O'); return;
        case KEY_F2: send_csi('Q', 0, 'O'); return;
        case KEY_F3: send_csi('R', 0, 'O'); return;
        case KEY_F4: send_csi('S', 0, 'O'); return;
        case KEY_F5: send_tilde(15); return;
        case KEY_F6: send_tilde(17); return;
        case KEY_F7: send_tilde(18); return;
        case KEY_F8: send_tilde(19); return;
        case KEY_F9: send_tilde(20); return;
        case KEY_F10: send_tilde(21); return;
        case KEY_F11: send_tilde(23); return;
        case KEY_F12: send_tilde(24); return;
        case KEY_BACKSPACE:
            if (ctrl) send("\x08", 1);
            else if (alt) send("\x1b\x7f", 2);
            else send("\x7f", 1);
            return;
        case KEY_ENTER:
            if (alt) send("\x1b\r", 2);
            else send("\r", 1);
            return;
        case KEY_TAB:
            if (shift) send("\x1b[Z", 3);
            else if (alt) send("\x1b\t", 2);
            else send("\t", 1);
            return;
        case KEY_ESC:
            if (alt) send("\x1b\x1b", 2);
            else send("\x1b", 1);
            return;
        default: break;
    }

    uint32_t cp = (uint32_t)key;
    if (cp >= 0x01000000 && cp <= 0x0110FFFF) cp &= 0xffffff;
    if (cp < 32 || cp > 0x10ffff) return;
    if (shift) {
        if (cp >= 'a' && cp <= 'z') cp -= 32;
        else {
            static const char shifted[] = ")!@#$%^&*(";
            if (cp >= '0' && cp <= '9') cp = (uint32_t)shifted[cp - '0'];
        }
    }
    if (ctrl) {
        uint32_t c = cp;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '2' || c == '@' || c == ' ') c = 0;
        else if (c >= '3' && c <= '7') c = 27 + (c - '3');
        else if (c == '8' || c == '?') c = 0x7f;
        else if ((c >= '@' && c <= '_') || c == '/') c &= 0x1f;
        if (c < 32 || c == 0x7f) {
            if (alt) send("\x1b", 1);
            send_byte((uint8_t)c);
            return;
        }
    }
    if (alt) send("\x1b", 1);
    send_ascii(cp);
}

void cp_to_utf8(uint32_t cp, char out[5]) {
    if (cp < 0x80) { out[0] = (char)cp; out[1] = 0; }
    else if (cp < 0x800) {
        out[0] = (char)(0xc0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3f));
        out[2] = 0;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xe0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f));
        out[3] = 0;
    } else {
        out[0] = (char)(0xf0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[3] = (char)(0x80 | (cp & 0x3f));
        out[4] = 0;
    }
}

}  // namespace

void terminal_draw(Pixmap& c) {
    State& s = st();

    int new_cols = visible_cols(c.width);
    int new_rows = visible_rows(c.height);
    if (new_cols != s.cols || new_rows != s.rows) {
        resize_screen(new_cols, new_rows);
        if (s.pty_fd >= 0) resize_pty(s.cols, s.rows);
    }
    if (s.pty_fd < 0 && !s.closed) {
        spawn_shell();
        if (s.pty_fd >= 0) resize_pty(s.cols, s.rows);
    }

    read_pty();

    c.clear(COLOR_BG);
    const Font* font = xapp_font();
    int font_h = font->height(TERM_FONT_SIZE);
    int text_dy = (CELL_H - font_h) / 2;
    int visible = visible_rows(c.height);

    int sb_rows = (int)s.scrollback.size();
    if (s.scroll_offset > sb_rows) s.scroll_offset = sb_rows;
    int top_index = sb_rows - s.scroll_offset;
    bool showing_scrollback = s.scroll_offset > 0;

    for (int row = 0; row < visible; row++) {
        int logical = top_index + row;
        const std::vector<Cell>* line_ptr = nullptr;
        if (logical >= 0 && logical < sb_rows)
            line_ptr = &s.scrollback[logical];
        else if (logical >= sb_rows && logical < sb_rows + s.rows)
            line_ptr = &s.screen[logical - sb_rows];
        if (!line_ptr) continue;

        const auto& line = *line_ptr;
        int y = PAD_TOP + row * CELL_H;
        int x = PAD_LEFT;
        for (size_t col = 0; col < line.size() && x + CELL_W <= c.width; col++) {
            const Cell& cell = line[col];
            if (cell.wide_tail) { x += CELL_W; continue; }

            uint32_t fg = cell.reverse ? cell.bg : (cell.bold ? lighten(cell.fg) : cell.fg);
            uint32_t bg = cell.reverse ? cell.fg : cell.bg;
            int cw = cell.wide ? CELL_W * 2 : CELL_W;

            for (int dy = 0; dy < CELL_H; dy++)
                for (int dx = 0; dx < cw; dx++)
                    c.set_pixel(x + dx, y + dy, bg);
            if (cell.underline)
                hline(c, x, x + cw - 1, y + CELL_H - 2, fg);
            if (!cell.conceal && cell.ch != ' ' && cell.ch != 0) {
                char u8[5];
                cp_to_utf8(cell.ch, u8);
                int cx = x + (cell.wide ? 1 : 0);
                const Font* cell_font = font;
                if (cell.wide) {
                    if (const Font* cjk = terminal_cjk_font()) cell_font = cjk;
                }
                cell_font->render_text(c, cx, y + text_dy, u8, fg, TERM_FONT_SIZE);
            }
            x += cw;
        }
    }

    // Cursor: XJ380 busyterm uses an underline at the bottom of the cell.
    if (s.cursor_visible && !showing_scrollback &&
        s.cursor_y >= 0 && s.cursor_y < s.rows &&
        s.cursor_x >= 0 && s.cursor_x < s.cols) {
        int cx = PAD_LEFT + s.cursor_x * CELL_W;
        int cy = PAD_TOP + s.cursor_y * CELL_H;
        int cw = (s.cursor_x + 1 < s.cols && s.screen[s.cursor_y][s.cursor_x].wide)
                     ? CELL_W * 2 : CELL_W;
        const Cell& cursor_cell = s.screen[s.cursor_y][s.cursor_x];
        uint32_t fg = cursor_cell.reverse ? cursor_cell.bg : cursor_cell.fg;
        if (fg == COLOR_BG) fg = COLOR_FG;
        hline(c, cx, cx + cw - 1, cy + CELL_H - 2, fg);
    }

    if (sb_rows > 0) {
        int track_x = std::max(PAD_LEFT, c.width - PAD_RIGHT + 2);
        if (track_x + SCROLLBAR_W > c.width) track_x = c.width - SCROLLBAR_W;
        int track_y = PAD_TOP;
        int track_h = visible * CELL_H;
        int thumb_h = std::max(16, track_h * s.rows / (s.rows + sb_rows));
        int span = track_h - thumb_h;
        int thumb_y = track_y + (s.scroll_offset >= sb_rows
                                     ? 0
                                     : span * (sb_rows - s.scroll_offset) / sb_rows);
        for (int dy = 0; dy < track_h; dy++)
            for (int dx = 0; dx < SCROLLBAR_W; dx++)
                c.set_pixel(track_x + dx, track_y + dy, COLOR_SCROLL_TRACK);
        for (int dy = 0; dy < thumb_h; dy++)
            for (int dx = 0; dx < SCROLLBAR_W; dx++)
                c.set_pixel(track_x + dx, thumb_y + dy, COLOR_SCROLL_THUMB);
    }

    if (showing_scrollback) {
        char buf[64];
        snprintf(buf, sizeof(buf), "\xe2\x86\x91 %d/%d", s.scroll_offset, sb_rows);
        font->render_text(c, PAD_LEFT, c.height - PAD_BOTTOM, buf,
                          COLOR_MUTED, TERM_FONT_SIZE);
    } else if (s.closed && s.pty_fd < 0) {
        const char* msg = "shell exited";
        int tw = font->measure(msg, TERM_FONT_SIZE);
        font->render_text(c, (c.width - tw) / 2, (c.height - font_h) / 2,
                          msg, COLOR_MUTED, TERM_FONT_SIZE);
    }
}

void terminal_key(int key, int mods) {
    State& s = st();
    if (mods & 1) {
        int page = std::max(1, s.rows - 2);
        if (key == KEY_PAGE_UP) {
            s.scroll_offset = std::min((int)s.scrollback.size(),
                                       s.scroll_offset + page);
            return;
        }
        if (key == KEY_PAGE_DOWN) {
            s.scroll_offset = std::max(0, s.scroll_offset - page);
            return;
        }
        if (key == KEY_HOME) { s.scroll_offset = (int)s.scrollback.size(); return; }
        if (key == KEY_END) { s.scroll_offset = 0; return; }
    }
    if (s.scroll_offset > 0) s.scroll_offset = 0;
    if (!s.closed) send_key(key, mods);
}

void terminal_click(int x, int y, int button) {
    (void)x;
    (void)y;
    State& s = st();
    if (button == 3) {
        s.scroll_offset = std::min((int)s.scrollback.size(), s.scroll_offset + 3);
    } else if (button == 4) {
        s.scroll_offset = std::max(0, s.scroll_offset - 3);
    } else if (button == 0) {
        s.scroll_offset = 0;
    }
}

}  // namespace xjapp
