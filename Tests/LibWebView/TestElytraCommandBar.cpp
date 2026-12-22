/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/ElytraCommandBar.h>

using WebView::AutocompleteMatchClass;
using WebView::AutocompleteSuggestion;
using WebView::AutocompleteSuggestionSource;
using WebView::ElytraCommand;
using WebView::ElytraCommandBarMode;
using WebView::ElytraCommandBarQuery;
using WebView::ElytraCommandBarResult;
using WebView::ElytraCommandBarResultKind;
using WebView::ElytraCommandBarTab;
using WebView::ElytraCommandRegistry;
using WebView::ElytraMatchQuality;

static ElytraCommand command(StringView id, StringView title, Vector<String> keywords = {}, Function<void()> run = {})
{
    return {
        .id = MUST(String::from_utf8(id)),
        .title = MUST(String::from_utf8(title)),
        .keywords = move(keywords),
        .shortcut = {},
        .enabled = {},
        .run = move(run),
    };
}

static ElytraCommandBarTab tab(u64 id, StringView title, StringView url)
{
    return {
        .id = id,
        .title = MUST(String::from_utf8(title)),
        .url = MUST(String::from_utf8(url)),
        .space_name = {},
    };
}

static AutocompleteSuggestion suggestion(AutocompleteSuggestionSource source, StringView text, Optional<StringView> title = {}, AutocompleteMatchClass match_class = AutocompleteMatchClass::None)
{
    AutocompleteSuggestion suggestion;
    suggestion.source = source;
    suggestion.text = MUST(String::from_utf8(text));
    if (title.has_value())
        suggestion.title = MUST(String::from_utf8(*title));
    suggestion.match_class = match_class;
    return suggestion;
}

static Vector<ElytraCommandBarResult> rank(StringView text, ReadonlySpan<ElytraCommandBarTab> tabs, ElytraCommandRegistry const* commands = nullptr, ReadonlySpan<AutocompleteSuggestion> suggestions = {}, ElytraCommandBarMode mode = ElytraCommandBarMode::Everything)
{
    return WebView::rank_elytra_command_bar_results({ .text = text, .mode = mode, .tabs = tabs, .commands = commands, .suggestions = suggestions, .limit = 8 });
}

TEST_CASE(registry_adds_replaces_and_runs_commands)
{
    ElytraCommandRegistry registry;
    int runs = 0;
    registry.add(command("copy-url"sv, "Copy URL"sv, {}, [&] { ++runs; }));
    registry.add(command("clear-today"sv, "Clear Today"sv));
    EXPECT_EQ(registry.size(), 2u);

    // The same id replaces the command, in its place.
    registry.add(command("copy-url"sv, "Copy Address"sv, {}, [&] { runs += 10; }));
    EXPECT_EQ(registry.size(), 2u);
    EXPECT_EQ(registry.commands().first().title, "Copy Address"sv);

    EXPECT(registry.run("copy-url"sv));
    EXPECT_EQ(runs, 10);
    EXPECT(!registry.run("missing"sv));

    // A disabled command doesn't run.
    auto disabled = command("pin"sv, "Pin Tab"sv, {}, [&] { ++runs; });
    disabled.enabled = [] { return false; };
    registry.add(move(disabled));
    EXPECT(!registry.run("pin"sv));
    EXPECT_EQ(runs, 10);

    registry.remove("pin"sv);
    EXPECT(!registry.find("pin"sv).has_value());
    EXPECT(registry.find("clear-today"sv).has_value());
}

TEST_CASE(match_quality)
{
    EXPECT_EQ(WebView::elytra_match_quality("copy url"sv, "Copy URL"sv), ElytraMatchQuality::Exact);
    EXPECT_EQ(WebView::elytra_match_quality("cop"sv, "Copy URL"sv), ElytraMatchQuality::Prefix);
    EXPECT_EQ(WebView::elytra_match_quality("url"sv, "Copy URL"sv), ElytraMatchQuality::WordPrefix);
    EXPECT_EQ(WebView::elytra_match_quality("sp to"sv, "Move Tab to Space"sv), ElytraMatchQuality::WordPrefix);
    EXPECT_EQ(WebView::elytra_match_quality("ove"sv, "Move Tab"sv), ElytraMatchQuality::Substring);
    EXPECT_EQ(WebView::elytra_match_quality("zebra"sv, "Move Tab"sv), ElytraMatchQuality::None);
    EXPECT_EQ(WebView::elytra_match_quality(""sv, "Move Tab"sv), ElytraMatchQuality::None);
}

