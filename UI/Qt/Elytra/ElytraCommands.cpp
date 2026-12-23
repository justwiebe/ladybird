/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraCommandBar.h>
#include <UI/Qt/Elytra/ElytraCommands.h>
#include <UI/Qt/Elytra/ElytraMiniWindow.h>
#include <UI/Qt/Elytra/ElytraPeek.h>
#include <UI/Qt/Elytra/ElytraSettingsCommands.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

#include <QAction>
#include <QClipboard>
#include <QGuiApplication>
#include <QMenu>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

// The menus' text, without its mnemonic markers.
static QString action_title(QAction const& action)
{
    auto text = action.text();
    QString title;
    title.reserve(text.size());
    for (qsizetype index = 0; index < text.size(); ++index) {
        if (text[index] == '&') {
            if (index + 1 < text.size() && text[index + 1] == '&')
                title.append('&');
            ++index;
            if (index >= text.size())
                break;
        }
        title.append(text[index]);
    }
    return title.trimmed();
}

static Vector<String> keywords(ReadonlySpan<StringView> words)
{
    Vector<String> result;
    for (auto word : words)
        result.append(MUST(String::from_utf8(word)));
    return result;
}

static StringView bookmarks_bar_state()
{
    switch (Application::settings().appearance().show_bookmarks_bar) {
    case WebView::ShowBookmarksBar::Always:
        return "On"sv;
    case WebView::ShowBookmarksBar::Never:
        return "Off"sv;
    case WebView::ShowBookmarksBar::OnHover:
        return "On Hover"sv;
    case WebView::ShowBookmarksBar::OnNewTabPage:
        return "On New Tab Page"sv;
    }
    VERIFY_NOT_REACHED();
}

// Some of the actions are the Elytra layout's commands, under names of their own.
struct ActionCommand {
    StringView id;
    StringView title;
    Vector<StringView> keywords;
    StringView state {};
};

static Optional<ActionCommand> elytra_command_for_action(QString const& title)
{
    if (title == "Close Current Tab")
        return ActionCommand { "close-tab"sv, "Close Tab"sv, { "close"sv, "tab"sv } };
    if (title == "Show Sidebar" || title == "Hide Sidebar")
        return ActionCommand { "toggle-sidebar"sv, "Toggle Sidebar"sv, { "show"sv, "hide"sv, "sidebar"sv } };
    if (title == "Pin Tab" || title == "Unpin Tab")
        return ActionCommand { "pin-tab"sv, {}, { "pin"sv, "unpin"sv } };
    if (title == "Show Bookmarks Bar")
        return ActionCommand { "toggle-bookmarks-bar"sv, {}, { "bookmarks"sv, "bar"sv, "setting"sv }, bookmarks_bar_state() };
    if (title == "New Mini Window")
        return ActionCommand { "new-mini-window"sv, {}, { "small"sv, "window"sv, "mini"sv } };
    return {};
}

static void add_action_commands(WebView::ElytraCommandRegistry& registry, QList<QAction*> const& actions, BrowserWindow const* window = nullptr)
{
    for (auto* action : actions) {
        if (!action || action->isSeparator() || action->menu() || !action->isVisible())
            continue;
        auto title = action_title(*action);
        if (title.isEmpty())
            continue;

        auto elytra_command = elytra_command_for_action(title);
        // A mini window has no sidebar, and nothing in it is pinned.
        if (window && window->is_elytra_mini_window() && elytra_command.has_value() && elytra_command->id.is_one_of("toggle-sidebar"sv, "pin-tab"sv, "toggle-bookmarks-bar"sv))
            continue;
        auto id = elytra_command.has_value() ? MUST(String::from_utf8(elytra_command->id)) : MUST(String::formatted("action:{}", ak_string_from_qstring(title)));
        WebView::ElytraCommand command {
            .id = move(id),
            .title = elytra_command.has_value() && !elytra_command->title.is_empty() ? MUST(String::from_utf8(elytra_command->title)) : ak_string_from_qstring(title),
            .keywords = elytra_command.has_value() ? keywords(elytra_command->keywords) : Vector<String> {},
            .shortcut = ak_string_from_qstring(action->shortcut().toString(QKeySequence::NativeText)),
            .enabled = [action = QPointer(action)] { return action && action->isEnabled(); },
            .run = [action = QPointer(action)] {
                if (action)
                    action->trigger(); },
        };
        if (elytra_command.has_value())
            command.state = MUST(String::from_utf8(elytra_command->state));
        registry.add(move(command));
    }
}

