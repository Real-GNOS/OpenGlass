// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#include "xjgui/widget.h"

namespace xjgui {

void Panel::draw(Pixmap& surf) {
    if (fill_bg) fill_rect(surf, bounds.x, bounds.y, bounds.w, bounds.h, bg);
}

void Label::draw(Pixmap& surf) {
    if (!text || text[0] == '\0') return;
    const Font* f = font ? font : default_font();
    f->render_text(surf, bounds.x, bounds.y, text, color);
}

}  // namespace xjgui
