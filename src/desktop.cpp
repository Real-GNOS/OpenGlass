// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// XJ380 desktop environment / window manager.
//
// Faithful to the OS sources:
//   * window sheet, chrome and buttons  -> graphics/window/windowm.cpp
//                                          (see src/theme.cpp)
//   * wallpaper + desktop icon grid     -> user/desktop/desktop.cpp
//   * top shortcut bar + bottom dock    -> user/dock/dock.cpp
//   * start menu ("全局搜索")           -> user/launcher/launcher.rs
//
// Everything inside a window's content rectangle belongs to the application.
// The shell decides only the window position and paints the frame around it.

#include "xjgui/desktop.h"
#include "xjgui/image.h"
#include "xjgui/resource.h"
#include "xjgui/draw.h"
#include "xjgui/colors.h"
#include "xjgui/theme.h"
#include "xjgui/apps.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace xjgui {

namespace {

// Dock focus indicators (graphics/desktop.cpp): a 16x4 pill for the focused
// window, a 4x4 dot for the others.
const char kInFocusBall[4][17] = {
    ".##############.",
    "################",
    "################",
    ".##############.",
};
const char kOutFocusBall[4][5] = {
    ".##.",
    "####",
    "####",
    ".##.",
};

// user/dock/dock.cpp: DOCK_GLASS 0xffffff7d.
inline uint32_t dock_glass() { return kcolor(0xffffff7d); }

// user/launcher/launcher.rs palette, with the surfaces turned to glass so the
// start menu reads as translucent like the dock does. The kernel launcher is
// opaque; the port deliberately is not.
inline uint32_t LM_BG() { return kcolor(0xf7f9fcc8); }
inline uint32_t LM_PANEL() { return kcolor(0xffffff8c); }
inline uint32_t LM_ACCENT() { return kcolor(0x2878f0ff); }
inline uint32_t LM_ROW_HOVER() { return kcolor(0xe8f1ffd2); }
inline uint32_t LM_TEXT() { return kcolor(0x152235ff); }
inline uint32_t LM_MUTED() { return kcolor(0x607085ff); }
inline uint32_t LM_LINE() { return kcolor(0xd8e0ebff); }
inline uint32_t LM_ERROR() { return kcolor(0xc0342bff); }

// launcher.rs draws its row icons with FontAwesome glyphs. XJ380 has no FA
// artwork in the shipped icon set, so command rows get a drawn power symbol.
void draw_power_glyph(Pixmap& dst, int x, int y, int size, uint32_t color) {
    int r = size / 2 - 1;
    int cx = x + size / 2, cy = y + size / 2 + 1;
    for (int a = 0; a < 360; a += 4) {
        if (a > 250 && a < 290) continue;  // gap at the top for the stem
        double rad = a * 3.14159265358979 / 180.0;
        int px = cx + (int)(r * std::sin(rad));
        int py = cy - (int)(r * std::cos(rad));
        dst.set_pixel(px, py, color);
        dst.set_pixel(px + 1, py, color);
    }
    for (int i = 0; i < r + 1; ++i) {
        dst.set_pixel(cx, cy - r - 1 + i, color);
        dst.set_pixel(cx + 1, cy - r - 1 + i, color);
    }
}

bool ascii_contains(const char* hay, const std::string& needle) {
    if (needle.empty()) return true;
    if (!hay) return false;
    std::string h;
    for (const char* p = hay; *p; ++p) h.push_back((char)std::tolower((unsigned char)*p));
    return h.find(needle) != std::string::npos;
}

}  // namespace

