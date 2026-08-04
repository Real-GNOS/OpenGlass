// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// 终端 — a real PTY terminal emulator for XJGUI.
//
// Inspired by SpaceTerminal (user-provided reference), but rendered directly
// into an XJGUI Pixmap so it can be hosted by xdesktopcore or run standalone.

#include "../common/xjgui_app.h"
#include "../common/paint.h"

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

const int CELL_W = 9;
const int CELL_H = 18;
const int PAD_X = 4;
const int PAD_Y = 2;
const int DEFAULT_W = 960;  // registry override below
const int DEFAULT_H = 540;

inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) { return pack_rgba(r, g, b, 255); }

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
        for (int i = 0; i < 16; i++) {
            pal[i] = rgb(base[i][0], base[i][1], base[i][2]);
            pal[i + 8] = rgb(base[i][0], base[i][1], base[i][2]);
        }
        static const uint8_t lv[6] = {0,95,135,175,215,255};
        for (int i = 0; i < 216; i++)
            pal[16 + i] = rgb(lv[(i/36)%6], lv[(i/6)%6], lv[i%6]);
        for (int i = 0; i < 24; i++) {
            uint8_t v = 8 + i * 10;
            pal[232 + i] = rgb(v, v, v);
        }
        ready = true;
    }
    if (n < 0 || n >= 256) return rgb(204, 204, 204);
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
    if ((cp >= 0x1100 && cp <= 0x115f) ||
        (cp >= 0x2e80 && cp <= 0x303e) ||
        (cp >= 0x3040 && cp <= 0x33bf) ||
        (cp >= 0x3400 && cp <= 0x4dbf) ||
        (cp >= 0x4e00 && cp <= 0xa4cf) ||
        (cp >= 0xac00 && cp <= 0xd7af) ||
        (cp >= 0xf900 && cp <= 0xfaff) ||
        (cp >= 0xfe30 && cp <= 0xfe4f) ||
        (cp >= 0xff01 && cp <= 0xff60) ||
        (cp >= 0xffe0 && cp <= 0xffe6) ||
        (cp >= 0x20000 && cp <= 0x2fa1f) ||
        (cp >= 0x30000 && cp <= 0x323af))
        return 2;
    return 1;
}

struct Cell {
    uint32_t ch = ' ';
    uint32_t fg = 0;
    uint32_t bg = 0;
    bool bold = false;
    bool underline = false;
    bool reverse = false;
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

    uint32_t cur_fg = rgb(0, 0, 0);
    uint32_t cur_bg = rgb(255, 255, 255);
    bool cur_bold = false, cur_underline = false, cur_reverse = false;

    int scroll_top = 0, scroll_bottom = 0;

    enum class Mode { Ground, Esc, Csi, Osc } mode = Mode::Ground;
    std::string seq;
    bool bracketed_paste = false;

    int pty_fd = -1;
    pid_t child_pid = -1;
    bool closed = false;
    std::string title = "终端";

    int utf8_stage = 0;
    int utf8_need = 0;
    unsigned char utf8_buf[4];
};

State& st() { static State s; return s; }

int visible_cols(int w) { return (w - PAD_X * 2) / CELL_W; }
int visible_rows(int h) { return (h - PAD_Y * 2) / CELL_H; }

void clear_row(std::vector<Cell>& row) {
    State& s = st();
    for (auto& c : row) {
        c.ch = ' ';
        c.fg = s.cur_fg;
        c.bg = s.cur_bg;
        c.bold = s.cur_bold;
        c.underline = s.cur_underline;
        c.reverse = s.cur_reverse;
        c.wide = c.wide_tail = false;
    }
}

void resize_screen(int cols, int rows) {
    State& s = st();
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    if (s.cols == cols && s.rows == rows) return;
    s.screen.resize(rows);
    for (int r = 0; r < rows; r++) {
        int old = (int)s.screen[r].size();
        s.screen[r].resize(cols);
        for (int c = old; c < cols; c++) s.screen[r][c] = Cell();
        clear_row(s.screen[r]);
    }
    s.cols = cols; s.rows = rows;
    if (s.cursor_x >= cols) s.cursor_x = cols - 1;
    if (s.cursor_y >= rows) s.cursor_y = rows - 1;
    if (s.scroll_bottom == 0 || s.scroll_bottom > rows) s.scroll_bottom = rows;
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
    s.child_pid = forkpty(&s.pty_fd, nullptr, nullptr, &ws);
    if (s.child_pid < 0) { s.closed = true; return false; }
    if (s.child_pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTSTP, SIG_DFL);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        setenv("LANG", "C.UTF-8", 1);
        execl(shell, shell, "-l", (char*)nullptr);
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
    ioctl(s.pty_fd, TIOCSWINSZ, &ws);
}

