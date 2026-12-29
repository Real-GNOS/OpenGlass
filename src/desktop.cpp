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
#include "xjgui/settings.h"
#include "xjgui/platform.h"
#include "xjgui/config.h"
#include "xjgui/apps.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

// user/dock/dock.cpp: DOCK_GLASS 0xffffff7d — white at 49 %. The colour and the
// alpha both come from og.json now; 0x7d (49 %) stays the default, so an
// untouched install looks exactly like the kernel.
inline uint32_t dock_glass() {
    const PanelConfig& p = config().panel;
    double a = p.opacity;
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    // ctrlmenu.settings 外观 -> 栏透明度 writes taskbar_alpha/shortcut_bar_alpha
    // (0..255); og.json stays the fallback so an untouched install still looks
    // exactly like the kernel.
    const DesktopSettings& s = settings();
    int alpha = (s.taskbar_alpha >= 0 && s.taskbar_alpha <= 255 && s.taskbar_alpha != 125)
                    ? s.taskbar_alpha
                    : (int)(a * 255.0 + 0.5);
    return pack_rgba((uint8_t)((p.color >> 16) & 0xFF), (uint8_t)((p.color >> 8) & 0xFF),
                     (uint8_t)(p.color & 0xFF), (uint8_t)alpha);
}

// user/launcher/launcher.rs palette. The kernel launcher is opaque; keep the
// same surface alphas here so the start menu matches the OS.
inline uint32_t LM_BG() { return kcolor(0xf7f9fcff); }
inline uint32_t LM_PANEL() { return kcolor(0xffffffff); }
inline uint32_t LM_ACCENT() { return kcolor(0x2878f0ff); }
inline uint32_t LM_ROW_HOVER() { return kcolor(0xe8f1ffff); }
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

// Status-column geometry, panel-local. Drawing and hit-testing both read these,
// so the sliders can never drift away from the pixels the user sees.
const int kStatusPadX = 16;   // left inset inside the column
const int kStatusPadR = 20;   // right inset
const int kStatusVolY = 130;  // volume slider centre line
const int kStatusBriY = 214;  // brightness slider centre line
const int kMenuStatusRowY = 116;  // first ctrlmenu row inside the status column
const int kMenuStatusRowH = 40;

// Desktop context-menu metrics.
const int kDeskMenuTitleH = 22;  // draggable title strip
const int kDeskMenuRowH = 26;
const int kDeskMenuSepH = 9;

// A rounded-ish slider: 6px track with a 12px knob, drawn in the launcher
// palette so the status column matches the rest of the start menu.
void draw_slider(Pixmap& dst, int x1, int x2, int cy, int value, uint32_t track, uint32_t fill,
                 uint32_t knob) {
    if (x2 <= x1) return;
    int v = value < 0 ? 0 : (value > 100 ? 100 : value);
    int kx = x1 + (x2 - x1) * v / 100;
    kfill_rect(dst, x1, cy - 3, x2, cy + 2, track);
    if (kx > x1) kfill_rect(dst, x1, cy - 3, kx, cy + 2, fill);
    kfill_rect(dst, kx - 5, cy - 7, kx + 5, cy + 6, knob);
    kframe_rect(dst, kx - 5, cy - 7, kx + 5, cy + 6, track);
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
    settings_load();  // applies the saved wallpaper before the first frame
    set_menu_width(menu_w_);
    build_desktop_icons();
    rebuild_menu_results();
}

void Desktop::set_dock_visible(bool v) { xjgui::set_dock_visible(v); }

bool Desktop::dock_visible() const { return dock_builtin_ && settings().dock_visible; }

void Desktop::set_menu_width(int w) {
    int max_w = std::min((int)kMenuMaxW, std::max((int)kMenuMinW, scrw_ - 32));
    menu_w_ = std::max((int)kMenuMinW, std::min(w, max_w));
}

