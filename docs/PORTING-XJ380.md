# 从 XJ380 移植 GUI 程序到 XJGUI

来源：`https://github.com/xingji-studio/XJ380`，基线提交 `4194341d`（2026-12-26 克隆，443 MB，含内核、XAPI 用户态、`/apps` 应用集）。

这份文档只谈桌面程序（`user/*` 下的 ELF 应用）如何搬到本仓库的 XJGUI 框架里，不谈内核、驱动、文件系统。

---

## 1. 两边是什么关系

XJ380 的应用是**独立进程**：自己 `xapi_CreateWindow` 拿一个窗口句柄，自己收消息（`SetMsgPrcor`），自己往窗口里画。XJGUI 的应用是**回调**：壳（`xdesktopcore`）负责开窗、画边框、派发事件，应用只拿到一块内容 `Pixmap` 和三个回调。

```
XJ380                                  XJGUI
─────────────────────────────────────  ─────────────────────────────────────
main() { xapi_CreateWindow(...)        const AppContent kContent[] = {
         SetMsgPrcor(h, msg_proc);       {XAPP_CALC, calc_draw, calc_key, calc_click},
         draw(); xapi_RefreshWindow(); }
         for(;;) xapi_Sleep(1); }      void calc_draw(Pixmap&)   // 内容矩形
                                       void calc_key(int,int)    // 键码 = X keysym
MSG_LBUTTON -> (h, x, y)               void calc_click(x, y, button)  // 内容坐标
MSG_CHAR/SPCHAR -> (scan, ch)          calc_key()：键码即字符本身
MSG_RESIZE -> 重画                    draw 回调被换一块尺寸不同的 Pixmap
```

**好处**：同一份应用代码既能被桌面托管（`apps/<name>/<name>.cpp` + 注册进 `kContent`），也能单独跑（`apps/<name>/main.cpp` → `run_standalone`），行为一致。

## 2. API 对照

| x3api / XAPI | XJGUI 对应 | 备注 |
|---|---|---|
| `xapi_DrawRect(h, x1, y1, x2, y2, c, true)` | `xjgui::kfill_rect(c, x1, y1, x2, y2, col)` | **闭区间**，坐标可 1:1 抄 |
| `xapi_DrawRect(..., false)` | `xjgui::kframe_rect(...)` | 同上 |
| `xapi_DrawLine` | `xjgui::line` | 端点含两端 |
| `xapi_DrawTextTop(h, x, y, s, size, c)` | `font->render_text(px, x, y, s, col, size)` / `xjapp::tx` | size 语义一致（像素高） |
| `xapi_MeasureText` | `font->measure(s, size)` / `xjapp::tw` | |
| `0xRRGGBBAA` 颜色字面量 | `kcolor(0xRRGGBBAA)` | **必须包**，`Pixmap` 内存序是 `0xAABBGGRR` |
| `xapi_RefreshWindow` | 无 | 回调返回后壳自己 present |
| `xapi_Sleep(1)` 自旋 | 无 | 事件驱动，空闲不重绘 |
| `xapi_SetWindowTitle` / `SetIcon` | `AppInfo{title, icon}`（`src/apps.cpp`） | 由壳负责 |
| `xapi_PrintPicture` / `CaptureScreen` | `xjgui::load_png` / `blend_png` / `write_png` | |
| `xapi_GetTaskList` / `GetSystemStats` | 无对应，读 `/proc` | taskmgr 的主要移植工作量 |
| `xapi_Translate`（i18n） | 内置单语字符串 | XJGUI 目前不做多语言 |

## 3. 现状对照（XJ380 桌面程序 → XJGUI）