// --------------------------------------------------------------------------
// Start-menu entries — the static table of user/launcher/launcher.rs, verbatim
// (titles, subtitles and search keywords included).
// --------------------------------------------------------------------------
const Desktop::MenuItem* Desktop::menu_entries(int* count) {
    // Every row here is a bundled application, so the icon column names the
    // framework's own resources/icons artwork.
    static const MenuItem kEntries[] = {
        {"文件资源管理器", "/apps/system/fmanager.elf", "应用", "folder",
         "file fmanager explorer wenjian ziyuan guanli qi", XAPP_FILE},
        {"终端", "/apps/system/shell.elf", "应用", "terminal",
         "terminal shell zhongduan mingling", XAPP_TERMINAL},
        {"系统设置", "打开设置主页", "设置", "settings",
         "settings control system shezhi xitong ctrlmenu", XAPP_SETTINGS},
        {"外观与主题", "卓面、主题和显示", "设置", "settings",
         "theme display graphics waiguan zhuti zhuomian xianshi", XAPP_SETTINGS},
        {"关于 XJ380", "查看系统版本", "设置", "xjver",
         "about xjver version guanyu banben", XAPP_ABOUT},
        {"重启系统", "立即重启 XJ380", "命令", "",
         "reboot restart power chongqi", ACT_REBOOT},
        {"关机", "关闭电源", "命令", "",
         "shutdown power off guanji", ACT_SHUTDOWN},
        {"运行", "输入 ELF 路径或命令", "命令", "terminal",
         "run elfrun command yunxing mingling", XAPP_TERMINAL},
        {"任务管理器", "查看进程和性能", "应用", "unknowexe",
         "task manager process renwu jincheng xingneng", XAPP_PROCESS},
        {"计算器", "/apps/builtin/calc.elf", "应用", "calc",
         "calc calculator jisuanqi", XAPP_CALC},
        {"文本编辑器", "/apps/builtin/texter.elf", "应用", "texter",
         "text editor texter wenben bianji", XAPP_TEXTER},
        {"图片查看器", "/apps/builtin/picturer.elf", "应用", "picviewer",
         "picture image viewer picturer tupian chakan", XAPP_PICTURER},
        {"浏览器", "/apps/builtin/browser.elf", "应用", "unknowexe",
         "browser web liulanqi wangye", XAPP_BROWSER},
        {"磁盘与分区", "打开文件资源管理器", "设置", "disk",
         "disk partition root cipan fenqu genmulu", XAPP_FILE},
    };
    if (count) *count = (int)(sizeof(kEntries) / sizeof(kEntries[0]));
    return kEntries;
}

// --------------------------------------------------------------------------
// Construction
// --------------------------------------------------------------------------
Desktop::Desktop(const WindowConfig& cfg) {
    init_common(cfg.width, cfg.height);
    win_ = new Window(cfg);
}

Desktop::Desktop(int w, int h) {
    offscreen_ = true;
    init_common(w, h);
}

Desktop::~Desktop() { delete win_; }

void Desktop::init_common(int w, int h) {
    scrw_ = w;
    scry_ = h;
    screen_.allocate(w, h, PixelFormat::RGBA8888);
    font_ = default_font();
    if (resource_root().empty()) xjgui::set_resource_root("");
    build_desktop_icons();
    rebuild_menu_results();
}

void Desktop::resize_screen(int w, int h) {
    if (w <= 0 || h <= 0 || (w == scrw_ && h == scry_)) return;
    scrw_ = w;
    scry_ = h;
    screen_.allocate(w, h, PixelFormat::RGBA8888);
    build_desktop_icons();  // the icon grid is a function of the screen height
    // Keep managed windows inside the new screen.
    for (auto& win : wins_) {
        if (win.is_maximized) {
            win.w = scrw_ - XWM_PAD_X;
            win.h = scry_ - 48 - 24 - XWM_PAD_Y;
            win.content.allocate(win.w, win.h, PixelFormat::RGBA8888);
            win.sheet.allocate(win.w + XWM_PAD_X, win.h + XWM_PAD_Y, PixelFormat::RGBA8888);
            win.chrome_ready = false;
        }
        win.x = std::min(win.x, std::max(0, scrw_ - win.sheet_w()));
        win.y = std::min(win.y, std::max(0, scry_ - win.sheet_h()));
    }
}

void Desktop::set_font(const Font* f) { font_ = f ? f : default_font(); }

void Desktop::set_resource_root(const char* root) {
    xjgui::set_resource_root(root);
    theme_reload();
}

void Desktop::build_desktop_icons() {
    // user/desktop/desktop.cpp: rows = (H-88)/110, x = 20 + 110*(i/rows),
    // y = 30 + (i%rows)*110, artwork 74x74 centered in the cell.
    int rows = (scry_ - 88) / 110;
    if (rows < 1) rows = 1;

    struct Spec {
        const char* label;
        const char* icon;
        int app;
    };
    // Index 0 and 1 are the fixed :system: / :trash: entries; the rest are the
    // shortcuts the shipped desktop lays out. Application rows take their icon
    // from the registry, i.e. from the installed .desktop shortcut.
    static const Spec kSpecs[] = {
        {"系统", "d_system", -1},
        {"垃圾桶", "bin", -1},
        {"文件", "folder", XAPP_FILE},
        {"终端", "terminal", XAPP_TERMINAL},
        {"文本编辑器", "texter", XAPP_TEXTER},
        {"设置", "settings", XAPP_SETTINGS},
        {"任务管理器", "unknowexe", XAPP_PROCESS},
        {"关于", "xjver", XAPP_ABOUT},
    };
    icons_.clear();
    for (int i = 0; i < (int)(sizeof(kSpecs) / sizeof(kSpecs[0])); ++i) {
        DesktopIcon ic;
        ic.label = kSpecs[i].label;
        ic.icon = kSpecs[i].icon;
        if (const AppInfo* info = xapp_info(kSpecs[i].app)) ic.icon = info->icon;
        ic.app = kSpecs[i].app;
        ic.x = 20 + 110 * (i / rows);
        ic.y = 30 + (i % rows) * 110;
        icons_.push_back(ic);
    }
}