TEST_CASE(comparable_addresses)
{
    EXPECT_EQ(WebView::elytra_comparable_address("https://www.Example.com/"sv), "example.com"sv);
    EXPECT_EQ(WebView::elytra_comparable_address("http://example.com/a#top"sv), "example.com/a"sv);
    EXPECT_EQ(WebView::elytra_comparable_address("example.com/a"sv), "example.com/a"sv);
    EXPECT_NE(WebView::elytra_comparable_address("example.com/a"sv), WebView::elytra_comparable_address("example.com/b"sv));
}

TEST_CASE(open_tabs_come_before_places_and_the_web)
{
    Array tabs { tab(1, "Ladybird News"sv, "https://news.example/ladybird"sv), tab(2, "Weather"sv, "https://weather.example/"sv) };
    Array suggestions {
        suggestion(AutocompleteSuggestionSource::Search, "ladybird"sv),
        suggestion(AutocompleteSuggestionSource::History, "https://ladybird.org/"sv, "Ladybird Browser"sv, AutocompleteMatchClass::TitlePrefix),
    };
    suggestions[0].is_verbatim = true;
    auto results = rank("ladybird"sv, tabs, nullptr, suggestions);
    VERIFY(results.size() == 3);
    EXPECT_EQ(results[0].kind, ElytraCommandBarResultKind::OpenTab);
    EXPECT_EQ(results[0].tab_id, 1u);
    EXPECT_EQ(results[1].kind, ElytraCommandBarResultKind::History);
    EXPECT_EQ(results[2].kind, ElytraCommandBarResultKind::Search);
    EXPECT_EQ(results[2].text_to_load, "ladybird"sv);
}

// A page that a tab already shows switches to that tab, rather than opening it again.
TEST_CASE(an_open_tab_takes_the_place_of_its_page)
{
    Array tabs { tab(7, "Docs"sv, "https://docs.example/guide"sv) };
    Array suggestions {
        suggestion(AutocompleteSuggestionSource::LiteralURL, "docs.example/guide"sv),
        suggestion(AutocompleteSuggestionSource::Bookmark, "https://docs.example/guide/"sv, "The Guide"sv, AutocompleteMatchClass::URLPrefix),
        suggestion(AutocompleteSuggestionSource::Search, "docs.example/guide"sv),
    };
    suggestions[0].is_verbatim = true;
    auto results = rank("docs.example/guide"sv, tabs, nullptr, suggestions);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 7u);
    EXPECT(results[0].switches_to_tab());
    EXPECT_EQ(results[1].kind, ElytraCommandBarResultKind::Search);
    EXPECT(!any_of(results, [](auto const& result) { return result.kind == ElytraCommandBarResultKind::Bookmark; }));
}

// A pinned item that hasn't loaded ranks with history and bookmarks, and still takes the place of its page.
TEST_CASE(unloaded_pinned_items_rank_as_places)
{
    Array tabs { tab(1, "Mail"sv, "https://mail.example/"sv), tab(2, "Mailing list"sv, "https://lists.example/"sv) };
    tabs[0].is_loaded = false;
    tabs[0].is_pinned = true;
    Array suggestions {
        suggestion(AutocompleteSuggestionSource::History, "https://mail.example/"sv, "Mail"sv, AutocompleteMatchClass::ExactTitle),
    };
    auto results = rank("mail"sv, tabs, nullptr, suggestions);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 2u);
    EXPECT_EQ(results[0].kind, ElytraCommandBarResultKind::OpenTab);
    EXPECT_EQ(results[1].tab_id, 1u);
    EXPECT_EQ(results[1].kind, ElytraCommandBarResultKind::PinnedItem);
}

TEST_CASE(commands_rank_with_tabs)
{
    ElytraCommandRegistry registry;
    registry.add(command("reload"sv, "Reload"sv));
    registry.add(command("pin"sv, "Pin Tab"sv, { "unpin"_string }));
    registry.add(command("copy-url"sv, "Copy URL"sv, { "link"_string, "address"_string }));
    Array tabs { tab(1, "Pinball scores"sv, "https://pinball.example/"sv), tab(2, "Reloading guide"sv, "https://guide.example/"sv) };

    // The command's own word puts it first.
    auto results = rank("reload"sv, tabs, &registry);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].command_id, "reload"sv);
    EXPECT_EQ(results[1].tab_id, 2u);

    // A keyword finds the command.
    results = rank("link"sv, tabs, &registry);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].command_id, "copy-url"sv);

    // Two letters that start both a tab's title and a command's leave the tab first.
    results = rank("pi"sv, tabs, &registry);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 1u);
    EXPECT_EQ(results[1].command_id, "pin"sv);
}