| XJ380 程序 | 源码 | 语言 / 行数 | XJGUI 状态 |
|---|---|---|---|
| `calc` 计算器 | `user/calc/calc.rs` | Rust 505 | ✅ **已移植**（本文档的样板，`apps/calc/`） |
| `texter` 文本编辑器 | `user/texter` | C++ 1055 | ✅ 已有 `apps/texter`（更早就存在） |
| `fmanager` 文件资源管理器 | `user/fmanager` | C++ 2551 | ✅ 已有 `apps/filemanager` |
| `ctrlmenu` 系统设置 | `user/ctrlmenu` | C++ 4091 | ✅ 已有 `apps/settings`（重写为 4 页，未 1:1） |
| `shell` 终端 | `user/shell` | — | ✅ 已有 `apps/terminal`（自有终端仿真） |
| `dock` / `desktop` | `user/dock`, `user/desktop` | C++ 800 / 2180 | ✅ 已有 `xdesktop-dock` / `xdesktopcore` |
| `taskmgr` 任务管理器 | `user/taskmgr/taskmgr.cpp` | C++ 808 | ⬜ 待移植（P0） |
| `xjver` 关于 XJ380 | `user/xjver/xjver.rs` | Rust 268 | ⬜ 待移植（P0，最短） |
| `picturer` 图片查看器 | `user/picturer` | C++ 993 | ⬜ 待移植（P0） |
| `calendar` 日历 | `user/calendar` | C++ 294 | ⬜ 待移植（P1） |
| `alarmclock` 闹钟 + 秒表 | `user/alarmclock` | C++ 810 | ⬜ 待移植（P1，需定时器） |
| `snippingtool` 截图 | `user/snippingtool` | C++ 416 | ⬜ 待移植（P1，需全屏抓取） |
| `filedlg` 文件对话框 | `user/filedlg` | C++ 438 | ⬜ 可作为公共组件先移植（texter/fmanager 复用） |
| `gallery` 图库 | `user/gallery` | C++ 2898 | ⬜ P2（依赖图片解码 + 缩略图缓存） |
| `xarchive` 压缩管理器 | `user/xarchive` | C++ 3469 | ⬜ P2（依赖解压后端，Linux 上应走 libarchive/命令行） |
| `nut` ？ | `user/nut` | C++ 538 | ⬜ 待确认用途 |
| `browser` 浏览器 | `user/browser` | 未见源码 | ⛔ 不在移植范围（需要完整的 HTML/网络栈） |
| `installer` / `login` / `netcfg` | `user/*` | C++ 1325 / 819 | ⛔ 系统级（装系统、登录、配网），XJGUI 不做 |

XJGUI 侧的 `XApp` 枚举（`include/xjgui/apps.h`）已经预留了 `XAPP_PROCESS`、`XAPP_ABOUT`、`XAPP_PICTURER`、`XAPP_CALC`、`XAPP_BROWSER` 五个 id，只是没有 content 提供者，所以开始菜单能显示、点了没反应。移植就是**给这些 id 补上 `AppContent`**。

## 4. 移植配方（已用 calc 跑通）

1. **抄几何、抄颜色、抄状态机。** 坐标、`0xRRGGBBAA`、运算逻辑全部照抄，只把 `xapi_DrawRect` 换成 `kfill_rect/kframe_rect`、`xapi_DrawTextTop` 换成 `xjapp::tx`。
2. **按下标 1:1 建命中表。** `calc.rs` 的 `BUTTONS` 常量表原样搬成 `kHits[]`，`button_id_at` 变成线性扫描。
3. **键码不是 ASCII。** XJGUI 的 `Event::key` 是 X keysym（`include/xjgui/event.h` 有 `KEY_ENTER/KEY_BACKSPACE/KEY_ESC`），XJ380 的 `MSG_CHAR` 直接给字符。ASCII 部分一致，特殊键要按 keysym 判断。
4. **固定尺寸布局要缩放。** 桌面会按屏幕把窗口尺寸从 1280×768 基线缩放（`xapp_default_size`），所以按 380×480 手写的布局在小屏上会被压到 320×420。做法：先把布局画进 380×480 的离屏 `Pixmap`，再 `resize_png` 到内容矩形；命中测试反向缩放 `x * CW / width`。**不要**给每个坐标手乘系数。
5. **注册。** `apps/common/xjgui_app.h` 加三个声明 → `apps/common/app_shell.cpp` 的 `kContent[]` 加一行 → `apps/CMakeLists.txt` 加 `.cpp` 与 `xjgui_app(xdesktop-<name> <name>/main.cpp)` → `apps/<name>/main.cpp` 一行 `run_standalone`。
6. **两种运行方式都要截图验收**：`./build/apps/xdesktop-<name>`（独立窗口）和 `xdesktopcore --menu --png`（开始菜单里能点）。