// --------------------------------------------------------------------------
// Window management — the shell's half of the contract
// --------------------------------------------------------------------------
void Desktop::next_window_position(int w, int h, int* out_x, int* out_y) {
    int step = 28;
    int x = 60 + (cascade_ % 7) * step;
    int y = 48 + (cascade_ % 7) * step;
    ++cascade_;
    if (x + w + XWM_PAD_X > scrw_) x = std::max(0, scrw_ - w - XWM_PAD_X - 8);
    if (y + h + XWM_PAD_Y > scry_ - 48) y = std::max(24, scry_ - 48 - h - XWM_PAD_Y);
    if (out_x) *out_x = x;
    if (out_y) *out_y = y;
}

int Desktop::add_window(const char* title, int x, int y, int w, int h, const char* icon,
                        WindowDraw draw, WindowKey key, bool can_max) {
    DesktopWindow win;
    win.id = next_id_++;
    win.title = title ? title : "";
    win.x = x;
    win.y = y;
    win.w = w;
    win.h = h;
    win.icon = icon ? icon : "";
    win.on_draw = std::move(draw);
    win.on_key = std::move(key);
    win.can_maximize = can_max;
    win.content.allocate(w, h, PixelFormat::RGBA8888);
    win.sheet.allocate(w + XWM_PAD_X, h + XWM_PAD_Y, PixelFormat::RGBA8888);
    int id = win.id;
    wins_.push_back(std::move(win));
    bring_to_front(id);
    return id;
}

void Desktop::set_window_click(int id, WindowClick fn) {
    if (DesktopWindow* w = find(id)) w->on_click = std::move(fn);
}

DesktopWindow* Desktop::find(int id) {
    for (auto& w : wins_)
        if (w.id == id) return &w;
    return nullptr;
}

int Desktop::index_of(int id) {
    for (size_t i = 0; i < wins_.size(); ++i)
        if (wins_[i].id == id) return (int)i;
    return -1;
}

void Desktop::bring_to_front(int id) {
    int idx = index_of(id);
    if (idx < 0) return;
    DesktopWindow w = std::move(wins_[idx]);
    wins_.erase(wins_.begin() + idx);
    wins_.push_back(std::move(w));
    focus_ = id;
}

void Desktop::close_window(int id) {
    int idx = index_of(id);
    if (idx < 0) return;
    wins_.erase(wins_.begin() + idx);
    if (focus_ == id) focus_ = wins_.empty() ? -1 : wins_.back().id;
}

void Desktop::minimize_window(int id, bool v) {
    DesktopWindow* w = find(id);
    if (!w) return;
    w->minimized = v;
    if (!v) bring_to_front(id);
    else if (focus_ == id) focus_ = -1;
}

void Desktop::launch_app(int app) {
    const AppInfo* info = xapp_info(app);
    if (!xapp_has_opener()) {
        message_box("无法启动", info ? info->path : "未知应用");
        return;
    }
    // The opener declines applications the running bundle does not provide;
    // XJGUI ships 终端 / 文本编辑器 / 文件资源管理器, the rest stay listed so the
    // launcher matches the OS.
    if (xapp_open(*this, app) < 0) message_box("未安装", info ? info->title : "未知应用");
}

// --------------------------------------------------------------------------
// Rendering
// --------------------------------------------------------------------------
void Desktop::render() {
    if (panel_mode_) {
        screen_.clear(0);
    } else {
        screen_.clear(colors::WALLPAPER_FALLBACK());
        draw_wallpaper();
        draw_desktop_icons();
        for (auto& w : wins_)
            if (w.visible && !w.minimized) composite_window(w);
    }
    if (show_dock_ || panel_mode_) {
        draw_top_bar();
        draw_bottom_dock();
        draw_dock_items();
    }
    if (menu_open_) draw_start_menu();
    if (power_open_) draw_power_menu();
    if (msg_timer_ > 0) {
        draw_message_box();
        --msg_timer_;
    }
    draw_cursor_now();
}

