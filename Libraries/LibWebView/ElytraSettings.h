/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Forward.h>
#include <AK/Types.h>
#include <LibWebView/Export.h>

namespace WebView {

struct TabSettings;

// The Elytra layout is a preset of the sidebar's settings: tabs and everything else in a sidebar on the left that peeks
// open on hover while collapsed, and which collapses out of sight rather than to a rail. The page sits in it as an inset
// card.
enum class SidebarLayout : u8 {
    Classic,
    Elytra,
};

// The Elytra layout's part of the tab settings, which the settings call from their hooks (marked "Elytra:").
// New profiles start in the Elytra layout. Settings saved with their own tab settings keep their layout.
WEBVIEW_API void reset_elytra_tab_settings(TabSettings&);
WEBVIEW_API void parse_elytra_tab_settings(JsonObject const&, TabSettings&);
WEBVIEW_API void serialize_elytra_tab_settings(JsonObject&, TabSettings const&);
// The Elytra layout implies the sidebar settings that go with it, so that everything that reads them follows it.
// Everything in the sidebar is no longer a layout of its own, so settings saved with it get the Elytra layout instead.
WEBVIEW_API void apply_elytra_sidebar_layout(TabSettings&);

}
