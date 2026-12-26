// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

// og.json: the desktop's configuration file, plus the small JSON reader it
// needs. No dependency: the framework already refuses to require anything the
// base system does not ship, and a 300-line reader that reports line numbers is
// better than a build dependency that has to be vendored.

#include "xjgui/config.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>

namespace xjgui {

namespace {

// --------------------------------------------------------------------------
// A JSON value. Objects keep insertion order (a config file read back should
// look like the file), arrays are plain vectors.
// --------------------------------------------------------------------------
struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;

    const JVal* get(const char* key) const {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

struct Parser {
    const char* p;
    const char* begin;
    int line = 1;
    std::string err;

    bool fail(const char* msg) {
        if (err.empty()) {
            char buf[256];
            std::snprintf(buf, sizeof(buf), "line %d: %s", line, msg);
            err = buf;
        }
        return false;
    }

    void skip() {
        for (;;) {
            while (*p && (unsigned char)*p <= ' ') {
                if (*p == '\n') ++line;
                ++p;
            }
            if (p[0] == '/' && p[1] == '/') {
                while (*p && *p != '\n') ++p;
                continue;
            }
            if (p[0] == '/' && p[1] == '*') {
                p += 2;
                while (*p && !(p[0] == '*' && p[1] == '/')) {
                    if (*p == '\n') ++line;
                    ++p;
                }
                if (*p) p += 2;
                continue;
            }
            break;
        }
    }

    bool parse(JVal& out) {
        skip();
        if (!*p) return fail("unexpected end of file");
        switch (*p) {
            case '{': return parse_obj(out);
            case '[': return parse_arr(out);
            case '"': out.type = JVal::Str; return parse_str(out.str);
            case 't':
                if (std::strncmp(p, "true", 4) == 0) { p += 4; out.type = JVal::Bool; out.b = true; return true; }
                return fail("expected 'true'");
            case 'f':
                if (std::strncmp(p, "false", 5) == 0) { p += 5; out.type = JVal::Bool; out.b = false; return true; }
                return fail("expected 'false'");
            case 'n':
                if (std::strncmp(p, "null", 4) == 0) { p += 4; out.type = JVal::Null; return true; }
                return fail("expected 'null'");
            default: return parse_num(out);
        }
    }

    bool parse_num(JVal& out) {
        char* end = nullptr;
        double v = std::strtod(p, &end);
        if (end == p) return fail("expected a value");
        p = end;
        out.type = JVal::Num;
        out.num = v;
        return true;
    }

    bool parse_str(std::string& out) {
        ++p;  // opening quote
        out.clear();
        while (*p && *p != '"') {
            if (*p == '\\') {
                ++p;
                switch (*p) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u': {
                        unsigned cp = 0;
                        if (std::sscanf(p + 1, "%4x", &cp) != 1) return fail("bad \\u escape");
                        p += 4;
                        // Encode as UTF-8; the shell only needs BMP (CJK + symbols).
                        if (cp < 0x80) {
                            out += (char)cp;
                        } else if (cp < 0x800) {
                            out += (char)(0xC0 | (cp >> 6));
                            out += (char)(0x80 | (cp & 0x3F));
                        } else {
                            out += (char)(0xE0 | (cp >> 12));
                            out += (char)(0x80 | ((cp >> 6) & 0x3F));
                            out += (char)(0x80 | (cp & 0x3F));
                        }
                        break;
                    }
                    default: return fail("bad escape");
                }
                ++p;
                continue;
            }
            if (*p == '\n') return fail("newline inside a string");
            out += *p++;
        }
        if (*p != '"') return fail("unterminated string");
        ++p;
        return true;
    }

    bool parse_arr(JVal& out) {
        out.type = JVal::Arr;
        ++p;
        skip();
        if (*p == ']') { ++p; return true; }
        for (;;) {
            JVal v;
            if (!parse(v)) return false;
            out.arr.push_back(std::move(v));
            skip();
            if (*p == ',') {
                ++p;
                skip();
                if (*p == ']') { ++p; return true; }  // trailing comma: tolerated
                continue;
            }
            if (*p == ']') { ++p; return true; }
            return fail("expected ',' or ']'");
        }
    }