// These ask for a space or a tab in the bar, by putting their title there, which lists the commands for each of them.
static Function<void()> ask_in_bar(ElytraCommandBar& bar, StringView title)
{
    return [bar_pointer = QPointer(&bar), text = qstring_from_ak_string(MUST(String::formatted("{} {}: ", WebView::ELYTRA_COMMAND_PREFIX, title)))] {
        // NB: The bar has just closed to run this, and opens again once it has.
        QTimer::singleShot(0, bar_pointer, [bar_pointer, text] {
            if (bar_pointer)
                bar_pointer->open(ElytraCommandBar::Purpose::NewTab, text);
        });
    };
}

static void add_split_commands(WebView::ElytraCommandRegistry& registry, BrowserWindow& window, ElytraCommandBar& bar)
{
    auto& splits = window.elytra_splits();
    auto* tab = window.current_tab();
    if (!splits.is_available() || !tab)
        return;
    QPointer<BrowserWindow> window_pointer { &window };
    QPointer<Tab> tab_pointer { tab };
    auto native_text = [](QKeySequence const& sequence) {
        return ak_string_from_qstring(sequence.toString(QKeySequence::NativeText));
    };
    auto can_add_pane = [window_pointer, tab_pointer] {
        return window_pointer && tab_pointer && window_pointer->elytra_splits().can_add_pane_to(*tab_pointer);
    };

    Vector<Tab*> other_tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        if (auto* other = window.tab_at(i); splits.can_split(*tab, *other))
            other_tabs.append(other);
    }
    registry.add({
        .id = "split-with"_string,
        .title = "Split with…"_string,
        .keywords = keywords(Array { "split"sv, "view"sv, "pane"sv, "side"sv }),
        .shortcut = {},
        .enabled = [has_other_tabs = !other_tabs.is_empty()] { return has_other_tabs; },
        .run = ask_in_bar(bar, "Split with"sv),
    });
    registry.add({
        .id = "split-with-new-tab"_string,
        .title = "Split with New Tab…"_string,
        .keywords = keywords(Array { "split"sv, "view"sv, "pane"sv, "side"sv }),
        .shortcut = native_text(ElytraSplits::new_pane_shortcut()),
        .enabled = AK::move(can_add_pane),
        .run = [window_pointer] {
            // NB: The bar has just closed to run this, and opens again once it has.
            QTimer::singleShot(0, window_pointer, [window_pointer] {
                if (window_pointer)
                    window_pointer->elytra_splits().choose_new_pane();
            }); },
    });
    for (auto* other : other_tabs) {
        auto title = other->title().isEmpty() ? qstring_from_ak_string(other->url().serialize()) : other->title();
        WebView::ElytraCommand command {
            .id = MUST(String::formatted("split-with:{}", reinterpret_cast<FlatPtr>(other))),
            .title = MUST(String::formatted("Split with: {}", title)),
            .keywords = {},
            .shortcut = {},
            .enabled = {},
            .run = [window_pointer, tab_pointer, other_pointer = QPointer(other)] {
                if (window_pointer && tab_pointer && other_pointer)
                    window_pointer->elytra_splits().split(*tab_pointer, *other_pointer);
            },
        };
        command.is_listed_without_query = false;
        registry.add(move(command));
    }

    if (!splits.is_in_split(*tab))
        return;
    registry.add({
        .id = "separate-split"_string,
        .title = "Separate Split"_string,
        .keywords = keywords(Array { "split"sv, "unsplit"sv, "pane"sv, "tabs"sv }),
        .shortcut = {},
        .enabled = {},
        .run = [window_pointer, tab_pointer] {
            if (window_pointer && tab_pointer)
                window_pointer->elytra_splits().separate(*tab_pointer); },
    });
    auto is_stacked = splits.is_stacked(*tab);
    registry.add({
        .id = "toggle-stacked-split"_string,
        .title = is_stacked ? "Place Panes Side by Side"_string : "Stack Panes"_string,
        .keywords = keywords(Array { "split"sv, "vertical"sv, "horizontal"sv }),
        .shortcut = {},
        .enabled = {},
        .run = [window_pointer, tab_pointer, is_stacked] {
            if (window_pointer && tab_pointer)
                window_pointer->elytra_splits().set_stacked(*tab_pointer, !is_stacked); },
    });
    auto add_focus_command = [&](String id, String title, QKeySequence const& shortcut, int direction) {
        registry.add({
            .id = move(id),
            .title = move(title),
            .keywords = keywords(Array { "split"sv, "switch"sv }),
            .shortcut = native_text(shortcut),
            .enabled = {},
            .run = [window_pointer, direction] {
                if (window_pointer)
                    window_pointer->elytra_splits().focus_neighboring_pane(direction);
            },
        });
    };
    add_focus_command("focus-next-pane"_string, "Focus Next Pane"_string, ElytraSplits::next_pane_shortcut(), 1);
    add_focus_command("focus-previous-pane"_string, "Focus Previous Pane"_string, ElytraSplits::previous_pane_shortcut(), -1);
}

