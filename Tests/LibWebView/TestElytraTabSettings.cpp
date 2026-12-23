/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The Elytra layout's tab settings, kept apart from TestTabSettings so that merges from upstream don't touch them.

#include <AK/JsonObject.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>

TEST_CASE(saved_tab_settings_without_a_sidebar_layout_stay_classic)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(R"({"tabs":{}})"sv)));
    EXPECT_EQ(settings.tab_settings().sidebar_layout, WebView::SidebarLayout::Classic);
    EXPECT(!settings.tab_settings().vertical_tabs_enabled);
}

TEST_CASE(new_settings_default_to_the_elytra_sidebar_layout)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(R"({})"sv)));
    auto const& tabs = settings.tab_settings();
    EXPECT_EQ(tabs.sidebar_layout, WebView::SidebarLayout::Elytra);
    EXPECT(tabs.vertical_tabs_enabled);
    EXPECT(tabs.everything_in_sidebar);
    EXPECT(tabs.vertical_tabs_expand_on_hover);
}

TEST_CASE(elytra_sidebar_layout_implies_its_sidebar_settings_when_parsed)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(
        R"({"tabs":{"sidebarLayout":"elytra","verticalTabsEnabled":false,"everythingInSidebar":false,"verticalTabsExpandOnHover":false,"verticalTabsPosition":"right"}})"sv)));
    auto const& tabs = settings.tab_settings();
    EXPECT_EQ(tabs.sidebar_layout, WebView::SidebarLayout::Elytra);
    EXPECT(tabs.vertical_tabs_enabled);
    EXPECT(tabs.everything_in_sidebar);
    EXPECT(tabs.vertical_tabs_expand_on_hover);
    EXPECT_EQ(tabs.vertical_tabs_position, WebView::VerticalTabsPosition::Left);
}

TEST_CASE(elytra_sidebar_layout_is_persisted_and_opens_the_sidebar)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(R"({"tabs":{"verticalTabsExpanded":false}})"sv)));
    auto tabs = settings.tab_settings();
    tabs.sidebar_layout = WebView::SidebarLayout::Elytra;
    settings.set_tab_settings(tabs);

    EXPECT(settings.tab_settings().vertical_tabs_enabled);
    EXPECT(settings.tab_settings().everything_in_sidebar);
    EXPECT(settings.tab_settings().vertical_tabs_expanded);

    auto saved = settings.serialize_json();
    auto const& saved_tabs = saved.as_object().get_object("tabs"sv).value();
    EXPECT_EQ(saved_tabs.get_string("sidebarLayout"sv).value_or({}), "elytra"sv);
    EXPECT_EQ(saved_tabs.get_bool("verticalTabsExpandOnHover"sv).value_or(false), true);
}

TEST_CASE(sidebar_layout_saved_as_arc_is_read_as_elytra)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(
        R"({"tabs":{"sidebarLayout":"arc","verticalTabsEnabled":false,"everythingInSidebar":false,"verticalTabsExpandOnHover":false,"verticalTabsPosition":"right"}})"sv)));
    auto const& tabs = settings.tab_settings();
    EXPECT_EQ(tabs.sidebar_layout, WebView::SidebarLayout::Elytra);
    EXPECT(tabs.vertical_tabs_enabled);
    EXPECT(tabs.everything_in_sidebar);
    EXPECT(tabs.vertical_tabs_expand_on_hover);
    EXPECT_EQ(tabs.vertical_tabs_position, WebView::VerticalTabsPosition::Left);

    auto saved = settings.serialize_json();
    auto const& saved_tabs = saved.as_object().get_object("tabs"sv).value();
    EXPECT_EQ(saved_tabs.get_string("sidebarLayout"sv).value_or({}), "elytra"sv);
}

TEST_CASE(unknown_sidebar_layout_is_ignored)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(R"({"tabs":{"sidebarLayout":"zen"}})"sv)));
    EXPECT_EQ(settings.tab_settings().sidebar_layout, WebView::SidebarLayout::Classic);
}

TEST_CASE(everything_in_the_sidebar_becomes_the_elytra_sidebar_layout)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(
        R"({"tabs":{"verticalTabsEnabled":true,"everythingInSidebar":true,"verticalTabsExpandOnHover":false}})"sv)));
    auto const& tabs = settings.tab_settings();
    EXPECT_EQ(tabs.sidebar_layout, WebView::SidebarLayout::Elytra);
    EXPECT(tabs.vertical_tabs_expand_on_hover);
}

TEST_CASE(external_links_open_in_a_mini_window_unless_turned_off)
{
    auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(R"({"tabs":{"sidebarLayout":"elytra"}})"sv)));
    auto tabs = settings.tab_settings();
    EXPECT(tabs.elytra_mini_window.opens_external_links);
    EXPECT(!tabs.elytra_mini_window.size.has_value());

    tabs.elytra_mini_window.opens_external_links = false;
    tabs.elytra_mini_window.size = WebView::ElytraMiniWindowSettings::Size { 900, 700 };
    settings.set_tab_settings(tabs);

    auto reloaded = WebView::Settings::create_from_json(settings.serialize_json());
    EXPECT(!reloaded.tab_settings().elytra_mini_window.opens_external_links);
    EXPECT(reloaded.tab_settings().elytra_mini_window.size == (WebView::ElytraMiniWindowSettings::Size { 900, 700 }));
}

TEST_CASE(mini_window_size_without_both_sides_is_ignored)
{
    for (auto json : { R"({"tabs":{"miniWindowWidth":900}})"sv, R"({"tabs":{"miniWindowWidth":900,"miniWindowHeight":0}})"sv, R"({"tabs":{"miniWindowWidth":-5,"miniWindowHeight":700}})"sv }) {
        auto settings = WebView::Settings::create_from_json(MUST(JsonValue::from_string(json)));
        EXPECT(!settings.tab_settings().elytra_mini_window.size.has_value());
    }
}