    bool parse_obj(JVal& out) {
        out.type = JVal::Obj;
        ++p;
        skip();
        if (*p == '}') { ++p; return true; }
        for (;;) {
            skip();
            if (*p != '"') return fail("expected a key");
            std::string key;
            if (!parse_str(key)) return false;
            skip();
            if (*p != ':') return fail("expected ':'");
            ++p;
            JVal v;
            if (!parse(v)) return false;
            out.obj.emplace_back(key, std::move(v));
            skip();
            if (*p == ',') {
                ++p;
                skip();
                if (*p == '}') { ++p; return true; }
                continue;
            }
            if (*p == '}') { ++p; return true; }
            return fail("expected ',' or '}'");
        }
    }
};

// --------------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------------
OgConfig* g_cfg = nullptr;
int g_generation = 0;

OgConfig& cfg() {
    if (!g_cfg) {
        g_cfg = new OgConfig();
        config_load(nullptr);
    }
    return *g_cfg;
}

std::string env_or(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : fallback;
}

std::string expand_home(const std::string& p) {
    if (p.size() >= 2 && p[0] == '~' && p[1] == '/')
        return env_or("HOME", ".") + p.substr(1);
    return p;
}

std::string dir_of(const std::string& path) {
    size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

void make_dirs(const std::string& path) {
    std::string cur;
    for (char c : path) {
        cur += c;
        if (c == '/' && cur.size() > 1) ::mkdir(cur.c_str(), 0755);
    }
    if (!cur.empty()) ::mkdir(cur.c_str(), 0755);
}

bool file_exists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

struct Ctx {
    OgConfig& c;
    std::vector<std::string>& warn;
    void note(const char* fmt, const char* key, const char* detail = "") {
        char buf[512];
        std::snprintf(buf, sizeof(buf), fmt, key, detail);
        warn.push_back(buf);
    }
    void wrong_type(const char* key, const char* want) {
        char buf[512];
        std::snprintf(buf, sizeof(buf), "%s: expected %s", key, want);
        warn.push_back(buf);
    }
};

// Walk an object's keys so a typo is reported instead of ignored.
void check_keys(const JVal& obj, const char* prefix, const char* const* allowed, int n, Ctx& ctx) {
    for (const auto& kv : obj.obj) {
        bool ok = false;
        for (int i = 0; i < n; ++i)
            if (kv.first == allowed[i]) { ok = true; break; }
        if (!ok) {
            char buf[512];
            std::snprintf(buf, sizeof(buf), "%s%s: unknown key (ignored)", prefix, kv.first.c_str());
            ctx.warn.push_back(buf);
        }
    }
}

bool as_number(const JVal* v, double* out, const char* key, Ctx& ctx) {
    if (!v) return false;
    if (v->type != JVal::Num) { ctx.wrong_type(key, "a number"); return false; }
    *out = v->num;
    return true;
}

bool as_bool(const JVal* v, bool* out, const char* key, Ctx& ctx) {
    if (!v) return false;
    if (v->type != JVal::Bool) { ctx.wrong_type(key, "true or false"); return false; }
    *out = v->b;
    return true;
}

bool as_string(const JVal* v, std::string* out, const char* key, Ctx& ctx) {
    if (!v) return false;
    if (v->type != JVal::Str) { ctx.wrong_type(key, "a string"); return false; }
    *out = v->str;
    return true;
}

bool parse_color(const std::string& s, uint32_t* out) {
    std::string h = s;
    if (!h.empty() && h[0] == '#') h.erase(0, 1);
    for (char& ch : h) ch = (char)std::tolower((unsigned char)ch);
    if (h.size() == 3) h = {h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6) return false;
    uint32_t v = 0;
    for (char ch : h) {
        int d;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else return false;
        v = v * 16 + (uint32_t)d;
    }
    *out = v;
    return true;
}

// 0 < n <= 1 -> fraction of `total`; n > 1 -> pixels. `fallback` when n < 0.
int resolve_span(double n, int total, double fallback_frac) {
    double frac = n < 0 ? fallback_frac : (n <= 1.0 ? n : (double)n / (double)total);
    if (frac <= 0.05) frac = 0.05;
    if (frac > 1.0) frac = 1.0;
    return (int)std::lround(frac * total);
}

void load_panel(const JVal* v, Ctx& ctx) {
    if (!v) return;
    if (v->type != JVal::Obj) { ctx.wrong_type("panel", "an object"); return; }
    static const char* const kAllowed[] = {"mode", "opacity", "color", "dock_height",
                                           "dock_width", "top_height", "top_width",
                                           "icon_size", "slot"};
    check_keys(*v, "panel.", kAllowed, (int)(sizeof(kAllowed) / sizeof(kAllowed[0])), ctx);

    PanelConfig& p = ctx.c.panel;
    std::string mode;
    if (as_string(v->get("mode"), &mode, "panel.mode", ctx)) {
        if (mode == "auto") p.mode = PanelMode::Auto;
        else if (mode == "builtin" || mode == "in-process") p.mode = PanelMode::Builtin;
        else if (mode == "external" || mode == "dock") p.mode = PanelMode::External;
        else ctx.warn.push_back("panel.mode: expected \"auto\", \"builtin\" or \"external\"");
    }
    double d = 0;
    if (as_number(v->get("opacity"), &d, "panel.opacity", ctx)) {
        if (d > 1.0) d /= 100.0;  // "49" reads as 49 %
        if (d < 0.0 || d > 1.0) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "panel.opacity: %g is outside 0..1, clamped", d);
            ctx.warn.push_back(buf);
            d = d < 0 ? 0 : 1;
        }
        p.opacity = d;
    }
    std::string col;
    if (as_string(v->get("color"), &col, "panel.color", ctx)) {
        if (!parse_color(col, &p.color))
            ctx.warn.push_back("panel.color: expected \"#rrggbb\" (or \"#rgb\")");
    }
    if (as_number(v->get("dock_height"), &d, "panel.dock_height", ctx))
        p.dock_height = (int)std::lround(d < 20 ? 20 : (d > 200 ? 200 : d));
    if (as_number(v->get("top_height"), &d, "panel.top_height", ctx))
        p.top_height = (int)std::lround(d < 16 ? 16 : (d > 120 ? 120 : d));
    if (as_number(v->get("dock_width"), &d, "panel.dock_width", ctx)) p.dock_width = d;
    if (as_number(v->get("top_width"), &d, "panel.top_width", ctx)) p.top_width = d;
    if (as_number(v->get("icon_size"), &d, "panel.icon_size", ctx))
        p.icon_size = (int)std::lround(d < 24 ? 24 : (d > 96 ? 96 : d));
    if (as_number(v->get("slot"), &d, "panel.slot", ctx)) {
        p.slot = (int)std::lround(d < 40 ? 40 : (d > 200 ? 200 : d));
        if (p.slot < p.icon_size + 8) p.slot = p.icon_size + 8;
    }
    if (p.slot < p.icon_size + 8) p.slot = p.icon_size + 8;
}

