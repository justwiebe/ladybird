/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibWebView/ElytraSettings.h>
#include <LibWebView/Settings.h>

namespace WebView {

static constexpr auto SIDEBAR_LAYOUT_KEY = "sidebarLayout"sv;

static constexpr StringView sidebar_layout_to_string(SidebarLayout layout)
{
    switch (layout) {
    case SidebarLayout::Classic:
        return "classic"sv;
    case SidebarLayout::Elytra:
        return "elytra"sv;
    }
    VERIFY_NOT_REACHED();
}

static constexpr Optional<SidebarLayout> sidebar_layout_from_string(StringView layout)
{
    if (layout == "classic"sv)
        return SidebarLayout::Classic;
    // NB: Settings saved before the layout was named Elytra call it "arc".
    if (layout == "elytra"sv || layout == "arc"sv)
        return SidebarLayout::Elytra;
    return {};
}

void reset_elytra_tab_settings(TabSettings& tab_settings)
{
    tab_settings.sidebar_layout = SidebarLayout::Elytra;
    apply_elytra_sidebar_layout(tab_settings);
}

void parse_elytra_tab_settings(JsonObject const& tab_settings_json, TabSettings& tab_settings)
{
    if (auto sidebar_layout = tab_settings_json.get_string(SIDEBAR_LAYOUT_KEY); sidebar_layout.has_value()) {
        if (auto parsed_sidebar_layout = sidebar_layout_from_string(*sidebar_layout); parsed_sidebar_layout.has_value())
            tab_settings.sidebar_layout = *parsed_sidebar_layout;
    }
}

void serialize_elytra_tab_settings(JsonObject& tab_settings_json, TabSettings const& tab_settings)
{
    tab_settings_json.set(SIDEBAR_LAYOUT_KEY, sidebar_layout_to_string(tab_settings.sidebar_layout));
}

void apply_elytra_sidebar_layout(TabSettings& tab_settings)
{
    if (tab_settings.vertical_tabs_enabled && tab_settings.everything_in_sidebar)
        tab_settings.sidebar_layout = SidebarLayout::Elytra;
    if (tab_settings.sidebar_layout != SidebarLayout::Elytra)
        return;
    tab_settings.vertical_tabs_enabled = true;
    tab_settings.everything_in_sidebar = true;
    tab_settings.vertical_tabs_expand_on_hover = true;
    tab_settings.vertical_tabs_position = VerticalTabsPosition::Left;
}

}
