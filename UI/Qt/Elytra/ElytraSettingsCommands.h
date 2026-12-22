/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/ElytraCommandBar.h>

namespace Ladybird {

class BrowserWindow;

// The Command Bar's commands for the settings: the light and dark appearance, the switches that are safe to flip on a
// whim, and the sections of the settings page.
void add_elytra_settings_commands(WebView::ElytraCommandRegistry&, BrowserWindow&);

// Goes to the settings page's section with the fragment, in the tab that shows the settings if there is one.
void open_elytra_settings_section(StringView fragment);

}