void load_clock(const JVal* v, Ctx& ctx) {
    if (!v) return;
    if (v->type != JVal::Obj) { ctx.wrong_type("clock", "an object"); return; }
    static const char* const kAllowed[] = {"format", "seconds"};
    check_keys(*v, "clock.", kAllowed, 2, ctx);

    ClockConfig& c = ctx.c.clock;
    std::string fmt;
    if (as_string(v->get("format"), &fmt, "clock.format", ctx) && !fmt.empty()) {
        // A stray "%" aborts strftime's output on some libcs; reject rather than
        // render an empty clock.
        int pct = 0;
        for (size_t i = 0; i < fmt.size(); ++i)
            if (fmt[i] == '%') ++pct;
        if (pct == 0) {
            ctx.warn.push_back("clock.format: no '%' directive, showing it verbatim");
        }
        c.format = fmt;
    }
    bool sec = false;
    if (as_bool(v->get("seconds"), &sec, "clock.seconds", ctx)) c.show_seconds = sec;
    // %S / %T imply a per-second repaint: a clock that only moves once a minute
    // would show a frozen second.
    if (c.format.find("%S") != std::string::npos || c.format.find("%T") != std::string::npos ||
        c.format.find("%c") != std::string::npos || c.format.find("%X") != std::string::npos)
        c.show_seconds = true;
}