TEST_CASE(the_command_prefix_lists_only_commands)
{
    ElytraCommandRegistry registry;
    registry.add(command("reload"sv, "Reload"sv));
    registry.add(command("clear-today"sv, "Clear Today"sv));
    auto hidden = command("switch-space-2"sv, "Switch to Space: Work"sv);
    hidden.is_listed_without_query = false;
    registry.add(move(hidden));
    auto disabled = command("pin"sv, "Pin Tab"sv);
    disabled.enabled = [] { return false; };
    registry.add(move(disabled));
    Array tabs { tab(1, "Reload"sv, "https://reload.example/"sv) };

    // ">" alone lists every enabled command, by title.
    auto results = rank(">"sv, tabs, &registry);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].command_id, "clear-today"sv);
    EXPECT_EQ(results[1].command_id, "reload"sv);

    results = rank("> rel"sv, tabs, &registry);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].command_id, "reload"sv);

    results = rank(">work"sv, tabs, &registry);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].command_id, "switch-space-2"sv);

    // A command that asks for more gives way to the commands it leads to.
    registry.add(command("switch-space"sv, "Switch to Space…"sv));
    results = rank(">switch to space"sv, tabs, &registry);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].command_id, "switch-space"sv);
    EXPECT_EQ(results[0].completion, "> Switch to Space"sv);
    results = rank(">switch to space: w"sv, tabs, &registry);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].command_id, "switch-space-2"sv);
}

TEST_CASE(tabs_only_mode_lists_only_tabs)
{
    ElytraCommandRegistry registry;
    registry.add(command("reload"sv, "Reload"sv));
    Array tabs { tab(1, "Alpha"sv, "https://alpha.example/"sv), tab(2, "Beta"sv, "https://beta.example/"sv) };
    tabs[1].space_name = "Work"_string;
    Array suggestions { suggestion(AutocompleteSuggestionSource::Search, "beta"sv) };

    auto results = rank(""sv, tabs, &registry, suggestions, ElytraCommandBarMode::TabsOnly);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 1u);
    EXPECT_EQ(results[1].space_name, "Work"sv);
    EXPECT_EQ(results[1].detail, "beta.example/"sv);

    results = rank("be"sv, tabs, &registry, suggestions, ElytraCommandBarMode::TabsOnly);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].tab_id, 2u);
}

TEST_CASE(nothing_to_show_for_no_text)
{
    ElytraCommandRegistry registry;
    registry.add(command("reload"sv, "Reload"sv));
    Array tabs { tab(1, "Alpha"sv, "https://alpha.example/"sv) };
    EXPECT(rank("   "sv, tabs, &registry).is_empty());
}

TEST_CASE(a_setting_that_is_named_comes_first_and_shows_its_state)
{
    ElytraCommandRegistry registry;
    registry.add(command("force-dark"sv, "Force Dark Mode on All Sites"sv));
    auto dark = command("dark"sv, "Appearance: Dark"sv, { "dark"_string, "theme"_string, "appearance"_string, "mode"_string });
    dark.state = "Current"_string;
    registry.add(move(dark));
    registry.add(command("settings"sv, "Settings: Appearance"sv, { "theme"_string }));
    Array tabs { tab(1, "Darkroom"sv, "https://dark.example/"sv), tab(2, "Themes"sv, "https://themes.example/"sv), tab(3, "Modern"sv, "https://mode.example/"sv) };

    for (auto text : { "dark"sv, "theme"sv, "appearance"sv, "mode"sv }) {
        auto results = rank(text, tabs, &registry);
        VERIFY(!results.is_empty());
        EXPECT_EQ(results[0].command_id, "dark"sv);
        EXPECT_EQ(results[0].state, "Current"sv);
    }
}

TEST_CASE(closed_tabs_follow_the_open_ones_in_the_tabs_only_mode)
{
    Array tabs { tab(1, "Alpha"sv, "https://alpha.example/"sv) };
    Vector<WebView::ElytraCommandBarClosedTab> closed;
    closed.append({ .id = 9, .title = "Alphabet"_string, .url = "https://letters.example/"_string });
    closed.append({ .id = 8, .title = {}, .url = "https://beta.example/"_string });
    closed.append({ .id = 7, .title = "Window with 2 tabs"_string, .url = {} });

    auto rank_with_closed = [&](StringView text, ElytraCommandBarMode mode) {
        return WebView::rank_elytra_command_bar_results({ .text = text, .mode = mode, .tabs = tabs, .suggestions = {}, .closed_tabs = closed });
    };
    auto results = rank_with_closed(""sv, ElytraCommandBarMode::TabsOnly);
    VERIFY(results.size() == 4);
    EXPECT_EQ(results[0].tab_id, 1u);
    EXPECT_EQ(results[1].kind, ElytraCommandBarResultKind::RecentlyClosed);
    EXPECT_EQ(results[1].closed_tab_id, 9);
    EXPECT_EQ(results[2].closed_tab_id, 8);
    EXPECT_EQ(results[2].title, "https://beta.example/"sv);
    EXPECT_EQ(results[3].closed_tab_id, 7);

    // A closed tab comes below an open one however well it matches.
    results = rank_with_closed("alphabet"sv, ElytraCommandBarMode::TabsOnly);
    VERIFY(results.size() == 1);
    EXPECT_EQ(results[0].closed_tab_id, 9);
    results = rank_with_closed("alpha"sv, ElytraCommandBarMode::TabsOnly);
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 1u);

    EXPECT(rank_with_closed("beta"sv, ElytraCommandBarMode::Everything).is_empty());
}