static void add_mini_window_commands(WebView::ElytraCommandRegistry& registry, ElytraMiniWindow& mini_window)
{
    auto add_command = [&](String id, String title, String shortcut, Optional<WebView::SidebarSpaceId> space_id) {
        registry.add({
            .id = move(id),
            .title = move(title),
            .keywords = keywords(Array { "tab"sv, "space"sv, "move"sv, "keep"sv }),
            .shortcut = move(shortcut),
            .enabled = {},
            .run = [mini_window = QPointer(&mini_window), space_id] {
                if (mini_window)
                    mini_window->open_in_space(space_id);
            },
        });
    };
    auto shortcut = ak_string_from_qstring(ElytraMiniWindow::open_in_space_shortcut().toString(QKeySequence::NativeText));
    auto target_space = mini_window.target_space();
    if (!target_space.has_value()) {
        add_command("open-mini-window-as-tab"_string, "Open as Tab"_string, move(shortcut), {});
        return;
    }
    for (auto const& space : Application::sidebar_store().spaces()) {
        add_command(MUST(String::formatted("open-in-space:{}", space.id)), MUST(String::formatted("Open in {}", space.name)),
            space.id == *target_space ? shortcut : String {}, space.id);
    }
}

void populate_elytra_commands(WebView::ElytraCommandRegistry& registry, BrowserWindow& window, ElytraCommandBar& bar)
{
    registry.clear();
    if (auto* mini_window = window.elytra_mini_window())
        add_mini_window_commands(registry, *mini_window);
    add_action_commands(registry, window.actions(), &window);
    if (auto* inspect_menu = Application::the().inspect_menu())
        add_action_commands(registry, inspect_menu->actions());
    // NB: The History menu also lists pages, which the bar finds as pages.
    if (auto* history_menu = Application::the().history_menu()) {
        QList<QAction*> history_actions;
        for (auto* action : history_menu->actions()) {
            if (auto title = action_title(*action); title == "View History" || title == "Clear Browsing Data…")
                history_actions.append(action);
        }
        add_action_commands(registry, history_actions);
    }

    QPointer<BrowserWindow> window_pointer { &window };
    auto current_tab = [window_pointer]() -> Tab* {
        return window_pointer ? window_pointer->current_tab() : nullptr;
    };
    auto front_tab = [window_pointer]() -> Tab* {
        return window_pointer ? window_pointer->front_tab() : nullptr;
    };
    auto sidebar_is_active = [window_pointer] { return window_pointer && window_pointer->elytra_sidebar().is_active(); };
    auto spaces_are_active = [window_pointer] { return window_pointer && window_pointer->elytra_spaces().is_active(); };

    registry.add({
        .id = "copy-url"_string,
        .title = "Copy URL"_string,
        .keywords = keywords(Array { "copy"sv, "link"sv, "address"sv }),
        .shortcut = {},
        .enabled = [front_tab] {
            auto* tab = front_tab();
            return tab && !tab->url().serialize().is_empty() && !tab->url_is_hidden(); },
        .run = [front_tab] {
            if (auto* tab = front_tab())
                QGuiApplication::clipboard()->setText(qstring_from_ak_string(MUST(String::from_byte_string(WebView::url_text_to_copy(tab->url()))))); },
    });

    if (window.elytra_peek().shown_tab()) {
        registry.add({
            .id = "open-peek-as-tab"_string,
            .title = "Open Peek as Tab"_string,
            .keywords = keywords(Array { "peek"sv, "tab"sv, "keep"sv }),
            .shortcut = ak_string_from_qstring(ElytraPeek::open_as_tab_shortcut().toString(QKeySequence::NativeText)),
            .enabled = [window_pointer] { return window_pointer && window_pointer->elytra_peek().shown_tab(); },
            .run = [window_pointer] {
                if (window_pointer)
                    window_pointer->elytra_peek().open_shown_as_tab(); },
        });
        registry.add({
            .id = "close-peek"_string,
            .title = "Close Peek"_string,
            .keywords = keywords(Array { "peek"sv, "dismiss"sv }),
            .shortcut = {},
            .enabled = [window_pointer] { return window_pointer && window_pointer->elytra_peek().shown_tab(); },
            .run = [window_pointer] {
                if (window_pointer)
                    window_pointer->elytra_peek().request_close_shown(); },
        });
    }

    auto* tab = window.current_tab();
    auto is_favorite = tab && window.elytra_sidebar().tab_is_favorite(*tab);
    registry.add({
        .id = "toggle-favorite"_string,
        .title = is_favorite ? "Remove from Favorites"_string : "Add to Favorites"_string,
        .keywords = keywords(Array { "favorite"sv, "favourite"sv, "star"sv }),
        .shortcut = {},
        .enabled = [current_tab, sidebar_is_active] { return sidebar_is_active() && current_tab(); },
        .run = [window_pointer, current_tab, is_favorite] {
            if (auto* tab = current_tab())
                window_pointer->elytra_sidebar().set_tab_favorite(*tab, !is_favorite); },
    });

    registry.add({
        .id = "clear-today"_string,
        .title = "Clear Today"_string,
        .keywords = keywords(Array { "close"sv, "tabs"sv, "today"sv }),
        .shortcut = {},
        .enabled = [sidebar_is_active] { return sidebar_is_active(); },
        .run = [window_pointer] {
            if (window_pointer)
                window_pointer->elytra_sidebar().clear_today_tabs(); },
    });

    registry.add({
        .id = "new-space"_string,
        .title = "New Space…"_string,
        .keywords = keywords(Array { "space"sv, "create"sv, "add"sv }),
        .shortcut = {},
        .enabled = [spaces_are_active] { return spaces_are_active(); },
        .run = [window_pointer] {
            if (window_pointer)
                window_pointer->elytra_spaces().create_space_with_dialog(); },
    });

    add_split_commands(registry, window, bar);
    add_elytra_settings_commands(registry, window);

    if (!window.elytra_spaces().is_active())
        return;

    auto const& store = Application::sidebar_store();
    auto current_space = window.elytra_spaces().current_space_id();
    auto tab_space = tab ? window.elytra_spaces().space_of(*tab) : Optional<WebView::SidebarSpaceId> {};
    auto has_other_spaces = store.spaces().size() > 1;

    registry.add({
        .id = "switch-to-space"_string,
        .title = "Switch to Space…"_string,
        .keywords = keywords(Array { "space"sv, "go"sv }),
        .shortcut = {},
        .enabled = [has_other_spaces] { return has_other_spaces; },
        .run = ask_in_bar(bar, "Switch to Space"sv),
    });
    registry.add({
        .id = "move-tab-to-space"_string,
        .title = "Move Tab to Space…"_string,
        .keywords = keywords(Array { "space"sv, "move"sv }),
        .shortcut = {},
        .enabled = [has_other_spaces, tab_space] { return has_other_spaces && tab_space.has_value(); },
        .run = ask_in_bar(bar, "Move Tab to Space"sv),
    });

    for (auto const& space : store.spaces()) {
        auto space_id = space.id;
        if (space_id != current_space) {
            WebView::ElytraCommand command {
                .id = MUST(String::formatted("switch-to-space:{}", space_id)),
                .title = MUST(String::formatted("Switch to Space: {}", space.name)),
                .keywords = {},
                .shortcut = {},
                .enabled = {},
                .run = [window_pointer, space_id] {
                    if (window_pointer)
                        window_pointer->elytra_spaces().switch_to_space(space_id);
                },
            };
            command.is_listed_without_query = false;
            registry.add(move(command));
        }
        if (tab_space.has_value() && space_id != *tab_space) {
            WebView::ElytraCommand command {
                .id = MUST(String::formatted("move-tab-to-space:{}", space_id)),
                .title = MUST(String::formatted("Move Tab to Space: {}", space.name)),
                .keywords = {},
                .shortcut = {},
                .enabled = {},
                .run = [window_pointer, current_tab, space_id] {
                    if (auto* tab = current_tab())
                        window_pointer->elytra_spaces().move_tab_to_space(*tab, space_id);
                },
            };
            command.is_listed_without_query = false;
            registry.add(move(command));
        }
    }
}

}