void Desktop::draw_wallpaper() {
    const Pixmap& wp = theme().wallpaper;
    if (wp.width <= 0) return;
    // Cached because resampling a 4K wallpaper every frame is not an option.
    static Pixmap scaled;
    static int cached_w = 0, cached_h = 0;
    if (cached_w != scrw_ || cached_h != scry_) {
        scaled = resize_png(wp, scrw_, scry_);
        cached_w = scrw_;
        cached_h = scry_;
    }
    if (scaled.width <= 0) return;
    for (int y = 0; y < scry_ && y < scaled.height; ++y)
        for (int x = 0; x < scrw_ && x < scaled.width; ++x) screen_.set_pixel(x, y, scaled.get_pixel(x, y) | 0xFF000000u);
}

void Desktop::draw_desktop_icons() {
    for (auto& ic : icons_) {
        const Pixmap& img = icon_pixmap(ic.icon.c_str(), 74);
        int ix = ic.x + (110 - 74) / 2;
        if (img.width > 0) blend_png(screen_, ix, ic.y, img);

        // draw_centered_icon_text(): black shadow one pixel below, then white.
        int tw = font_->measure(ic.label.c_str(), 11);
        int lx = ic.x + 110 / 2 - tw / 2;
        int ly = ic.y + 74 + 1;
        font_->render_text(screen_, lx, ly + 1, ic.label.c_str(), colors::BLACK(), 11);
        font_->render_text(screen_, lx, ly, ic.label.c_str(), colors::WHITE(), 11);
    }
}

void Desktop::composite_window(DesktopWindow& win) {
    if (!win.chrome_ready) {
        win.sheet.clear(0);
        draw_sheet_chrome(win.sheet, win.title.c_str(), win.w, win.h, win.can_maximize, font_);
        win.chrome_ready = true;
    }
    // The application owns the content rectangle end to end.
    win.content.clear(colors::WHITE());
    if (win.on_draw) win.on_draw(win.content);
    for (int y = 0; y < win.h; ++y)
        for (int x = 0; x < win.w; ++x)
            win.sheet.set_pixel(x + XWM_BORDER, y + XWM_TITLE_H, win.content.get_pixel(x, y));
    blend_png(screen_, win.x, win.y, win.sheet);
}

void Desktop::draw_top_bar() {
    // user/dock/dock.cpp draw_topbar()
    int x1 = topbar_x1(), x2 = topbar_x2();
    kblend_rect(screen_, x1, 0, x2 - 1, 23, dock_glass());
    static Pixmap xingji16;
    if (xingji16.width == 0 && theme().logo_xingji.width > 0)
        xingji16 = resize_png(theme().logo_xingji, 16, 16);
    if (xingji16.width > 0) blend_png(screen_, x1 + 8, 4, xingji16);

    font_->render_text(screen_, x1 + 32, 1, "文件", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 65, 1, "设置", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 99, 1, "终端", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 133, 1, "进程", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 166, 1, "关于", colors::BLACK(), 10);

    // draw_time()
    kblend_rect(screen_, x2 - 44, 0, x2 - 3, 23, dock_glass());
    std::time_t t = std::time(nullptr);
    std::tm* lt = std::localtime(&t);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", lt ? lt->tm_hour % 24 : 0, lt ? lt->tm_min : 0);
    font_->render_text(screen_, x2 - 40, 1, buf, colors::BLACK(), 10);
}

void Desktop::draw_bottom_dock() {
    // user/dock/dock.cpp draw_bottom_dock()
    int bar_w = scrw_ * 3 / 4;
    int bar_y = scry_ - 48;
    kblend_rect(screen_, 0, bar_y, bar_w - 1, scry_ - 1, dock_glass());
    // The dock's right edge is a 48px diagonal ramp.
    for (int y = 0; y <= 47; ++y) blend_rect(screen_, bar_w, bar_y + y, y + 1, 1, dock_glass());

    const Pixmap& logo = theme().logo_xj380;
    if (logo.width > 0) {
        static Pixmap scaled;
        if (scaled.width != 84) scaled = resize_png(logo, 84, 64);
        blend_png(screen_, 24, scry_ - 24 - 63, scaled);
    }
}