calc 的验收结果（Xvfb 1024×768×24）：鼠标 `7 + 5 =` → `12`；键盘 `9 * 9 =` → `81`。

## 5. 分批路线

**P0（纯绘制，无新依赖，1 个应用 = 半天）**
- `xjver` → `XAPP_ABOUT`：静态文本 + 版本号，最短的一块，用来验证"给预留 id 补 content"这条路。
- `picturer` → `XAPP_PICTURER`：`load_png` + `blend_png` 已经够用；缩放/适应窗口用 `resize_png`。
- `taskmgr` → `XAPP_PROCESS`：绘制部分可 1:1 抄，数据源换成 Linux `/proc/stat`、`/proc/meminfo`、`/proc/<pid>/stat`；XJ380 的 `xapi_GetTaskList` 语义按 `/proc` 重建一张进程表。这是第一个"数据源要换"的样板，值得先做。

**P1（需要一点系统能力）**
- `calendar`：纯日期计算，无依赖。
- `alarmclock`：需要一个 500 ms 的定时回调。XJGUI 目前是事件驱动 + 整分 tick（`Desktop::run`），要么给 app 加 `tick` 回调，要么在 `draw` 里按 `now_ms()` 计算——后者不改框架，先走后者。
- `snippingtool`：需要抓全屏。X11 后端可以直接 `XGetImage(root)` 拿一帧，再交给选择框；无合成器的裸服务器也能用。
- `filedlg`：作为公共组件（`apps/common/filedlg.cpp`），texter 已经在用类似逻辑，应该合并成一份。

**P2（重依赖）**
- `gallery`：缩略图缓存 + 目录扫描，和 `fmanager` 共用列表控件。
- `xarchive`：解压后端在 Linux 上直接调 `libarchive`/`tar`/`unzip`，不要移植 XJ380 的解析器。

## 6. 坑清单（都已踩过）

1. `kcolor()` 必须包。忘了包，白底会变成粉色（`0xffffffff` 恰好等价，所以只有浅灰/蓝会暴露）。
2. `kfill_rect/kframe_rect` 的角点是**闭区间**，和 `xapi_DrawRect` 一致；用 `fill_rect`（宽高语义）会让整张布局偏移 1 px，密集网格里看得出来。
3. `Pixmap` 是 RGBA8888、直通 alpha；窗口内容不透明时 alpha 要给 `0xff`。
4. `Event::key` 是 keysym 不是 ASCII；`'='`、`'*'`、`'+'` 这些在 keysym 里就是 ASCII 本身，但 Enter/Backspace/Esc 必须用 `KEY_*`。
5. 固定像素布局在小屏会被缩小（见前面第 4 步），别假设内容矩形就等于设计尺寸。
6. Rust 源（`calc.rs`、`xjver.rs`）没有 C++ 版本可抄，但业务逻辑简单，直接读 Rust 重写成 C++ 比接一套 Rust 工具链便宜。
7. XJ380 的 `xapi_Translate` i18n 表在 `translations/`，XJGUI 目前单语；移植时直接写中文字符串，不要引 i18n 间接层。
8. 别照抄 `xapi_Sleep(1)` 主循环——XJGUI 回调模式下没有主循环，画完就返回。

## 7. 验收标准

一个 app 算"移植完成"要同时满足：

- `./build/apps/xdesktop-<name>` 独立运行、窗口能开、能画、能响应键鼠；
- 开始菜单里点得开（`xdesktopcore --menu --png` 能看到、能通过 `xapp_open` 打开）；
- 空闲 CPU ≈ 0（XJGUI 事件驱动，不重绘就不耗 CPU；`/proc/<pid>/stat` 实测）；
- 至少一条自动化的数值断言（例如 calc 的 `7+5=12`、`9*9=81`），证明不是"看起来像"。
