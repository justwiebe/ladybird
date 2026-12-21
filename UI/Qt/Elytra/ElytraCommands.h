/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/ElytraCommandBar.h>

namespace Ladybird {

class BrowserWindow;
class ElytraCommandBar;

// Fills the registry with the commands of the window, as they stand: the application's actions that the window has, as
// the menus name them, and the Elytra layout's own (Copy URL, Favorites, spaces, Clear Today and so on).
void populate_elytra_commands(WebView::ElytraCommandRegistry&, BrowserWindow&, ElytraCommandBar&);

}