void load_startup(const JVal* v, Ctx& ctx) {
    if (!v) return;
    if (v->type != JVal::Obj) { ctx.wrong_type("startup", "an object"); return; }
    static const char* const kAllowed[] = {"core_apps", "commands"};
    check_keys(*v, "startup.", kAllowed, 2, ctx);

    StartupConfig& s = ctx.c.startup;
    bool core = true;
    if (as_bool(v->get("core_apps"), &core, "startup.core_apps", ctx)) s.core_apps = core;
    const JVal* cmds = v->get("commands");
    if (cmds) {
        if (cmds->type != JVal::Arr) {
            ctx.wrong_type("startup.commands", "an array of strings");
        } else {
            s.commands.clear();
            for (const JVal& item : cmds->arr) {
                if (item.type != JVal::Str) {
                    ctx.warn.push_back("startup.commands: skipping a non-string entry");
                    continue;
                }
                if (!item.str.empty()) s.commands.push_back(item.str);
            }
        }
    }
}

void apply_document(const JVal& root, OgConfig& c) {
    Ctx ctx{c, c.warnings};
    if (root.type != JVal::Obj) {
        c.warnings.push_back("top level: expected an object");
        return;
    }
    static const char* const kAllowed[] = {"panel", "clock", "startup", "wallpaper"};
    check_keys(root, "", kAllowed, (int)(sizeof(kAllowed) / sizeof(kAllowed[0])), ctx);

    load_panel(root.get("panel"), ctx);
    load_clock(root.get("clock"), ctx);
    load_startup(root.get("startup"), ctx);

    std::string wp;
    if (as_string(root.get("wallpaper"), &wp, "wallpaper", ctx)) {
        c.wallpaper = wp.empty() ? "" : expand_home(wp);
        if (!c.wallpaper.empty() && !file_exists(c.wallpaper)) {
            char buf[512];
            std::snprintf(buf, sizeof(buf), "wallpaper: %s does not exist, keeping the current one",
                          c.wallpaper.c_str());
            c.warnings.push_back(buf);
            c.wallpaper.clear();
        }
    }
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default:
                if ((unsigned char)ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)ch);
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    return out;
}

}  // namespace

// --------------------------------------------------------------------------
// Public API
// --------------------------------------------------------------------------

std::string config_default_path() {
    const char* forced = std::getenv("XJGUI_CONFIG");
    if (forced && *forced) return forced;
    return env_or("XDG_CONFIG_HOME", env_or("HOME", ".") + "/.config") + "/openglass/og.json";
}

int config_generation() { return g_generation; }

const OgConfig& config() { return cfg(); }

bool config_load(const char* path) {
    if (!g_cfg) g_cfg = new OgConfig();
    OgConfig& c = *g_cfg;

    // Start from the compiled-in defaults every time: reloading must be a
    // function of the file, not of its own history.
    OgConfig fresh;
    c = fresh;

    std::string p = (path && *path) ? expand_home(path) : config_default_path();
    c.source = p;

    std::FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) {
        ++g_generation;
        return false;  // no file: defaults, no complaint (that is the normal case)
    }
    std::string text;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
    std::fclose(f);

    Parser ps;
    ps.begin = text.c_str();
    ps.p = text.c_str();
    JVal root;
    if (!ps.parse(root)) {
        char msg[512];
        std::snprintf(msg, sizeof(msg), "%s: %s — keeping the defaults", p.c_str(), ps.err.c_str());
        c.warnings.push_back(msg);
        c.parsed = false;
        ++g_generation;
        return false;
    }
    apply_document(root, c);
    c.parsed = true;
    ++g_generation;
    return true;
}

