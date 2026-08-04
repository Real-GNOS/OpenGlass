// SPDX-License-Identifier: Apache-2.0
// Modified by Yinyuan34513. See NOTICE for full attribution.

#pragma once

#include <string>
#include <vector>

namespace xjgui {

// XDG Base Directory Specification data search path, in priority order:
// $XDG_DATA_HOME (default $HOME/.local/share) followed by the entries of
// $XDG_DATA_DIRS (default /usr/local/share:/usr/share).
std::vector<std::string> fd_data_dirs();

// The user's locale preferences derived from LC_ALL / LC_MESSAGES / LANG, in
// the matching order mandated by the Desktop Entry Specification:
// lang_COUNTRY@MODIFIER, lang_COUNTRY, lang@MODIFIER, lang. The encoding part
// of the POSIX locale name is dropped. An empty vector means "C" / POSIX.
std::vector<std::string> fd_locales();

// Resolve a freedesktop icon reference to a loadable PNG path.
//
// `name` follows the Icon Theme Specification: it may be
//   * an absolute path            -> used directly,
//   * a theme icon name           -> looked up under $XDG_DATA_HOME/icons and
//                                     $XDG_DATA_DIRS/icons per the active icon
//                                     theme (with a `hicolor` fallback), or
//   * a bare filename             -> tried under $XDG_DATA_DIRS/pixmaps.
//
// Returns "" when nothing suitable is found; the caller should then fall back
// to its bundled resource icon. Honoring this is what makes the taskbar show
// the desktop environment's real icons instead of XJGUI's private copies.
std::string fd_icon_path(const char* name, int size);

}  // namespace xjgui