void Desktop::resize_screen(int w, int h) {
    if (w <= 0 || h <= 0 || (w == scrw_ && h == scry_)) return;
    scrw_ = w;
    scry_ = h;
    screen_.allocate(w, h, PixelFormat::RGBA8888);
    build_desktop_icons();  // the icon grid is a function of the screen height
    set_menu_width(menu_w_);  // a narrower screen must not leave the menu wider
    if (deskmenu_open_) {
        deskmenu_x_ = std::min(deskmenu_x_, std::max(0, scrw_ - desk_menu_w()));
        deskmenu_y_ = std::min(deskmenu_y_, std::max(0, scry_ - desk_menu_h()));
    }
    // Keep managed windows inside the new screen.
    for (auto& win : wins_) {
        if (win.is_maximized) {
            win.w = scrw_ - XWM_PAD_X;
            win.h = scry_ - dock_h() - top_h() - XWM_PAD_Y;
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
    int rows = (scry_ - dock_h() - 40) / 110;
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
    int y = top_h() + 24 + (cascade_ % 7) * step;
    ++cascade_;
    if (x + w + XWM_PAD_X > scrw_) x = std::max(0, scrw_ - w - XWM_PAD_X - 8);
    if (y + h + XWM_PAD_Y > scry_ - dock_h())
        y = std::max(top_h(), scry_ - dock_h() - h - XWM_PAD_Y);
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
    if (getenv("XJGUI_WM_LOG")) fprintf(stderr, "close_window(%d) idx=%d n=%zu\n", id, idx, wins_.size());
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
    if (dock_visible()) {
        draw_top_bar();
        draw_bottom_dock();
        draw_dock_items();
    }
    if (menu_open_) draw_start_menu();
    if (power_open_) draw_power_menu();
    if (deskmenu_open_) draw_desk_menu();
    if (msg_timer_ > 0) {
        draw_message_box();
        --msg_timer_;
    }
    draw_dim_overlay();
    // The cursor belongs to the desktop; the dock panel never draws it.
    if (!panel_mode_)
        draw_cursor_now();
}

void Desktop::draw_dim_overlay() {
    // Software brightness: one translucent black sheet over the finished frame.
    // The panel binary draws on a transparent surface, so dimming there would
    // tint whatever is underneath it instead of the desktop it belongs to.
    if (panel_mode_) return;
    int b = settings().brightness;
    if (b >= 100) return;
    uint8_t a = (uint8_t)((100 - b) * 200 / 100);
    blend_rect(screen_, 0, 0, scrw_, scry_, pack_rgba(0, 0, 0, a));
}

void Desktop::draw_wallpaper() {
    const Pixmap& wp = theme().wallpaper;
    if (wp.width <= 0) return;
    // Cached because resampling a 4K wallpaper every frame is not an option.
    // The generation counter is what makes 系统设置 -> 桌面与壁纸 take effect:
    // without it the cache would keep serving the previous picture.
    static Pixmap scaled;
    static int cached_w = 0, cached_h = 0, cached_gen = -1;
    if (cached_w != scrw_ || cached_h != scry_ || cached_gen != theme_wallpaper_generation()) {
        scaled = resize_png(wp, scrw_, scry_);
        cached_w = scrw_;
        cached_h = scry_;
        cached_gen = theme_wallpaper_generation();
    }
    if (scaled.width <= 0) return;
    // The wallpaper is opaque and already screen-sized, so this is a row copy,
    // not 786k get_pixel/set_pixel pairs per frame. That single change is most of
    // the drag-latency fix: the desktop re-renders on every motion event.
    const int rows = std::min(scry_, scaled.height);
    const int cols = std::min(scrw_, scaled.width);
    const size_t bytes = (size_t)cols * 4;
    for (int y = 0; y < rows; ++y) std::memcpy(screen_.row(y), scaled.row(y), bytes);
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

// --- shell furniture geometry (og.json) -----------------------------------
// 0 < n <= 1 = fraction of `total`; n > 1 = pixels; n < 0 = the fallback.
static int span_px(double n, int total, double fallback_frac) {
    double frac = n < 0 ? fallback_frac : (n <= 1.0 ? n : (double)n / (double)total);
    if (frac <= 0.02) frac = 0.02;
    if (frac > 1.0) frac = 1.0;
    return (int)(frac * total + 0.5);
}

int Desktop::dock_h() const {
    const int h = config().panel.dock_height;
    return h < 20 ? 20 : (h > scrw_ / 2 ? scrw_ / 2 : h);
}

int Desktop::dock_w() const {
    const int min_w = std::min(scrw_, 320);
    int w;
    if (config().panel.dock_width < 0)
        w = scrw_ * 3 / 4;
    else
        w = span_px(config().panel.dock_width, scrw_, 0.75);
    if (w < min_w) w = min_w;
    if (w > scrw_) w = scrw_;
    return w;
}

int Desktop::top_h() const {
    const int h = config().panel.top_height;
    return h < 16 ? 16 : (h > scry_ / 2 ? scry_ / 2 : h);
}

int Desktop::dock_icon_top() const {
    // 64px icons overhang a 48px bar by 39px (user/dock/dock.cpp); keep that
    // overhang and let the icon follow the bar when it is resized.
    const int size = config().panel.icon_size;
    return scry_ - dock_h() - (size - 25);
}

int Desktop::topbar_x1() const {
    if (config().panel.top_width < 0) return scrw_ * 3 / 16;
    const int w = span_px(config().panel.top_width, scrw_, 0.625);
    return (scrw_ - w) / 2;
}

int Desktop::topbar_x2() const {
    if (config().panel.top_width < 0) return scrw_ * 13 / 16;
    const int w = span_px(config().panel.top_width, scrw_, 0.625);
    return (scrw_ + w) / 2;
}

void Desktop::draw_top_bar() {
    // user/dock/dock.cpp draw_topbar()
    int x1 = topbar_x1(), x2 = topbar_x2();
    const int h = top_h();
    kblend_rect(screen_, x1, 0, x2 - 1, h - 1, dock_glass());
    static Pixmap xingji16;
    if (xingji16.width == 0 && theme().logo_xingji.width > 0)
        xingji16 = resize_png(theme().logo_xingji, 16, 16);
    // 10px labels in a 24px bar sat at y=1; keep that baseline offset and centre
    // it when the bar is made taller.
    const int ty = 1 + (h - 24) / 2;
    if (xingji16.width > 0) blend_png(screen_, x1 + 8, ty + 3, xingji16);

    font_->render_text(screen_, x1 + 32, ty, "文件", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 65, ty, "设置", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 99, ty, "终端", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 133, ty, "进程", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 166, ty, "关于", colors::BLACK(), 10);

    // draw_time(): the clock cell is as wide as the formatted time needs, so
    // "%H:%M:%S" or "%m-%d %H:%M" is not clipped by a 41px box.
    std::time_t t = std::time(nullptr);
    std::tm* lt = std::localtime(&t);
    char buf[64];
    if (lt) {
        if (std::strftime(buf, sizeof(buf), config().clock.format.c_str(), lt) == 0)
            std::snprintf(buf, sizeof(buf), "%02d:%02d", lt->tm_hour, lt->tm_min);
    } else {
        std::snprintf(buf, sizeof(buf), "--:--");
    }
    const int tw = font_->measure(buf, 10);
    const int cw = tw + 12;
    const int cx = x2 - cw - 3;
    // 不要再叠一块 dock_glass()。顶栏整条已经是这一种玻璃，kblend_rect 是
    // alpha 混合，同一块叠两次等于把不透明度从 0.49 抬到约 0.74 —— 时钟区
    // 就成了一块比顶栏其余部分更白的"贴纸"。
    //
    // 上游 XJ380 的 draw_time()（user/dock/dock.cpp:425）确实也画了一块，
    // 但它用 xapi_DrawRect 同色"覆盖"，覆盖同色等于什么都没变，所以原版是
    // 一整条、时钟直接浮在透明上。这里只需要把字画上去。
    font_->render_text(screen_, cx + 6, ty, buf, colors::BLACK(), 10);
}

void Desktop::draw_bottom_dock() {
    // user/dock/dock.cpp draw_bottom_dock()
    int bar_w = dock_w();
    int bar_y = scry_ - dock_h();
    kblend_rect(screen_, 0, bar_y, bar_w - 1, scry_ - 1, dock_glass());
    // The dock's right edge is a diagonal ramp as tall as the bar.
    for (int y = 0; y < dock_h(); ++y) blend_rect(screen_, bar_w, bar_y + y, y + 1, 1, dock_glass());

    const Pixmap& logo = theme().logo_xj380;
    if (logo.width > 0) {
        static Pixmap scaled;
        if (scaled.width != 84) scaled = resize_png(logo, 84, 64);
        blend_png(screen_, 24, dock_icon_top(), scaled);
    }
}

void Desktop::draw_dock_items() {
    // 64x64 window icons in 80px slots starting at x=132, overhanging the 48px
    // bar by 16px, with the focus ball on the bar's bottom edge.
    const int base = 132, slot = config().panel.slot;
    const int size = config().panel.icon_size;
    const int icon_top = dock_icon_top();
    int idx = 0;
    for (auto& w : wins_) {
        int sx = base + idx * slot;
        if (sx + size > dock_w()) break;
        if (!w.icon.empty()) {
            const Pixmap& img = icon_pixmap(w.icon.c_str(), size);
            if (img.width > 0) blend_png(screen_, sx, icon_top, img);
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
int Desktop::menu_origin_x() const {
    int x = (scrw_ - menu_w_) / 2;
    return x < 0 ? 0 : x;
}

int Desktop::menu_origin_y() const {
    int y = (scry_ - dock_h() - kMenuH) / 2;
    int min_y = top_h() + 4;
    return y < min_y ? min_y : y;
}

int Desktop::menu_list_w() const { return std::max(320, menu_w_ - kStatusW); }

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
    const int W = menu_w_, H = kMenuH;
    const int LW = menu_list_w();  // the launcher half; the rest is the status column
    Pixmap panel(W, H, PixelFormat::RGBA8888);

    // draw_window(): background, 1px border, top white highlight.
    panel.clear(LM_BG());
    kframe_rect(panel, 0, 0, W - 1, H - 1, LM_LINE());
    kfill_rect(panel, 1, 1, W - 2, 1, kcolor(0xffffffff));

    // Search panel (16,16)-(LW-17,66) with its bottom rule. The launcher
    // surfaces are opaque, matching launcher.rs.
    kblend_rect(panel, 16, 16, LW - 17, 66, LM_PANEL());
    kfill_rect(panel, 16, 66, LW - 17, 66, LM_LINE());
    const Pixmap& search_icon = icon_pixmap("unknowfile", 16);
    if (search_icon.width > 0) blend_png(panel, 34, 33, search_icon);

    if (menu_query_.empty())
        font_->render_text(panel, 66, 31, "输入应用名、文件名、settings、reboot", LM_MUTED(), 15);
    else
        font_->render_text(panel, 66, 31, menu_query_.c_str(), LM_TEXT(), 15);

    // Result rows: ROW_TOP 86, ROW_HEIGHT 30. The subtitle and kind columns are
    // proportional to the list width so a widened menu spreads out instead of
    // leaving a gap on the right.
    const int sub_x = std::max(170, std::min(LW * 250 / kMenuListW, LW - 200));
    const int kind_x = LW - 88;
    int count = 0;
    const MenuItem* entries = menu_entries(&count);
    for (int i = 0; i < (int)menu_results_.size(); ++i) {
        const MenuItem& it = entries[menu_results_[i]];
        int y = 86 + i * 30;
        bool selected = (i == menu_sel_);
        kblend_rect(panel, 16, y, LW - 17, y + 28, selected ? LM_ROW_HOVER() : LM_PANEL());
        if (selected) kfill_rect(panel, 16, y, 20, y + 28, LM_ACCENT());

        if (it.icon[0]) {
            const Pixmap& ico = icon_pixmap(it.icon, 13);
            if (ico.width > 0) blend_png(panel, 38, y + 7, ico);
        } else {
            draw_power_glyph(panel, 38, y + 6, 14, LM_ACCENT());
        }
        font_->render_text(panel, 64, y + 5, it.title, LM_TEXT(), 11);
        font_->render_text(panel, sub_x, y + 6, it.subtitle, LM_MUTED(), 10);
        font_->render_text(panel, kind_x, y + 6, it.kind, LM_MUTED(), 10);
        kfill_rect(panel, 28, y + 29, LW - 28, y + 29, LM_LINE());
    }

    if (menu_results_.empty())
        font_->render_text(panel, 34, 110, menu_status_.c_str(), LM_ERROR(), 12);
    else
        font_->render_text(panel, 28, H - 30, menu_status_.c_str(), LM_MUTED(), 10);

    draw_menu_status_bar(panel);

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
    draw_menu_grip();
}

// The status column on the start menu's right edge: clock, volume, brightness
// and the dock switch. Everything here is session state from settings.h — the
// same record 系统设置 edits — so the two always agree.
void Desktop::draw_menu_status_bar(Pixmap& panel) {
    const int W = menu_w_, H = kMenuH;
    const int sx = menu_list_w();
    const int x1 = sx + kStatusPadX;
    const int x2 = W - kStatusPadR;

    kblend_rect(panel, sx, 1, W - 2, H - 2, LM_PANEL());
    kfill_rect(panel, sx, 1, sx, H - 2, LM_LINE());

    std::time_t t = std::time(nullptr);
    std::tm* lt = std::localtime(&t);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
    font_->render_text(panel, x1, 16, buf, LM_TEXT(), 28);
    if (lt) {
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", lt->tm_year + 1900, lt->tm_mon + 1,
                      lt->tm_mday);
        font_->render_text(panel, x1, 58, buf, LM_MUTED(), 10);
    }
    kfill_rect(panel, x1, 74, x2, 74, LM_LINE());

    // XJ380 keeps volume, brightness and the dock switch inside ctrlmenu
    // (user/ctrlmenu, resources/ctrlmenu.settings). The launcher therefore only
    // carries a door into it — three rows that land on ctrlmenu's pages — instead
    // of the Windows-11 style quick panel this column used to be.
    font_->render_text(panel, x1, 92, "控制中心", LM_MUTED(), 10);
    static const char* kRows[3] = {"系统与硬件", "外观与声音", "网络"};
    for (int i = 0; i < 3; ++i) {
        int y = kMenuStatusRowY + i * kMenuStatusRowH;
        kfill_rect(panel, x1, y, x2, y, LM_LINE());
        font_->render_text(panel, x1, y + 9, kRows[i], LM_TEXT(), 11);
        font_->render_text(panel, x2 - font_->measure(">", 11), y + 9, ">", LM_MUTED(), 11);
    }

    font_->render_text(panel, x1, H - 30, "拖动顶边可调宽", LM_MUTED(), 9);
}

// The width grab handle. It only appears while the pointer is on the menu's top
// edge — "touch the top of the start menu and the handle shows up".
void Desktop::draw_menu_grip() {
    if (!menu_grip_hover_ && !menu_wdrag_) return;
    const int ox = menu_origin_x(), oy = menu_origin_y();
    const int cx = ox + menu_w_ / 2;
    const uint32_t col = menu_wdrag_ ? LM_ACCENT() : kcolor(0x2878f0b4);

    kblend_rect(screen_, cx - 74, oy - 9, cx + 74, oy - 1, kcolor(0xffffffdc));
    kfill_rect(screen_, cx - 48, oy - 7, cx + 48, oy - 3, col);
    for (int i = -1; i <= 1; ++i) kfill_rect(screen_, cx + i * 12 - 1, oy - 9, cx + i * 12 + 1, oy - 1, col);

    if (menu_wdrag_) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "宽度 %d", menu_w_);
        font_->render_text(screen_, cx + 84, oy - 12, buf, colors::WHITE(), 11);
    }
}

void Desktop::draw_power_menu() {
    // user/dock/dock.cpp show_logo_menu()
    int x1 = topbar_x1();
    const int oy = top_h() + 4;
    kblend_rect(screen_, x1, oy, x1 + 99, oy + 65, dock_glass());
    font_->render_text(screen_, x1 + 8, oy, "重启", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 8, oy + 22, "关机", colors::BLACK(), 10);
    font_->render_text(screen_, x1 + 8, oy + 44, "刷新", colors::BLACK(), 10);
}

// --------------------------------------------------------------------------
// Desktop context menu — the "left menu" the wallpaper pops up, plus the dock's
// own right-click menu. It is a shell surface, so it is drawn in the dock glass
// palette rather than the launcher one.
// --------------------------------------------------------------------------
const Desktop::DeskMenuItem* Desktop::desk_menu_items(int* count) const {
    // Right-clicking the dock: just the switch the user came for, plus a way
    // into the page that owns it.
    static const DeskMenuItem kDockMenu[] = {
        {"隐藏程序坞", "d_system", ACT_TOGGLE_DOCK},
        {"显示设置", "settings", ACT_DISPLAY_SETTINGS},
    };
    // Clicking the wallpaper: the common applications first (this is also the
    // quick launcher), then everything that acts on the desktop itself.
    static const DeskMenuItem kDeskMenu[] = {
        {"终端", "terminal", XAPP_TERMINAL},
        {"文件资源管理器", "folder", XAPP_FILE},
        {"文本编辑器", "texter", XAPP_TEXTER},
        {"系统设置", "settings", XAPP_SETTINGS},
        {nullptr, nullptr, 0},
        {"显示设置", "settings", ACT_DISPLAY_SETTINGS},
        {"设置壁纸", "picviewer", ACT_WALLPAPER_SETTINGS},
        {"上传壁纸...", "folder", ACT_IMPORT_WALLPAPER},
        {nullptr, nullptr, 0},
        {"显示/隐藏程序坞", "d_system", ACT_TOGGLE_DOCK},
        {"刷新桌面", "nextstep", ACT_REFRESH},
    };
    if (deskmenu_dock_) {
        if (count) *count = (int)(sizeof(kDockMenu) / sizeof(kDockMenu[0]));
        return kDockMenu;
    }
    if (count) *count = (int)(sizeof(kDeskMenu) / sizeof(kDeskMenu[0]));
    return kDeskMenu;
}

int Desktop::desk_menu_w() const { return deskmenu_dock_ ? 176 : 216; }

int Desktop::desk_menu_h() const {
    int count = 0;
    const DeskMenuItem* items = desk_menu_items(&count);
    int h = kDeskMenuTitleH + 6;
    for (int i = 0; i < count; ++i) h += items[i].title ? kDeskMenuRowH : kDeskMenuSepH;
    return h + 6;
}

int Desktop::desk_menu_row_at(int mx, int my) const {
    if (!deskmenu_open_) return -1;
    if (mx < deskmenu_x_ || mx >= deskmenu_x_ + desk_menu_w()) return -1;
    int count = 0;
    const DeskMenuItem* items = desk_menu_items(&count);
    int y = deskmenu_y_ + kDeskMenuTitleH + 6;
    for (int i = 0; i < count; ++i) {
        int h = items[i].title ? kDeskMenuRowH : kDeskMenuSepH;
        if (items[i].title && my >= y && my < y + h) return i;
        y += h;
    }
    return -1;
}

void Desktop::open_desk_menu(int x, int y, bool dock_variant) {
    deskmenu_open_ = true;
    deskmenu_dock_ = dock_variant;
    deskmenu_sel_ = -1;
    deskmenu_drag_ = false;
    // Keep the whole menu on screen wherever the pointer was.
    deskmenu_x_ = std::max(0, std::min(x, scrw_ - desk_menu_w()));
    deskmenu_y_ = std::max(0, std::min(y, scry_ - desk_menu_h()));
}

void Desktop::close_desk_menu() {
    deskmenu_open_ = false;
    deskmenu_drag_ = false;
    deskmenu_sel_ = -1;
}

void Desktop::open_settings_page(const char* hint) {
    xapp_set_open_hint(hint);
    launch_app(XAPP_SETTINGS);
}

void Desktop::activate_desk_menu(int row) {
    int count = 0;
    const DeskMenuItem* items = desk_menu_items(&count);
    if (row < 0 || row >= count || !items[row].title) return;
    int action = items[row].action;
    close_desk_menu();

    switch (action) {
        case ACT_DISPLAY_SETTINGS:
            open_settings_page("display");
            break;
        case ACT_WALLPAPER_SETTINGS:
            open_settings_page("wallpaper");
            break;
        case ACT_IMPORT_WALLPAPER:
            open_settings_page("wallpaper-import");
            break;
        case ACT_TOGGLE_DOCK:
            xjgui::set_dock_visible(!settings().dock_visible);
            message_box("程序坞", settings().dock_visible ? "程序坞已显示"
                                                          : "程序坞已隐藏，右键壁纸可恢复");
            break;
        case ACT_REFRESH:
            build_desktop_icons();
            break;
        default:
            launch_app(action);
            break;
    }
}

void Desktop::draw_desk_menu() {
    const int x = deskmenu_x_, y = deskmenu_y_;
    const int w = desk_menu_w(), h = desk_menu_h();

    for (int s = 5; s >= 1; --s) {
        uint32_t sh = pack_rgba(0, 0, 0, (uint8_t)(12 + (5 - s) * 5));
        blend_rect(screen_, x - s, y - s, w + 2 * s, 1, sh);
        blend_rect(screen_, x - s, y + h - 1 + s, w + 2 * s, 1, sh);
        blend_rect(screen_, x - s, y - s, 1, h + 2 * s, sh);
        blend_rect(screen_, x + w - 1 + s, y - s, 1, h + 2 * s, sh);
    }

    kblend_rect(screen_, x, y, x + w - 1, y + h - 1, kcolor(0xf7f9fce6));
    kframe_rect(screen_, x, y, x + w - 1, y + h - 1, kcolor(0xd8e0ebff));

    // Title strip — this is the drag handle ("拉着左键菜单").
    kblend_rect(screen_, x + 1, y + 1, x + w - 2, y + kDeskMenuTitleH, kcolor(0xffffffb4));
    font_->render_text(screen_, x + 10, y + 4, deskmenu_dock_ ? "程序坞" : "桌面",
                       kcolor(0x152235ff), 11);
    for (int i = 0; i < 3; ++i)
        kfill_rect(screen_, x + w - 30 + i * 8, y + 8, x + w - 27 + i * 8, y + 11,
                   kcolor(0x9eafc5ff));
    kfill_rect(screen_, x + 1, y + kDeskMenuTitleH, x + w - 2, y + kDeskMenuTitleH,
               kcolor(0xd8e0ebff));

    int count = 0;
    const DeskMenuItem* items = desk_menu_items(&count);
    int ry = y + kDeskMenuTitleH + 6;
    for (int i = 0; i < count; ++i) {
        if (!items[i].title) {
            kfill_rect(screen_, x + 10, ry + kDeskMenuSepH / 2, x + w - 11,
                       ry + kDeskMenuSepH / 2, kcolor(0xd8e0ebff));
            ry += kDeskMenuSepH;
            continue;
        }
        if (i == deskmenu_sel_)
            kblend_rect(screen_, x + 4, ry, x + w - 5, ry + kDeskMenuRowH - 1,
                        kcolor(0xe8f1ffd2));
        if (items[i].icon && items[i].icon[0]) {
            const Pixmap& ico = icon_pixmap(items[i].icon, 16);
            if (ico.width > 0) blend_png(screen_, x + 10, ry + 4, ico);
        }
        font_->render_text(screen_, x + 34, ry + 5, items[i].title, kcolor(0x152235ff), 11);
        ry += kDeskMenuRowH;
    }
}

void Desktop::draw_message_box() {
    int scdx = topbar_x2() - 1;
    const int oy = top_h() + 4;
    kblend_rect(screen_, scdx - 300, oy, scdx, oy + 100, dock_glass());
    font_->render_text(screen_, scdx - 292, oy + 6, msg_title_.c_str(), colors::BLACK(), 16);
    font_->render_text(screen_, scdx - 292, oy + 38, msg_body_.c_str(), colors::BLACK(), 10);
}

void Desktop::draw_cursor_now() {
    if (mx_ < 0) return;
    // Backends with an overlay window own the pointer: an override-redirect
    // window floats above frames and the panel, tracks at event rate, and costs
    // one XMoveWindow instead of a full-frame composite. Only a backend without
    // one (offscreen, SDL) falls back to painting the arrow into the frame.
    if (platform_has_cursor_overlay()) {
        platform_cursor(mx_, my_, (int)cursor_);
        return;
    }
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
    if (!dock_visible()) return false;
    return my >= 0 && my < top_h() && mx >= topbar_x1() && mx < topbar_x2();
}

bool Desktop::hit_dock(int mx, int my) const {
    if (!dock_visible()) return false;
    return my >= dock_icon_top() && my <= scry_ - 1 && mx >= 0 && mx <= dock_w();
}

bool Desktop::hit_start_button(int mx, int my) const {
    // The bottom-left xj380 logo, at (24, H-87) 84x64. On the OS this opens
    // ctrlmenu; in a desktop environment it is the start button.
    return mx > 24 && mx < 24 + 84 && my > dock_icon_top() && my < dock_icon_top() + 64;
}

bool Desktop::hit_menu_grip(int mx, int my) const {
    if (!menu_open_) return false;
    int oy = menu_origin_y();
    int cx = menu_origin_x() + menu_w_ / 2;
    return my >= oy - 10 && my <= oy + 8 && mx >= cx - 74 && mx <= cx + 74;
}

int Desktop::hit_menu_slider(int mx, int my) const {
    if (!menu_open_) return 0;
    int ox = menu_origin_x(), oy = menu_origin_y();
    int lx = mx - ox, ly = my - oy;
    if (lx < menu_list_w() + kStatusPadX - 10 || lx > menu_w_ - kStatusPadR + 10) return 0;
    if (ly >= kStatusVolY - 12 && ly <= kStatusVolY + 12) return 1;
    if (ly >= kStatusBriY - 12 && ly <= kStatusBriY + 12) return 2;
    return 0;
}

void Desktop::drag_menu_slider(int which, int mx) {
    int ox = menu_origin_x();
    int x1 = ox + menu_list_w() + kStatusPadX;
    int x2 = ox + menu_w_ - kStatusPadR;
    if (x2 <= x1) return;
    int pct = std::max(0, std::min(100, (mx - x1) * 100 / (x2 - x1)));
    if (which == 1) {
        set_volume(pct);
        set_muted(pct == 0);
    } else if (which == 2) {
        set_brightness(kMinBrightness + pct * (100 - kMinBrightness) / 100);
    }
}

// --------------------------------------------------------------------------
// Input
// --------------------------------------------------------------------------
void Desktop::handle_click(int mx, int my, int button) {
    // A menu that is already up owns the click: dismissing it must never fall
    // through and pop the next surface underneath.
    if (deskmenu_open_) {
        int w = desk_menu_w(), h = desk_menu_h();
        if (mx >= deskmenu_x_ && mx < deskmenu_x_ + w && my >= deskmenu_y_ &&
            my < deskmenu_y_ + h) {
            if (my < deskmenu_y_ + kDeskMenuTitleH) {  // title strip = drag handle
                deskmenu_drag_ = true;
                deskmenu_offx_ = mx - deskmenu_x_;
                deskmenu_offy_ = my - deskmenu_y_;
                return;
            }
            activate_desk_menu(desk_menu_row_at(mx, my));
            return;
        }
        close_desk_menu();
        return;
    }

    if (menu_open_) {
        // The top-edge grip and the status sliders sit outside the row area and
        // are checked first, otherwise a click on them would close the menu.
        if (hit_menu_grip(mx, my)) {
            menu_wdrag_ = true;
            menu_wdrag_mx_ = mx;
            menu_wdrag_w0_ = menu_w_;
            return;
        }
        // The status column is a door into ctrlmenu, not a switch board.

        int ox = menu_origin_x(), oy = menu_origin_y();
        if (mx >= ox && mx < ox + menu_w_ && my >= oy && my < oy + kMenuH) {
            // The status column is a door into ctrlmenu: one row per page, the
            // same three the column paints in draw_menu_status_bar().
            if (mx >= ox + menu_list_w()) {
                int srow = (my - oy - kMenuStatusRowY) / kMenuStatusRowH;
                static const char* kPages[3] = {"system", "appearance", "network"};
                if (srow >= 0 && srow < 3) {
                    close_start_menu();
                    xapp_set_open_hint(kPages[srow]);
                    launch_app(XAPP_SETTINGS);
                }
                return;
            }
            int row = (my - oy - 86) / 30;
            if (row >= 0 && row < (int)menu_results_.size() && mx >= ox + 16 &&
                mx < ox + menu_list_w() - 16) {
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
            if (my <= top_h() + 25) message_box("重启系统", "已请求重启 XJ380");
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
        if (button == kMouseRight) {
            open_desk_menu(mx, my - desk_menu_h(), true);
            return;
        }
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
    if (getenv("XJGUI_EVENT_LOG")) {
        fprintf(stderr, "click %d,%d -> window %d", mx, my, id);
        if (id >= 0)
            for (auto& w : wins_)
                if (w.id == id)
                    fprintf(stderr, " (rect %d,%d %dx%d sheet %dx%d)", w.x, w.y, w.w, w.h,
                            w.sheet_w(), w.sheet_h());
        fprintf(stderr, " | stack:");
        for (auto& w : wins_)
            fprintf(stderr, " [id=%d \"%s\" %d,%d %dx%d]", w.id, w.title.c_str(), w.x, w.y, w.w,
                    w.h);
        fprintf(stderr, "\n");
    }
    if (id < 0) {
        if (panel_mode_) return;
        for (auto& ic : icons_) {
            if (mx >= ic.x && mx < ic.x + 110 && my >= ic.y && my < ic.y + 110) {
                if (ic.app >= 0) launch_app(ic.app);
                return;
            }
        }
        // Bare wallpaper: either button raises the desktop menu. The left
        // button gets it too because that menu doubles as the quick launcher.
        if (button == kMouseLeft || button == kMouseRight) open_desk_menu(mx, my, false);
        return;
    }

    // bring_to_front() moves the element to the back of wins_ (erase + push_back),
    // so a DesktopWindow* taken before it points at the wrong window — or at a
    // moved-from one. That made a click on one window drag a different one.
    bring_to_front(id);
    DesktopWindow* w = find(id);
    if (!w) return;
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
            w->h = scry_ - dock_h() - top_h() - XWM_PAD_Y;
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

        case EventType::Damaged:
            // Nothing to do but fall through to the repaint the loop performs:
            // the damage is already on screen.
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
            // Same reasoning as draw_cursor_now(): with an overlay the pointer
            // moves here, by one XMoveWindow, instead of waiting for the frame.
            if (platform_has_cursor_overlay()) platform_cursor(mx_, my_, (int)cursor_);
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

    // Adopt foreign windows (xterm &c.) instead of letting them pile up in the
    // top-left corner unmanaged. A failure here is not fatal: another window
    // manager may already own the screen, in which case its frames are the ones
    // on screen and XJGUI keeps drawing its own desktop underneath.
    // Reserve the panel strips so a maximized foreign window stops short of the
    // dock and the clock instead of painting over them.
    platform_set_work_area(panel_mode_ ? 0 : top_h(), panel_mode_ ? 0 : dock_h());
    const bool wm = platform_enable_wm();
    if (getenv("XJGUI_WM_LOG"))
        fprintf(stderr, "wm: %s\n", wm ? "managing foreign windows" : "not available (another WM?)");
    // The server draws its own arrow the instant the pointer moves; ours must
    // replace it, not chase it.
    // XFixes takes the server's arrow away display-wide; the per-window blank
    // cursor already set on our windows is the fallback.
    const bool hid = platform_hide_native_cursor();
    if (getenv("XJGUI_WM_LOG"))
        fprintf(stderr, "cursor: server pointer %s\n", hid ? "hidden (XFixes)" : "blanked per-window only");
    platform_cursor_hide();
    if (platform_has_cursor_overlay() && mx_ >= 0) platform_cursor(mx_, my_, (int)cursor_);

    // Event-driven redraw. The desktop used to re-render and re-upload the whole
    // screen every 16 ms whether or not anything had changed, which cost ~28% of
    // a core while sitting completely still. Nothing on this desktop animates by
    // itself: the only thing that changes with time is the clock, and it shows
    // hours and minutes. So:
    //   - an input event -> repaint (hover, drag, menu, typing)
    //   - an interaction in progress (window drag/resize, menu grip drag) -> keep
    //     painting so the frame follows the pointer smoothly
    //   - otherwise -> repaint on the next minute boundary only (one frame a
    //     minute, aligned so the clock never lags), or once a second while a
    //     message box is counting down
    //   - and when nothing repaints, Window::run() blocks in select() instead of
    //     spinning.
    uint64_t next_tick = 0;
    win_->run(
        [this, &next_tick](Window& w) {
            Event e;
            bool got_event = false;
            while (w.poll(e)) {
                on_event(e);
                got_event = true;
            }
            if (!running_) {
                w.close();
                return;
            }
            const uint64_t now = w.now_ms();
            const bool tick = now >= next_tick;
            const bool interacting = drag_id_ >= 0 || resize_id_ >= 0 || menu_wdrag_;
            if (!got_event && !tick && !interacting) {
                w.skip_present();  // nothing changed: no render, no upload
                return;
            }
            if (tick) {
                // Wake up exactly when the displayed HH:MM would change. now_ms()
                // is monotonic, so the deadline has to come from the wall clock's
                // seconds-of-minute, not from now_ms() % 60. A message box that is
                // counting down needs a one-second heartbeat instead.
                const time_t wall = time(nullptr);
                uint64_t to_minute = 1000ULL * (60ULL - (uint64_t)(wall % 60));
                if (config().clock.show_seconds) to_minute = 1000ULL;
                if (msg_timer_ > 0 && to_minute > 1000) to_minute = 1000;
                next_tick = now + to_minute + 30;  // +30 ms: land past the flip
            }

            render();
            // Bulk row copy. Both surfaces are RGBA8888, so this is a memcpy per
            // row instead of set_pixel/get_pixel per pixel (786k calls a frame
            // before, per surface, twice).
            Pixmap& c = w.canvas();
            const int ww = std::min(c.width, scrw_);
            const int hh = std::min(c.height, scry_);
            const size_t bytes = (size_t)ww * 4;
            for (int y = 0; y < hh; ++y)
                std::memcpy(c.row(y), screen_.row(y), bytes);
            w.mark_dirty();
        },
        16);
}

}  // namespace xjgui