void Desktop::draw_dock_items() {
    // 64x64 window icons in 80px slots starting at x=132, overhanging the 48px
    // bar by 16px, with the focus ball on the bar's bottom edge.
    const int base = 132, slot = 80;
    int idx = 0;
    for (auto& w : wins_) {
        int sx = base + idx * slot;
        if (sx + 64 > scrw_ * 3 / 4) break;
        if (!w.icon.empty()) {
            const Pixmap& img = icon_pixmap(w.icon.c_str(), 64);
            if (img.width > 0) blend_png(screen_, sx, scry_ - 87, img);
        }
        if (w.id == focus_ && !w.minimized) {
            for (int yy = 0; yy < 4; ++yy)
                for (int xx = 0; xx < 16; ++xx)
                    if (kInFocusBall[yy][xx] == '#')
                        screen_.set_pixel(sx + 24 + xx, scry_ - 16 + yy, colors::WIN_BLUE());
        } else {
            for (int yy = 0; yy < 4; ++yy)
                for (int xx = 0; xx < 4; ++xx)
                    if (kOutFocusBall[yy][xx] == '#')
                        screen_.set_pixel(sx + 30 + xx, scry_ - 16 + yy, colors::BGRAY());
        }
        ++idx;
    }
}

// --------------------------------------------------------------------------
// Start menu — replica of user/launcher/launcher.rs "全局搜索"
// --------------------------------------------------------------------------
int Desktop::menu_origin_y() const {
    int y = (scry_ - 48 - kMenuH) / 2;
    return y < 28 ? 28 : y;
}

void Desktop::rebuild_menu_results() {
    int count = 0;
    const MenuItem* entries = menu_entries(&count);

    std::string q;
    for (char ch : menu_query_) q.push_back((char)std::tolower((unsigned char)ch));

    menu_results_.clear();
    // Two passes so prefix hits float to the top, mirroring the launcher's
    // score ordering without reimplementing its fuzzy matcher.
    for (int pass = 0; pass < 2 && (int)menu_results_.size() < kMenuRows; ++pass) {
        for (int i = 0; i < count && (int)menu_results_.size() < kMenuRows; ++i) {
            if (std::find(menu_results_.begin(), menu_results_.end(), i) != menu_results_.end()) continue;
            bool hit;
            if (q.empty()) {
                hit = (pass == 0);
            } else if (pass == 0) {
                std::string kw;
                for (const char* p = entries[i].keywords; *p; ++p)
                    kw.push_back((char)std::tolower((unsigned char)*p));
                hit = kw.compare(0, q.size(), q) == 0 || kw.find(" " + q) != std::string::npos;
            } else {
                hit = ascii_contains(entries[i].keywords, q) ||
                      std::strstr(entries[i].title, menu_query_.c_str()) != nullptr;
            }
            if (hit) menu_results_.push_back(i);
        }
    }

    if ((int)menu_sel_ >= (int)menu_results_.size()) menu_sel_ = 0;

    if (menu_results_.empty()) menu_status_ = "没有找到匹配项";
    else if (menu_query_.empty()) menu_status_ = "输入应用、文件、设置或命令";
    else menu_status_ = "按 Enter 打开，Esc 关闭";
}

void Desktop::open_start_menu() {
    menu_open_ = true;
    power_open_ = false;
    menu_query_.clear();
    menu_sel_ = 0;
    rebuild_menu_results();
}

void Desktop::close_start_menu() {
    menu_open_ = false;
    menu_query_.clear();
    menu_sel_ = 0;
}

void Desktop::activate_menu_item(int index) {
    if (index < 0 || index >= (int)menu_results_.size()) return;
    int count = 0;
    const MenuItem* entries = menu_entries(&count);
    const MenuItem& item = entries[menu_results_[index]];
    close_start_menu();

    switch (item.action) {
        case ACT_REBOOT:
            message_box("重启系统", "已请求重启 XJ380");
            break;
        case ACT_SHUTDOWN:
            running_ = false;
            break;
        case ACT_REFRESH:
            break;
        default:
            launch_app(item.action);
            break;
    }
}

