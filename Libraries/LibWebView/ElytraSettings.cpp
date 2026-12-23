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
static constexpr auto OPENS_EXTERNAL_LINKS_IN_MINI_WINDOW_KEY = "openExternalLinksInMiniWindow"sv;
static constexpr auto MINI_WINDOW_WIDTH_KEY = "miniWindowWidth"sv;
static constexpr auto MINI_WINDOW_HEIGHT_KEY = "miniWindowHeight"sv;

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

    auto& mini_window = tab_settings.elytra_mini_window;
    if (auto opens_external_links = tab_settings_json.get_bool(OPENS_EXTERNAL_LINKS_IN_MINI_WINDOW_KEY); opens_external_links.has_value())
        mini_window.opens_external_links = *opens_external_links;
    auto width = tab_settings_json.get_integer<u16>(MINI_WINDOW_WIDTH_KEY);
    auto height = tab_settings_json.get_integer<u16>(MINI_WINDOW_HEIGHT_KEY);
    if (width.value_or(0) > 0 && height.value_or(0) > 0)
        mini_window.size = ElytraMiniWindowSettings::Size { *width, *height };
}

void serialize_elytra_tab_settings(JsonObject& tab_settings_json, TabSettings const& tab_settings)
{
    tab_settings_json.set(SIDEBAR_LAYOUT_KEY, sidebar_layout_to_string(tab_settings.sidebar_layout));

    auto const& mini_window = tab_settings.elytra_mini_window;
    tab_settings_json.set(OPENS_EXTERNAL_LINKS_IN_MINI_WINDOW_KEY, mini_window.opens_external_links);
    if (mini_window.size.has_value()) {
        tab_settings_json.set(MINI_WINDOW_WIDTH_KEY, mini_window.size->width);
        tab_settings_json.set(MINI_WINDOW_HEIGHT_KEY, mini_window.size->height);
    }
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
