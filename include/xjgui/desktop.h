// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/window.h"
#include "xjgui/font.h"
#include "xjgui/pixmap.h"
#include "xjgui/cursor.h"
#include "xjgui/theme.h"

#include <vector>
#include <string>
#include <functional>

namespace xjgui {

// An application paints its own content; the desktop environment never looks
// inside the content rectangle.
using WindowDraw = std::function<void(Pixmap& content)>;
using WindowKey = std::function<void(int key, int mods)>;
using WindowClick = std::function<void(int x, int y, int button)>;  // content-local

// A managed client window, faithful to the kernel WINDOWLS + sheet model. The
// window owns an offscreen `sheet` Pixmap (w+24 x h+47) carrying its chrome and
// a `content` Pixmap (w x h) the application paints. The desktop composites the
// sheet onto the screen at (x, y) — that position is the ONLY thing the shell
// decides for an application.
struct DesktopWindow {
    int id = 0;
    std::string title;
    int x = 0, y = 0;  // screen position of the sheet's top-left
    int w = 0, h = 0;  // CONTENT size (the sheet is w+24 x h+47)
    int sheet_w() const { return w + XWM_PAD_X; }
    int sheet_h() const { return h + XWM_PAD_Y; }

    bool visible = true;
    bool minimized = false;
    bool can_maximize = true;
    bool is_maximized = false;
    int restore_x = 0, restore_y = 0, restore_w = 0, restore_h = 0;

    std::string icon;  // resources/icons/<icon>.png, used by the dock
    Pixmap content;
    Pixmap sheet;
    bool chrome_ready = false;  // sheet already carries chrome for this size

    WindowDraw on_draw;
    WindowKey on_key;
    WindowClick on_click;

    int content_x() const { return x + XWM_BORDER; }
    int content_y() const { return y + XWM_TITLE_H; }
};

// Desktop icons on the wallpaper, mirroring user/desktop/desktop.cpp:
// grid origin (20, 30), cell 110x110, artwork 74x74, caption size 11 white on
// a one-pixel black shadow.
struct DesktopIcon {
    std::string label;
    std::string icon;
    int app = -1;
    int x = 0, y = 0;
};

// The XJ380 desktop environment.
//
// Scope, deliberately narrow (this is a window manager, not an app toolkit):
//   * window drawing  — chrome, z-order, drag, resize, minimize, maximize, and
//                       the window POSITION handed to each application;
//   * the start menu  — a replica of user/launcher/launcher.rs, the piece the
//                       whole shell revolves around;
//   * the shell furniture the two live in: wallpaper, desktop icon grid, top
//                       shortcut bar and the bottom dock.
// Everything an application shows is drawn by the application itself through
// its WindowDraw callback. There is no login window: session start-up belongs
// to the display manager (LightDM); see apps/login for the XJ380 greeter style.
class Desktop {
public:
    explicit Desktop(const WindowConfig& cfg);
    Desktop(int w, int h);  // offscreen (headless render / screenshot) target
    ~Desktop();

    // Create a window and return its id. The desktop picks nothing but the
    // frame; `draw` fills the content Pixmap every frame.
    int add_window(const char* title, int x, int y, int w, int h, const char* icon,
                   WindowDraw draw, WindowKey key = nullptr, bool can_max = true);
    void close_window(int id);
    void minimize_window(int id, bool v);
    void set_window_click(int id, WindowClick fn);
    DesktopWindow* window(int id) { return find(id); }

    // Cascade position for the next application window, so an app never has to
    // care where it lands.
    void next_window_position(int w, int h, int* out_x, int* out_y);

    void run();  // live loop until quit
    bool running() const { return running_; }
    void quit() { running_ = false; }

    // Render one frame offscreen and return it.
    const Pixmap& snapshot(int mx = -1, int my = -1, CursorShape cur = CursorShape::Arrow);

    void set_font(const Font* f);
    void set_resource_root(const char* root);

    // Grow/shrink the desktop surface, driven by EventType::Resize.
    void resize_screen(int w, int h);

    int width() const { return scrw_; }
    int height() const { return scry_; }

    // Transient toast, drawn where the kernel dock draws its message box.
    void message_box(const char* title, const char* body);

    // Start menu (the launcher replica).
    void open_start_menu();
    void close_start_menu();
    bool start_menu_open() const { return menu_open_; }

    // Start-menu width. The menu carries a status column on its right edge and
    // can be widened by dragging its top edge, so the width is session state
    // rather than the launcher's fixed WINDOW_WIDTH.
    void set_menu_width(int w);
    int menu_width() const { return menu_w_; }

    // The desktop context menu, opened by clicking the wallpaper with either
    // button. `dock_variant` opens the shorter menu the dock shows on a
    // right-click. The menu can be dragged around by its title strip.
    void open_desk_menu(int x, int y, bool dock_variant);
    void close_desk_menu();
    bool desk_menu_open() const { return deskmenu_open_; }

    // Show only the shell furniture (top bar + dock + start menu) on a
    // transparent background. Used by the standalone `xdesktop-dock` panel,
    // whose whole reason to exist is the dock — so this implies dock_builtin_.
    void set_panel_mode(bool v) {
        panel_mode_ = v;
        if (v) dock_builtin_ = true;
    }

    // Does this binary own the top shortcut bar and the bottom dock at all?
    // `xdesktopcore` says no by default because the dock is a separate binary;
    // the bottom-left start hot corner stays live either way. This is a role
    // flag, not a user preference — it is deliberately NOT persisted.
    void set_dock_builtin(bool v) { dock_builtin_ = v; }