void Desktop::draw_start_menu() {
    const int ox = menu_origin_x(), oy = menu_origin_y();
    const int W = kMenuW, H = kMenuH;
    Pixmap panel(W, H, PixelFormat::RGBA8888);

    // draw_window(): background, 1px border, top white highlight.
    panel.clear(LM_BG());
    kframe_rect(panel, 0, 0, W - 1, H - 1, LM_LINE());
    kfill_rect(panel, 1, 1, W - 2, 1, kcolor(0xffffffff));

    // Search panel (16,16)-(W-17,66) with its bottom rule. The surfaces are
    // composited, not overwritten, so the glass layers stack.
    kblend_rect(panel, 16, 16, W - 17, 66, LM_PANEL());
    kfill_rect(panel, 16, 66, W - 17, 66, LM_LINE());
    const Pixmap& search_icon = icon_pixmap("unknowfile", 16);
    if (search_icon.width > 0) blend_png(panel, 34, 33, search_icon);

    if (menu_query_.empty())
        font_->render_text(panel, 66, 31, "输入应用名、文件名、settings、reboot", LM_MUTED(), 15);
    else
        font_->render_text(panel, 66, 31, menu_query_.c_str(), LM_TEXT(), 15);

    // Result rows: ROW_TOP 86, ROW_HEIGHT 30.
    int count = 0;
    const MenuItem* entries = menu_entries(&count);
    for (int i = 0; i < (int)menu_results_.size(); ++i) {
        const MenuItem& it = entries[menu_results_[i]];
        int y = 86 + i * 30;
        bool selected = (i == menu_sel_);
        kblend_rect(panel, 16, y, W - 17, y + 28, selected ? LM_ROW_HOVER() : LM_PANEL());
        if (selected) kfill_rect(panel, 16, y, 20, y + 28, LM_ACCENT());

        if (it.icon[0]) {
            const Pixmap& ico = icon_pixmap(it.icon, 13);
            if (ico.width > 0) blend_png(panel, 38, y + 7, ico);
        } else {
            draw_power_glyph(panel, 38, y + 6, 14, LM_ACCENT());
        }
        font_->render_text(panel, 64, y + 5, it.title, LM_TEXT(), 11);
        font_->render_text(panel, 250, y + 6, it.subtitle, LM_MUTED(), 10);
        font_->render_text(panel, 632, y + 6, it.kind, LM_MUTED(), 10);
        kfill_rect(panel, 28, y + 29, W - 28, y + 29, LM_LINE());
    }

    if (menu_results_.empty())
        font_->render_text(panel, 34, 110, menu_status_.c_str(), LM_ERROR(), 12);
    else
        font_->render_text(panel, 28, H - 30, menu_status_.c_str(), LM_MUTED(), 10);

    // The launcher runs frameless (XWIN_FRAME_OFF), so the panel is composited
    // straight onto the screen with a soft drop shadow underneath it. The
    // shadow rings must be blended: written straight they would replace the
    // wallpaper with near-black pixels instead of darkening it.
    for (int s = 6; s >= 1; --s) {
        uint32_t sh = pack_rgba(0, 0, 0, (uint8_t)(10 + (6 - s) * 4));
        int x1 = ox - s, y1 = oy - s, x2 = ox + W - 1 + s, y2 = oy + H - 1 + s;
        blend_rect(screen_, x1, y1, x2 - x1 + 1, 1, sh);
        blend_rect(screen_, x1, y2, x2 - x1 + 1, 1, sh);
        blend_rect(screen_, x1, y1, 1, y2 - y1 + 1, sh);
        blend_rect(screen_, x2, y1, 1, y2 - y1 + 1, sh);
    }
    blend_png(screen_, ox, oy, panel);
}

void Desktop::draw_power_menu() {
    // user/dock/dock.cpp show_logo_menu()
    int x1 = topbar_x1();
    kblend_rect(screen_, x1, 28, x1 + 99, 93, dock_glass());
    font_->render_text(screen_, x1 + 8, 28, "重启", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 8, 50, "关机", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 8, 72, "刷新", colors::BLACK(), 10);
}

void Desktop::draw_message_box() {
    int scdx = topbar_x2() - 1;
    kblend_rect(screen_, scdx - 300, 28, scdx, 128, dock_glass());
    font_->render_text(screen_, scdx - 292, 34, msg_title_.c_str(), colors::BLACK(), 16);
    font_->render_text(screen_, scdx - 292, 66, msg_body_.c_str(), colors::BLACK(), 10);
}

void Desktop::draw_cursor_now() {
    if (mx_ < 0) return;
    draw_cursor(screen_, mx_, my_, cursor_);
}

// --------------------------------------------------------------------------
// Offscreen snapshot / toast
// --------------------------------------------------------------------------
const Pixmap& Desktop::snapshot(int mx, int my, CursorShape cur) {
    mx_ = mx;
    my_ = my;
    cursor_ = cur;
    render();
    return screen_;
}

void Desktop::message_box(const char* title, const char* body) {
    msg_title_ = title ? title : "";
    msg_body_ = body ? body : "";
    msg_timer_ = 180;  // ~3s at 60fps
}

// --------------------------------------------------------------------------
// Hit testing
// --------------------------------------------------------------------------
int Desktop::window_at(int mx, int my) const {
    for (int i = (int)wins_.size() - 1; i >= 0; --i) {
        const DesktopWindow& w = wins_[i];
        if (!w.visible || w.minimized) continue;
        if (mx >= w.x && mx < w.x + w.sheet_w() && my >= w.y && my < w.y + w.sheet_h()) return w.id;
    }
    return -1;
}

bool Desktop::hit_topbar(int mx, int my) const {
    if (!show_dock_ && !panel_mode_) return false;
    return my >= 0 && my <= 23 && mx >= topbar_x1() && mx < topbar_x2();
}