static WebView::HistoryEntry visited(StringView url, double score, i64 days_ago, UnixDateTime now)
{
    auto time = now - AK::Duration::from_seconds(days_ago * 86'400);
    return {
        .url = MUST(String::from_utf8(url)),
        .title = {},
        .favicon_png = {},
        .visit_count = 1,
        .last_visited_time = time,
        .last_qualifying_visit_time = time,
        .last_direct_visit_time = {},
        .decayed_visit_score = score,
        .score_updated_at = time,
    };
}

TEST_CASE(suggestions_are_recent_tabs_then_sites)
{
    auto now = UnixDateTime::from_seconds_since_epoch(1'800'000'000);
    Vector<ElytraCommandBarTab> tabs;
    tabs.append(tab(1, "Current"sv, "https://current.example/"sv));
    tabs.last().is_current = true;
    tabs.last().last_used = 5;
    tabs.append(tab(2, "Background"sv, "https://background.example/"sv));
    tabs.append(tab(3, "Earlier"sv, "https://earlier.example/"sv));
    tabs.last().last_used = 2;
    tabs.append(tab(4, "Latest"sv, "https://latest.example/"sv));
    tabs.last().last_used = 4;
    // A Today tab that waits to load is open all the same, while a pinned item that does isn't.
    tabs.append(tab(5, "Waiting"sv, "https://waiting.example/"sv));
    tabs.last().is_loaded = false;
    tabs.append(tab(6, "Pinned"sv, "https://pinned.example/"sv));
    tabs.last().is_loaded = false;
    tabs.last().is_pinned = true;
    tabs.last().last_used = 3;
    tabs.append(tab(7, "New Tab"sv, "about:newtab"sv));
    tabs.last().is_blank = true;

    Array history {
        visited("https://today.example/"sv, 1, 0, now),
        visited("https://latest.example/"sv, 50, 0, now),
        visited("https://often.example/a"sv, 5, 2, now),
        visited("https://often.example/b"sv, 9, 2, now),
        visited("https://redirect.example/"sv, 0, 0, now),
        visited("about:settings"sv, 9, 0, now),
        visited("https://old.example/"sv, 2, 90, now),
    };

    auto results = WebView::suggest_elytra_command_bar_results({ .tabs = tabs, .history = history, .now = now });
    VERIFY(results.size() == 7);
    EXPECT_EQ(results[0].tab_id, 4u);
    EXPECT_EQ(results[1].tab_id, 3u);
    EXPECT_EQ(results[2].tab_id, 2u);
    EXPECT_EQ(results[3].tab_id, 5u);
    EXPECT_EQ(results[4].text_to_load, "https://often.example/b"sv);
    EXPECT_EQ(results[5].text_to_load, "https://today.example/"sv);
    EXPECT_EQ(results[6].text_to_load, "https://old.example/"sv);

    results = WebView::suggest_elytra_command_bar_results({ .tabs = tabs, .history = history, .now = now, .tab_limit = 1, .site_limit = 1 });
    VERIFY(results.size() == 2);
    EXPECT_EQ(results[0].tab_id, 4u);
    EXPECT_EQ(results[1].text_to_load, "https://often.example/b"sv);
}

TEST_CASE(websites_follow_the_interface_theme_that_is_chosen)
{
    using WebView::ThemePreference;
    WebView::Appearance appearance;
    appearance.show_home_button = true;
    appearance.color_theme = WebView::ColorTheme::Moss;
    appearance.website_color_scheme = ThemePreference::Light;

    auto dark = WebView::appearance_with_interface_theme(appearance, ThemePreference::Dark);
    EXPECT_EQ(dark.interface_theme, ThemePreference::Dark);
    EXPECT_EQ(dark.website_color_scheme, ThemePreference::System);
    EXPECT(dark.show_home_button);
    EXPECT_EQ(dark.color_theme, WebView::ColorTheme::Moss);

    // A color scheme that agrees with the theme stays.
    auto light = WebView::appearance_with_interface_theme(appearance, ThemePreference::Light);
    EXPECT_EQ(light.website_color_scheme, ThemePreference::Light);

    auto system = WebView::appearance_with_interface_theme(appearance, ThemePreference::System);
    EXPECT_EQ(system.interface_theme, ThemePreference::System);
    EXPECT_EQ(system.website_color_scheme, ThemePreference::System);
}