    // Whether the dock furniture is on screen right now: this binary owns a
    // dock AND the user has not hidden it. The user half lives in the session
    // settings, so 系统设置 and the dock's own context menu drive one switch.
    void set_dock_visible(bool v);
    bool dock_visible() const;

private:
    // One row of the start menu. `action` >= 0 is an XApp id; negatives are
    // shell commands (power:reboot / power:shutdown / refresh).
    struct MenuItem {
        const char* title;
        const char* subtitle;
        const char* kind;     // 应用 / 设置 / 命令
        const char* icon;     // resources/icons/<icon>.png, empty => power glyph
        const char* keywords; // ASCII search keys, copied from launcher.rs
        int action;
    };
    enum : int {
        ACT_REBOOT = -1,
        ACT_SHUTDOWN = -2,
        ACT_REFRESH = -3,
        ACT_DISPLAY_SETTINGS = -4,   // 系统设置, opened on its 显示 page
        ACT_WALLPAPER_SETTINGS = -5, // 系统设置, opened on its 桌面与壁纸 page
        ACT_IMPORT_WALLPAPER = -6,   // ... with the picture browser already open
        ACT_TOGGLE_DOCK = -7,
    };

    // One row of the desktop context menu. A null title draws a separator.
    struct DeskMenuItem {
        const char* title;
        const char* icon;
        int action;
    };

    static const MenuItem* menu_entries(int* count);
    void rebuild_menu_results();
    void activate_menu_item(int index);
    int menu_origin_x() const;
    int menu_origin_y() const;
    int menu_list_w() const;  // menu width minus the status column

    const DeskMenuItem* desk_menu_items(int* count) const;
    int desk_menu_w() const;
    int desk_menu_h() const;
    int desk_menu_row_at(int mx, int my) const;  // -1 when outside a row
    void activate_desk_menu(int row);
    void open_settings_page(const char* hint);

    void init_common(int w, int h);
    void build_desktop_icons();
    void launch_app(int app);

    DesktopWindow* find(int id);
    int index_of(int id);
    void bring_to_front(int id);

    void render();
    void composite_window(DesktopWindow& win);
    void draw_wallpaper();
    void draw_desktop_icons();
    void draw_top_bar();
    void draw_bottom_dock();
    void draw_dock_items();
    void draw_start_menu();
    void draw_menu_status_bar(Pixmap& panel);
    void draw_menu_grip();
    void draw_power_menu();
    void draw_desk_menu();
    void draw_message_box();
    void draw_dim_overlay();
    void draw_cursor_now();

    void on_event(const Event& e);
    void handle_click(int mx, int my, int button);
    void handle_key(int key, int mods);
    bool hit_topbar(int mx, int my) const;
    bool hit_dock(int mx, int my) const;
    bool hit_start_button(int mx, int my) const;
    bool hit_menu_grip(int mx, int my) const;
    int hit_menu_slider(int mx, int my) const;  // 0 none, 1 volume, 2 brightness
    void drag_menu_slider(int which, int mx);
    int window_at(int mx, int my) const;

    // Shell furniture geometry. These come from og.json (config.h) rather than
    // from literals, so 系统设置 / a hand-edited file can resize the bars without
    // every hit test having to be found again: dock_h()/top_h() are the heights,
    // dock_w() the dock's width including its diagonal ramp.
    int dock_h() const;
    int dock_w() const;
    int top_h() const;
    int dock_icon_top() const;  // first pixel row of a 64px dock icon
    int topbar_x1() const;
    int topbar_x2() const;

    static const int kMenuListW = 720;  // launcher.rs WINDOW_WIDTH
    static const int kMenuH = 430;      // launcher.rs WINDOW_HEIGHT
    static const int kMenuRows = 10;    // launcher.rs MAX_RESULTS
    static const int kStatusW = 184;    // right-hand status column
    static const int kMenuMinW = 520;
    static const int kMenuMaxW = 1680;

    bool offscreen_ = false;
    bool panel_mode_ = false;
    bool dock_builtin_ = false;
    Window* win_ = nullptr;
    Pixmap screen_;
    int scrw_ = 0, scry_ = 0;

    std::vector<DesktopWindow> wins_;  // z-order, back -> front
    std::vector<DesktopIcon> icons_;
    int next_id_ = 1;
    int focus_ = -1;
    int cascade_ = 0;

    int drag_id_ = -1, drag_offx_ = 0, drag_offy_ = 0;
    int resize_id_ = -1, resize_edge_ = 0;  // 1 = right, 2 = bottom, 3 = corner
    int res_start_w_ = 0, res_start_h_ = 0, res_start_mx_ = 0, res_start_my_ = 0;

    int mx_ = -1, my_ = -1;
    CursorShape cursor_ = CursorShape::Arrow;
    bool running_ = true;

    const Font* font_ = nullptr;

    bool menu_open_ = false;
    bool power_open_ = false;
    std::string menu_query_;
    int menu_sel_ = 0;
    std::vector<int> menu_results_;  // indices into menu_entries()
    std::string menu_status_;

    // Start-menu width plus the two live interactions on it: the top-edge grip
    // that resizes it and the status column's volume / brightness sliders.
    int menu_w_ = kMenuListW + kStatusW;
    bool menu_grip_hover_ = false;
    bool menu_wdrag_ = false;
    int menu_wdrag_mx_ = 0, menu_wdrag_w0_ = 0;
    int menu_slider_drag_ = 0;  // 0 none, 1 volume, 2 brightness

    // Desktop / dock context menu.
    bool deskmenu_open_ = false;
    bool deskmenu_dock_ = false;
    int deskmenu_x_ = 0, deskmenu_y_ = 0;
    int deskmenu_sel_ = -1;
    bool deskmenu_drag_ = false;
    int deskmenu_offx_ = 0, deskmenu_offy_ = 0;

    int msg_timer_ = 0;
    std::string msg_title_, msg_body_;
};

}  // namespace xjgui