std::string config_dump_json() {
    const OgConfig& c = config();
    char buf[1024];
    std::string out = "{\n";
    out += "  \"loaded_from\": \"" + json_escape(c.source.empty() ? "(defaults)" : c.source) + "\",\n";
    out += "  \"panel\": {\n";
    const char* mode = c.panel.mode == PanelMode::Builtin ? "builtin"
                       : c.panel.mode == PanelMode::External ? "external" : "auto";
    std::snprintf(buf, sizeof(buf), "    \"mode\": \"%s\",\n", mode);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"opacity\": %.3f,\n", c.panel.opacity);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"color\": \"#%06x\",\n", c.panel.color);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"dock_height\": %d,\n", c.panel.dock_height);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"top_height\": %d,\n", c.panel.top_height);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"dock_width\": %.3f,\n", c.panel.dock_width);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"top_width\": %.3f,\n", c.panel.top_width);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"icon_size\": %d,\n", c.panel.icon_size);
    out += buf;
    std::snprintf(buf, sizeof(buf), "    \"slot\": %d\n  },\n", c.panel.slot);
    out += buf;
    out += "  \"clock\": {\n    \"format\": \"" + json_escape(c.clock.format) + "\",\n";
    out += c.clock.show_seconds ? "    \"seconds\": true\n  },\n" : "    \"seconds\": false\n  },\n";
    out += "  \"startup\": {\n";
    out += c.startup.core_apps ? "    \"core_apps\": true,\n" : "    \"core_apps\": false,\n";
    out += "    \"commands\": [";
    for (size_t i = 0; i < c.startup.commands.size(); ++i) {
        out += (i ? ", " : "");
        out += "\"" + json_escape(c.startup.commands[i]) + "\"";
    }
    out += "]\n  },\n";
    out += "  \"wallpaper\": \"" + json_escape(c.wallpaper) + "\"\n";
    out += "}\n";
    return out;
}

bool config_write_example(const char* path) {
    std::string p = (path && *path) ? expand_home(path) : config_default_path();
    if (file_exists(p)) return false;
    make_dirs(dir_of(p));
    std::FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) return false;
    const char* text = config_example_text();
    std::fwrite(text, 1, std::strlen(text), f);
    std::fclose(f);
    return true;
}

const char* config_example_text() {
    return
        "// og.json — OpenGlass / XJ380 desktop configuration.\n"
        "// Read by xdesktopcore and xdesktop-dock at start-up. Comments and\n"
        "// trailing commas are accepted; every key is optional and every value\n"
        "// below is the compiled-in default, so deleting the file changes nothing.\n"
        "// Runtime toggles (volume, brightness, dock visibility) live in\n"
        "// ~/.config/xjgui/desktop.conf and are written by 系统设置, not here.\n"
        "{\n"
        "  \"panel\": {\n"
        "    // \"auto\"     — separate ARGB dock process when a compositing manager\n"
        "    //              exists and depth-32 windows work; otherwise the desktop\n"
        "    //              core draws the panel itself. (default)\n"
        "    // \"builtin\"  — always draw the panel inside xdesktopcore.\n"
        "    // \"external\" — always spawn xdesktop-dock, even without a compositor\n"
        "    //              (it then falls back to a binary shape mask).\n"
        "    \"mode\": \"auto\",\n"
        "    // Alpha of the glass. 0.49 matches user/dock/dock.cpp DOCK_GLASS\n"
        "    // 0xffffff7d. 0.0 = invisible, 1.0 = a solid bar.\n"
        "    \"opacity\": 0.49,\n"
        "    \"color\": \"#ffffff\",\n"
        "    \"dock_height\": 48,\n"
        "    \"top_height\": 24,\n"
        "    // Width as a fraction of the screen (0 < n <= 1) or in pixels (n > 1).\n"
        "    // -1 keeps the kernel's 3/4 dock and 5/8 centred top bar.\n"
        "    \"dock_width\": -1,\n"
        "    \"top_width\": -1,\n"
        "    \"icon_size\": 64,\n"
        "    \"slot\": 80\n"
        "  },\n"
        "  \"clock\": {\n"
        "    // strftime. \"%H:%M:%S\" or \"%m-%d %H:%M\" work; a format containing\n"
        "    // seconds repaints once a second automatically.\n"
        "    \"format\": \"%H:%M\",\n"
        "    \"seconds\": false\n"
        "  },\n"
        "  \"startup\": {\n"
        "    // Open the X-XJGUI-Core shortcuts (file manager + terminal).\n"
        "    \"core_apps\": true,\n"
        "    // Extra commands, run through /bin/sh -c after the core apps.\n"
        "    \"commands\": []\n"
        "  },\n"
        "  // Absolute path or ~/...; empty keeps the bundled wallpaper.\n"
        "  \"wallpaper\": \"\"\n"
        "}\n";
}

}  // namespace xjgui