bool Desktop::hit_dock(int mx, int my) const {
    if (!show_dock_ && !panel_mode_) return false;
    return my >= scry_ - 87 && my <= scry_ - 1 && mx >= 0 && mx <= scrw_ * 3 / 4;
}

bool Desktop::hit_start_button(int mx, int my) const {
    // The bottom-left xj380 logo, at (24, H-87) 84x64. On the OS this opens
    // ctrlmenu; in a desktop environment it is the start button.
    return mx > 24 && mx < 24 + 84 && my > scry_ - 87 && my < scry_ - 23;
}

// --------------------------------------------------------------------------
// Input
// --------------------------------------------------------------------------
void Desktop::handle_click(int mx, int my, int button) {
    if (menu_open_) {
        int ox = menu_origin_x(), oy = menu_origin_y();
        if (mx >= ox && mx < ox + kMenuW && my >= oy && my < oy + kMenuH) {
            int row = (my - oy - 86) / 30;
            if (row >= 0 && row < (int)menu_results_.size() && mx >= ox + 16 && mx < ox + kMenuW - 16) {
                menu_sel_ = row;
                activate_menu_item(row);
            }
            return;
        }
        close_start_menu();
        return;
    }

    if (power_open_) {
        int x1 = topbar_x1();
        if (mx >= x1 && mx <= x1 + 99 && my >= 28 && my <= 93) {
            if (my <= 49) message_box("重启系统", "已请求重启 XJ380");
            else if (my <= 71) running_ = false;
        }
        power_open_ = false;
        return;
    }

    if (hit_start_button(mx, my)) {
        open_start_menu();
        return;
    }

    if (hit_topbar(mx, my)) {
        // dock.cpp handle_topbar_click(): logo strip then the five shortcuts.
        int rel = mx - topbar_x1();
        if (rel > 0 && rel < 32) power_open_ = true;
        else if (rel < 65) launch_app(XAPP_FILE);
        else if (rel < 99) launch_app(XAPP_SETTINGS);
        else if (rel < 133) launch_app(XAPP_TERMINAL);
        else if (rel < 166) launch_app(XAPP_PROCESS);
        else if (rel < 191) launch_app(XAPP_ABOUT);
        return;
    }

    if (hit_dock(mx, my)) {
        const int base = 132, slot = 80;
        for (size_t i = 0; i < wins_.size(); ++i) {
            int sx = base + (int)i * slot;
            if (mx >= sx && mx < sx + 64) {
                int id = wins_[i].id;
                if (wins_[i].minimized) minimize_window(id, false);
                else if (id == focus_) minimize_window(id, true);
                else bring_to_front(id);
                return;
            }
        }
        return;
    }

    int id = window_at(mx, my);
    if (id < 0) {
        if (!panel_mode_) {
            for (auto& ic : icons_) {
                if (mx >= ic.x && mx < ic.x + 110 && my >= ic.y && my < ic.y + 110) {
                    if (ic.app >= 0) launch_app(ic.app);
                    return;
                }
            }
        }
        return;
    }

    DesktopWindow* w = find(id);
    if (!w) return;
    bring_to_front(id);
    int lx = mx - w->x, ly = my - w->y;  // sheet-local

    if (hit_close_button(w->w, lx, ly)) {
        close_window(id);
        return;
    }
    if (hit_min_button(w->w, lx, ly, w->can_maximize)) {
        minimize_window(id, true);
        return;
    }
    if (hit_max_button(w->w, lx, ly, w->can_maximize)) {
        if (w->is_maximized) {
            w->x = w->restore_x;
            w->y = w->restore_y;
            w->w = w->restore_w;
            w->h = w->restore_h;
            w->is_maximized = false;
        } else {
            w->restore_x = w->x;
            w->restore_y = w->y;
            w->restore_w = w->w;
            w->restore_h = w->h;
            w->x = 0;
            w->y = 24;
            w->w = scrw_ - XWM_PAD_X;
            w->h = scry_ - 48 - 24 - XWM_PAD_Y;
            w->is_maximized = true;
        }
        w->content.allocate(w->w, w->h, PixelFormat::RGBA8888);
        w->sheet.allocate(w->w + XWM_PAD_X, w->h + XWM_PAD_Y, PixelFormat::RGBA8888);
        w->chrome_ready = false;
        return;
    }

    if (ly < XWM_TITLE_H) {
        drag_id_ = id;
        drag_offx_ = lx;
        drag_offy_ = ly;
        return;
    }

    bool right = lx >= w->sheet_w() - 6;
    bool bottom = ly >= w->sheet_h() - 6;
    if (right || bottom) {
        resize_id_ = id;
        resize_edge_ = (right && bottom) ? 3 : (right ? 1 : 2);
        res_start_w_ = w->w;
        res_start_h_ = w->h;
        res_start_mx_ = mx;
        res_start_my_ = my;
        return;
    }

    // Inside the content rectangle: hand the event to the application.
    if (w->on_click) w->on_click(lx - XWM_BORDER, ly - XWM_TITLE_H, button);
}

