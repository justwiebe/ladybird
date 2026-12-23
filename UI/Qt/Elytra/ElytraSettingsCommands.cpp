/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraSettingsCommands.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QPointer>

namespace Ladybird {

static String string(StringView text)
{
    return MUST(String::from_utf8(text));
}

static Vector<String> strings(std::initializer_list<StringView> texts)
{
    Vector<String> result;
    for (auto text : texts)
        result.append(string(text));
    return result;
}

static void use_interface_theme(WebView::ThemePreference theme)
{
    auto& settings = Application::settings();
    settings.set_appearance(WebView::appearance_with_interface_theme(settings.appearance(), theme));
}

static void add_appearance_commands(WebView::ElytraCommandRegistry& registry)
{
    using WebView::ThemePreference;

    // NB: The switch goes by what the windows look like now, which on System is up to the system. It isn't found by the
    //     name of the appearance in use, so that typing "dark" in a dark window never leads away from it.
    auto is_dark = Theme::is_dark();
    registry.add({
        .id = "toggle-dark-mode"_string,
        .title = is_dark ? "Switch to Light Mode"_string : "Switch to Dark Mode"_string,
        .keywords = is_dark
            ? strings({ "light"sv, "light mode"sv, "theme"sv, "appearance"sv, "mode"sv, "toggle dark mode"sv })
            : strings({ "dark"sv, "dark mode"sv, "theme"sv, "appearance"sv, "mode"sv, "toggle dark mode"sv }),
        .shortcut = {},
        .enabled = {},
        .run = [] { use_interface_theme(Theme::is_dark() ? ThemePreference::Light : ThemePreference::Dark); },
    });

    auto add_choice = [&](StringView id, StringView title, ThemePreference theme, Vector<String> keywords) {
        keywords.extend(strings({ "theme"sv, "appearance"sv, "mode"sv }));
        registry.add({
            .id = string(id),
            .title = string(title),
            .keywords = move(keywords),
            .shortcut = {},
            .enabled = {},
            .run = [theme] { use_interface_theme(theme); },
            .state = Application::settings().appearance().interface_theme == theme ? "Current"_string : String {},
        });
    };
    add_choice("appearance:dark"sv, "Appearance: Dark"sv, ThemePreference::Dark, strings({ "dark"sv, "dark mode"sv }));
    add_choice("appearance:light"sv, "Appearance: Light"sv, ThemePreference::Light, strings({ "light"sv, "light mode"sv }));
    add_choice("appearance:system"sv, "Appearance: System"sv, ThemePreference::System, strings({ "system"sv, "automatic"sv }));
}

static void add_switch(WebView::ElytraCommandRegistry& registry, StringView id, StringView title, Vector<String> keywords, bool is_on, Function<void()> run)
{
    keywords.append("setting"_string);
    registry.add({
        .id = string(id),
        .title = string(title),
        .keywords = move(keywords),
        .shortcut = {},
        .enabled = {},
        .run = move(run),
        .state = is_on ? "On"_string : "Off"_string,
    });
}

static void add_switches(WebView::ElytraCommandRegistry& registry, BrowserWindow& window)
{
    auto const& settings = Application::settings();

    // NB: A tab that waits to load has no view.
    auto* tab = window.front_tab();
    if (tab && tab->is_loaded()) {
        QPointer<Tab> tab_pointer { tab };
        // NB: A private window's choice is kept in memory only, for as long as the private session lasts.
        auto is_private = window.is_private();
        if (auto host = tab->view().current_host_for_settings(); !host.is_empty()) {
            add_switch(registry, "force-dark-on-site"sv, "Force Dark Mode on This Site"sv, {}, settings.force_dark_for_host(host, is_private), [host, is_private] {
                auto& settings = Application::settings();
                settings.set_force_dark_for_host(host, !settings.force_dark_for_host(host, is_private), is_private);
            });
        }
        // NB: The settings keep the sites that this is off for, so a private window, whose sites must not be kept,
        //     doesn't have it.
        if (auto snapshot = tab->view().content_blocking_snapshot(); snapshot.can_toggle() && is_private == WebView::IsPrivate::No) {
            add_switch(registry, "block-content-on-site"sv, "Block Ads and Trackers on This Site"sv, strings({ "content"sv, "blocker"sv, "adblock"sv }), snapshot.enabled(), [tab_pointer, site = *snapshot.site, enable = !snapshot.enabled()] {
                if (Application::settings().set_content_blocker_enabled_for_site(site, enable).is_error())
                    return;
                if (tab_pointer && tab_pointer->is_loaded())
                    tab_pointer->view().reload();
            });
        }
    }

    add_switch(registry, "force-dark"sv, "Force Dark Mode on All Sites"sv, {}, settings.content_settings().enable_force_dark, [] {
        auto content_settings = Application::settings().content_settings();
        content_settings.enable_force_dark = !content_settings.enable_force_dark;
        Application::settings().set_content_settings(move(content_settings));
    });
    if (Application::browser_options().enable_content_blocker == WebView::EnableContentBlocker::Yes) {
        add_switch(registry, "block-content"sv, "Block Ads and Trackers"sv, strings({ "content"sv, "blocker"sv, "adblock"sv }), settings.content_blocker_enabled(), [] {
            Application::settings().set_content_blocker_enabled(!Application::settings().content_blocker_enabled());
        });
    }
    add_switch(registry, "always-show-scrollbars"sv, "Always Show Scrollbars"sv, strings({ "scrollbars"sv }), settings.appearance().always_show_scrollbars, [] {
        auto appearance = Application::settings().appearance();
        appearance.always_show_scrollbars = !appearance.always_show_scrollbars;
        Application::settings().set_appearance(appearance);
    });
    add_switch(registry, "show-home-button"sv, "Show Home Button"sv, strings({ "home"sv }), settings.appearance().show_home_button, [] {
        auto appearance = Application::settings().appearance();
        appearance.show_home_button = !appearance.show_home_button;
        Application::settings().set_appearance(appearance);
    });
}

static void add_mini_window_switch(WebView::ElytraCommandRegistry& registry)
{
    auto tab_settings = Application::settings().tab_settings();
    add_switch(registry, "external-links-in-mini-window"sv, "Open Links From Other Apps in a Mini Window"sv, strings({ "external"sv, "default browser"sv }), tab_settings.elytra_mini_window.opens_external_links, [] {
        auto tab_settings = Application::settings().tab_settings();
        tab_settings.elytra_mini_window.opens_external_links = !tab_settings.elytra_mini_window.opens_external_links;
        Application::settings().set_tab_settings(tab_settings);
    });
}

void open_elytra_settings_section(StringView fragment)
{
    auto url = URL::Parser::basic_parse(MUST(String::formatted("about:settings#{}", fragment)));
    Application::the().activate_or_open_tab_with_url(url.release_value());
}

// NB: The names and fragments are those of the settings page's sections (Base/res/ladybird/about-pages/settings.html).
static void add_settings_sections(WebView::ElytraCommandRegistry& registry)
{
    auto add_section = [&](StringView fragment, StringView name, Vector<String> keywords) {
        keywords.append("preferences"_string);
        registry.add({
            .id = MUST(String::formatted("settings:{}", fragment)),
            .title = MUST(String::formatted("Settings: {}", name)),
            .keywords = move(keywords),
            .shortcut = {},
            .enabled = {},
            .run = [fragment] { open_elytra_settings_section(fragment); },
        });
    };
    add_section("appearance"sv, "Appearance"sv, strings({ "theme"sv, "appearance"sv, "color"sv, "layout"sv, "sidebar"sv, "spaces"sv, "zoom"sv, "toolbar"sv }));
    add_section("search"sv, "Search"sv, strings({ "search engine"sv }));
    add_section("browsing"sv, "Startup and Browsing"sv, strings({ "startup"sv, "restore"sv, "languages"sv, "new tab page"sv }));
    add_section("memory"sv, "Memory"sv, strings({ "discard"sv, "processes"sv }));
    add_section("privacy"sv, "Privacy and Security"sv, strings({ "cookies"sv, "passkeys"sv, "browsing data"sv }));
    add_section("permissions"sv, "Permissions"sv, strings({ "camera"sv, "microphone"sv, "location"sv, "notifications"sv, "autoplay"sv }));
    add_section("blocking"sv, "Content Blocking"sv, strings({ "ads"sv, "trackers"sv, "filter lists"sv, "adblock"sv }));
    add_section("feedback"sv, "Feedback"sv, strings({ "crash reports"sv }));
    add_section("advanced"sv, "Advanced"sv, strings({ "dns"sv, "developer"sv }));
}

void add_elytra_settings_commands(WebView::ElytraCommandRegistry& registry, BrowserWindow& window)
{
    add_appearance_commands(registry);
    add_switches(registry, window);
    add_mini_window_switch(registry);
    add_settings_sections(registry);
}

}