void read_pty() {
    State& s = st();
    if (s.pty_fd < 0) return;
    char buf[8192];
    for (;;) {
        int n = (int)::read(s.pty_fd, buf, sizeof(buf));
        if (n > 0) process_data(buf, n);
        else if (n == 0) { s.closed = true; break; }
        else if (errno != EAGAIN && errno != EINTR) { s.closed = true; break; }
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
    s.cur_fg = rgb(0, 0, 0);
    s.cur_bg = rgb(255, 255, 255);
    s.cur_bold = s.cur_underline = s.cur_reverse = false;
}

void new_line() {
    State& s = st();
    s.cursor_x = 0;
    s.cursor_y++;
    int bot = s.scroll_bottom > 0 ? s.scroll_bottom : s.rows;
    if (s.cursor_y >= bot) {
        s.cursor_y = bot - 1;
        int top = s.scroll_top > 0 ? s.scroll_top - 1 : 0;
        if (bot - top > 1) {
            s.scrollback.push_back(std::move(s.screen[top]));
            if (s.scrollback.size() > 2000) s.scrollback.pop_front();
            for (int r = top; r < bot - 1; r++) s.screen[r] = std::move(s.screen[r + 1]);
            s.screen[bot - 1].assign(s.cols, Cell());
            clear_row(s.screen[bot - 1]);
        }
    }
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
    c.wide = (w == 2);
    s.screen[s.cursor_y][s.cursor_x] = c;
    if (w == 2 && s.cursor_x + 1 < s.cols) {
        s.screen[s.cursor_y][s.cursor_x + 1] = Cell();
        s.screen[s.cursor_y][s.cursor_x + 1].wide_tail = true;
        s.screen[s.cursor_y][s.cursor_x + 1].fg = s.cur_fg;
        s.screen[s.cursor_y][s.cursor_x + 1].bg = s.cur_bg;
    }
    s.cursor_x += w;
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
            case 30: case 31: case 32: case 33: case 34: case 35: case 36: case 37:
                s.cur_fg = color256(n - 30); break;
            case 39: s.cur_fg = rgb(0, 0, 0); break;
            case 40: case 41: case 42: case 43: case 44: case 45: case 46: case 47:
                s.cur_bg = color256(n - 40); break;
            case 49: s.cur_bg = rgb(255, 255, 255); break;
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

void execute_csi(const std::string& seq) {
    State& s = st();
    char cmd = seq.back();
    std::string params = seq.substr(0, seq.size() - 1);
    std::vector<int> p;
    int cur = 0; bool has = false;
    for (char ch : params) {
        if (ch >= '0' && ch <= '9') { cur = cur * 10 + (ch - '0'); has = true; }
        else if (ch == ';' || ch == ':') { p.push_back(has ? cur : 0); cur = 0; has = false; }
    }
    p.push_back(has ? cur : 0);
    auto param = [&](size_t i, int def) -> int { return i < p.size() && p[i] > 0 ? p[i] : def; };

    switch (cmd) {
        case 'H': case 'f': s.cursor_y = param(0, 1) - 1; s.cursor_x = param(1, 1) - 1; break;
        case 'A': s.cursor_y -= param(0, 1); break;
        case 'B': s.cursor_y += param(0, 1); break;
        case 'C': s.cursor_x += param(0, 1); break;
        case 'D': s.cursor_x -= param(0, 1); break;
        case 'E': s.cursor_y += param(0, 1); s.cursor_x = 0; break;
        case 'F': s.cursor_y -= param(0, 1); s.cursor_x = 0; break;
        case 'G': s.cursor_x = param(0, 1) - 1; break;
        case 'd': s.cursor_y = param(0, 1) - 1; break;
        case 'J': {
            int mode = param(0, 0);
            int start = 0, end = s.rows - 1;
            if (mode == 0) { start = s.cursor_y; }
            else if (mode == 1) { end = s.cursor_y; }
            for (int r = start; r <= end; r++) clear_row(s.screen[r]);
            if (mode == 2) { s.cursor_x = 0; s.cursor_y = 0; }
            break;
        }
        case 'K': {
            int mode = param(0, 0), start = 0, end = s.cols - 1;
            if (mode == 0) start = s.cursor_x;
            else if (mode == 1) end = s.cursor_x;
            if (s.cursor_y < s.rows)
                for (int c = start; c <= end; c++) s.screen[s.cursor_y][c] = Cell();
            break;
        }
        case 'L': {
            int n = param(0, 1), bot = s.scroll_bottom > 0 ? s.scroll_bottom : s.rows;
            for (int i = 0; i < n && s.cursor_y + i < bot; i++) {
                s.screen.insert(s.screen.begin() + s.cursor_y, std::vector<Cell>(s.cols));
                clear_row(s.screen[s.cursor_y]);
                if ((int)s.screen.size() > s.rows) s.screen.erase(s.screen.begin() + bot);
            }
            break;
        }
        case 'M': {
            int n = param(0, 1), bot = s.scroll_bottom > 0 ? s.scroll_bottom : s.rows;
            for (int i = 0; i < n && s.cursor_y < bot; i++) {
                s.screen.erase(s.screen.begin() + s.cursor_y);
                s.screen.insert(s.screen.begin() + bot - 1, std::vector<Cell>(s.cols));
                clear_row(s.screen[bot - 1]);
            }
            break;
        }
        case 'm': set_sgr(p); break;
        case 'r': s.scroll_top = param(0, 1); s.scroll_bottom = param(1, s.rows); break;
        case 'h':
            if (params == "?2004") s.bracketed_paste = true;
            break;
        case 'l':
            if (params == "?2004") s.bracketed_paste = false;
            break;
        case 'n':
            if (param(0, 0) == 6) {
                char r[32];
                snprintf(r, sizeof(r), "\x1b[%d;%dR", s.cursor_y + 1, s.cursor_x + 1);
                write_pty(r, (int)std::strlen(r));
            }
            break;
    }
    clamp_cursor();
}

void process_data(const char* data, int len);

void dispatch_byte(unsigned char b) {
    State& s = st();
    switch (s.mode) {
        case State::Mode::Ground:
            if (b == 0x1b) { s.mode = State::Mode::Esc; s.seq.clear(); }
            else if (b < 32 || b == 127) dispatch_control(b);
            else put_char(b);
            break;
        case State::Mode::Esc:
            if (b == '[') { s.mode = State::Mode::Csi; s.seq.clear(); }
            else if (b == ']') { s.mode = State::Mode::Osc; s.seq.clear(); }
            else if (b == 'c') {
                reset_attributes();
                for (auto& row : s.screen) clear_row(row);
                s.cursor_x = s.cursor_y = 0;
                s.mode = State::Mode::Ground;
            } else if (b == 0x1b) { s.seq.clear(); }
            else { s.mode = State::Mode::Ground; }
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
                s.mode = State::Mode::Ground;
            } else if (b == '\r' || b == '\n') { s.mode = State::Mode::Ground; }
            else s.seq.push_back((char)b);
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

void send_key(int key, int mods) {
    (void)mods;
    char buf[16];
    const char* out = nullptr;
    int len = 0;
    switch (key) {
        case KEY_UP:    out = "\x1b[A"; len = 3; break;
        case KEY_DOWN:  out = "\x1b[B"; len = 3; break;
        case KEY_RIGHT: out = "\x1b[C"; len = 3; break;
        case KEY_LEFT:  out = "\x1b[D"; len = 3; break;
        case KEY_HOME:  out = "\x1b[H"; len = 3; break;
        case KEY_END:   out = "\x1b[F"; len = 3; break;
        case KEY_INSERT: out = "\x1b[2~"; len = 4; break;
        case KEY_DELETE: out = "\x1b[3~"; len = 4; break;
        case KEY_PAGE_UP: out = "\x1b[5~"; len = 4; break;
        case KEY_PAGE_DOWN: out = "\x1b[6~"; len = 4; break;
        case KEY_BACKSPACE: out = "\x7f"; len = 1; break;
        case KEY_ENTER: out = "\r"; len = 1; break;
        case KEY_TAB: out = "\t"; len = 1; break;
        case KEY_ESC: out = "\x1b"; len = 1; break;
        default:
            if (key >= 32 && key < 127) {
                buf[0] = (char)key;
                len = 1;
                out = buf;
            }
            break;
    }
    if (out) write_pty(out, len);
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

    if (s.pty_fd < 0 && !s.closed) {
        resize_screen(visible_cols(c.width), visible_rows(c.height));
        spawn_shell();
    }

    int new_cols = visible_cols(c.width);
    int new_rows = visible_rows(c.height);
    if (new_cols != s.cols || new_rows != s.rows) {
        resize_pty(new_cols, new_rows);
        resize_screen(new_cols, new_rows);
    }

    read_pty();

    // Background
    c.clear(rgb(255, 255, 255));

    int sb_rows = (int)s.scrollback.size();
    bool showing_scrollback = s.scroll_offset > 0 && sb_rows > 0;
    const Font* font = xapp_font();
    int font_h = font->height(15);
    int baseline = PAD_Y + (CELL_H - font_h) / 2 + font_h * 3 / 4;

    int visible = c.height / CELL_H + 1;
    for (int row = 0; row < visible; row++) {
        int logical = (showing_scrollback ? sb_rows - s.scroll_offset : 0) + row;
        const std::vector<Cell>* line_ptr = nullptr;
        if (showing_scrollback && logical >= 0 && logical < sb_rows)
            line_ptr = &s.scrollback[logical];
        else if (!showing_scrollback && row >= 0 && row < s.rows)
            line_ptr = &s.screen[row];
        if (!line_ptr) continue;

        const auto& line = *line_ptr;
        int y = PAD_Y + row * CELL_H;
        int x = PAD_X;
        for (size_t col = 0; col < line.size() && x + CELL_W <= c.width; col++) {
            const Cell& cell = line[col];
            if (cell.wide_tail) { x += CELL_W; continue; }

            uint32_t fg = cell.reverse ? cell.bg : (cell.bold ? lighten(cell.fg) : cell.fg);
            uint32_t bg = cell.reverse ? cell.fg : cell.bg;
            int cw = cell.wide ? CELL_W * 2 : CELL_W;

            if (bg & 0xff000000) {
                for (int dy = 0; dy < CELL_H; dy++)
                    for (int dx = 0; dx < cw; dx++)
                        c.set_pixel(x + dx, y + dy, bg);
            }
            if (cell.underline) {
                hline(c, x, x + cw - 1, y + CELL_H - 2, fg);
            }
            if (cell.ch != ' ' && cell.ch != 0) {
                char u8[5];
                cp_to_utf8(cell.ch, u8);
                int cx = x + (cell.wide ? CELL_W / 2 : 0);
                font->render_text(c, cx, y + baseline - font_h / 2, u8, fg, 15);
            }
            x += cw;
        }
    }

    // Cursor
    if (s.cursor_visible && !showing_scrollback && s.cursor_y < s.rows && s.cursor_x < s.cols) {
        int cx = PAD_X + s.cursor_x * CELL_W;
        int cy = PAD_Y + s.cursor_y * CELL_H;
        int cw = (s.cursor_x + 1 < s.cols && s.screen[s.cursor_y][s.cursor_x].wide) ? CELL_W * 2 : CELL_W;
        for (int dy = 0; dy < CELL_H; dy++)
            for (int dx = 0; dx < cw; dx++)
                c.set_pixel(cx + dx, cy + dy, pack_rgba(0, 0, 0, 128));
    }

    if (showing_scrollback) {
        char buf[64];
        snprintf(buf, sizeof(buf), "scroll: %d", s.scroll_offset);
        font->render_text(c, c.width - 100, c.height - 20, buf, rgb(128, 128, 128), 12);
    }
}

void terminal_key(int key, int mods) {
    State& s = st();
    if (key == KEY_PAGE_UP && (mods & 1)) {
        s.scroll_offset++;
        if (s.scroll_offset > (int)s.scrollback.size()) s.scroll_offset = (int)s.scrollback.size();
        return;
    }
    if (key == KEY_PAGE_DOWN && (mods & 1)) {
        if (s.scroll_offset > 0) s.scroll_offset--;
        return;
    }
    if (s.scroll_offset > 0) s.scroll_offset = 0;
    send_key(key, mods);
}

}  // namespace xjapp
