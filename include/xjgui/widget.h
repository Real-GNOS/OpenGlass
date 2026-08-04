// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include "xjgui/pixmap.h"
#include "xjgui/draw.h"
#include "xjgui/font.h"
#include <vector>
#include <memory>

namespace xjgui {

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
};

// Retained-mode widget base. The tree is backend-agnostic: drawing happens into
// a Pixmap, and coordinates are absolute (set during layout). A new widget type
// is portable by construction -- it only calls the portable draw/font APIs.
class Widget {
public:
    Rect bounds;
    bool visible = true;
    Widget* parent = nullptr;
    std::vector<std::unique_ptr<Widget>> children;

    virtual ~Widget() = default;

    void add_child(std::unique_ptr<Widget> c) {
        c->parent = this;
        children.push_back(std::move(c));
    }

    // Override to paint this widget. Default is a no-op.
    virtual void draw(Pixmap& surf) { (void)surf; }

    // Paint this widget and all descendants (absolute coordinates).
    void draw_tree(Pixmap& surf) {
        if (visible) draw(surf);
        for (auto& c : children) c->draw_tree(surf);
    }
};

// Solid-filled rectangular panel.
class Panel : public Widget {
public:
    uint32_t bg = 0;
    bool fill_bg = true;
    void draw(Pixmap& surf) override;
};

// Single-line text label (uses the default bitmap font).
class Label : public Widget {
public:
    const char* text = "";
    uint32_t color = 0xFFFFFFFF;
    const Font* font = nullptr;
    void draw(Pixmap& surf) override;
};

}  // namespace xjgui