void Desktop::handle_key(int key, int mods) {
    if (key == KEY_SUPER_L || key == KEY_SUPER_R) {
        if (menu_open_) close_start_menu();
        else open_start_menu();
        return;
    }

    if (menu_open_) {
        switch (key) {
            case KEY_ESC:
                close_start_menu();
                return;
            case KEY_UP:
                if (!menu_results_.empty())
                    menu_sel_ = (menu_sel_ + (int)menu_results_.size() - 1) % (int)menu_results_.size();
                return;
            case KEY_DOWN:
                if (!menu_results_.empty()) menu_sel_ = (menu_sel_ + 1) % (int)menu_results_.size();
                return;
            case KEY_ENTER:
                activate_menu_item(menu_sel_);
                return;
            case KEY_BACKSPACE:
                if (!menu_query_.empty()) menu_query_.pop_back();
                menu_sel_ = 0;
                rebuild_menu_results();
                return;
            default:
                break;
        }
        if (key >= 0x20 && key < 0x7F) {
            char ch = (char)key;
            if (mods & 1) ch = (char)std::toupper((unsigned char)ch);
            menu_query_.push_back(ch);
            menu_sel_ = 0;
            rebuild_menu_results();
        }
        return;
    }

    if (power_open_ && key == KEY_ESC) {
        power_open_ = false;
        return;
    }

    DesktopWindow* w = find(focus_);
    if (w && w->on_key) w->on_key(key, mods);
}

void Desktop::on_event(const Event& e) {
    switch (e.type) {
        case EventType::Quit:
            running_ = false;
            break;

        case EventType::MouseMove: {
            mx_ = e.x;
            my_ = e.y;
            if (drag_id_ >= 0) {
                if (DesktopWindow* w = find(drag_id_)) {
                    w->x = e.x - drag_offx_;
                    w->y = e.y - drag_offy_;
                }
            } else if (resize_id_ >= 0) {
                if (DesktopWindow* w = find(resize_id_)) {
                    int nw = (resize_edge_ & 1) ? res_start_w_ + (e.x - res_start_mx_) : w->w;
                    int nh = (resize_edge_ & 2) ? res_start_h_ + (e.y - res_start_my_) : w->h;
                    nw = std::max(220, nw);
                    nh = std::max(120, nh);
                    if (nw != w->w || nh != w->h) {
                        w->w = nw;
                        w->h = nh;
                        w->content.allocate(nw, nh, PixelFormat::RGBA8888);
                        w->sheet.allocate(nw + XWM_PAD_X, nh + XWM_PAD_Y, PixelFormat::RGBA8888);
                        w->chrome_ready = false;
                    }
                }
            }
            cursor_ = CursorShape::Arrow;
            int id = window_at(e.x, e.y);
            if (id >= 0) {
                if (DesktopWindow* w = find(id)) {
                    int lx = e.x - w->x, ly = e.y - w->y;
                    if (lx >= w->sheet_w() - 6) cursor_ = CursorShape::Horizontal;
                    else if (ly >= w->sheet_h() - 6) cursor_ = CursorShape::Vertical;
                }
            }
            break;
        }

        case EventType::Resize:
            resize_screen(e.width, e.height);
            break;

        case EventType::MouseDown:
            handle_click(e.x, e.y, e.button);
            break;

        case EventType::MouseUp:
            drag_id_ = -1;
            resize_id_ = -1;
            resize_edge_ = 0;
            break;

        case EventType::KeyDown:
            handle_key(e.key, e.mods);
            break;

        default:
            break;
    }
}

void Desktop::run() {
    if (offscreen_ || !win_) return;
    running_ = true;
    win_->run(
        [this](Window& w) {
            Event e;
            while (w.poll(e)) on_event(e);
            if (!running_) {
                w.close();
                return;
            }
            render();
            Pixmap& c = w.canvas();
            int ww = std::min(c.width, scrw_);
            int hh = std::min(c.height, scry_);
            for (int y = 0; y < hh; ++y)
                for (int x = 0; x < ww; ++x) c.set_pixel(x, y, screen_.get_pixel(x, y));
        },
        16);
}

}  // namespace xjgui
