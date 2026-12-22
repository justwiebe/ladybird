/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Vector.h>
#include <LibWebView/ElytraCommandBar.h>
#include <UI/Qt/Popover.h>

#include <QPointer>
#include <QRect>
#include <QString>

class QAction;
class QEvent;
class QFont;
class QLineEdit;
class QScrollArea;

namespace Ladybird {

class BrowserWindow;
class ElytraCommandBarList;
class SuggestionProvider;
class Tab;

// The Elytra layout's Command Bar: one field, centered over the page, that finds the window's tabs in every space, then
// history, bookmarks, Favorites and pinned items, then the web, and runs the browser's commands. Ctrl/Cmd+T opens it,
// Ctrl/Cmd+L opens it on the current tab's address, and View ▸ Search Tabs… opens it on the window's tabs alone.
//
// NB: The window doesn't know of it: the bar is one of its children, made the first time it opens (for_window()).
class ElytraCommandBar final : public Popover {
public:
    AK_ALLOC_WITH_KMALLOC;

    enum class Purpose : u8 {
        // Return opens a new tab, or switches to the tab that shows the page.
        NewTab,
        // Return loads the page in the tab whose address the bar shows.
        EditLocation,
        // Only the window's tabs, and those closed recently.
        SearchTabs,
        // What is chosen shows in a new pane beside the current tab: one of the window's tabs, or a page in a new tab.
        NewPane,
    };

    static ElytraCommandBar& for_window(BrowserWindow&);
    static ElytraCommandBar* existing_for_window(BrowserWindow const&);
    // Whether the window is in the Elytra layout, where the bar takes the place of the address field and the all-tabs
    // list.
    static bool is_available_in(BrowserWindow const&);

    explicit ElytraCommandBar(BrowserWindow&);
    virtual ~ElytraCommandBar() override;

    void open(Purpose, QString const& text = {});
    Purpose purpose() const { return m_purpose; }

    QLineEdit& field() const { return *m_field; }
    Vector<WebView::ElytraCommandBarResult> const& results() const { return m_results; }
    Optional<size_t> selected_index() const;
    // Runs the selected row, or loads the text when no row is selected.
    void activate_selected();
    void activate(size_t index);

private:
    virtual void showEvent(QShowEvent*) override;
    virtual void hideEvent(QHideEvent*) override;
    virtual bool eventFilter(QObject*, QEvent*) override;
    virtual void changeEvent(QEvent*) override;

    void update_chrome_style();
    void place_over_page();
    void text_changed();
    void update_results(bool keep_selection);
    void received_suggestions(u64 query_id, Vector<WebView::AutocompleteSuggestion>);
    void move_selection(int delta);
    void complete_selected();
    void update_accessible_description();
    Vector<WebView::ElytraCommandBarTab> tab_candidates();
    Vector<WebView::ElytraCommandBarClosedTab> closed_tab_candidates() const;
    Vector<WebView::ElytraCommandBarResult> suggested_results(ReadonlySpan<WebView::ElytraCommandBarTab>) const;
    void switch_to_tab(Tab&);
    QString tab_hint() const;
    void load_text(QString const&);
    void run_command(String const& id);

    BrowserWindow& m_window;
    Purpose m_purpose { Purpose::NewTab };
    // The tab that the bar is about: the one whose address it edits, or the one that gets a pane beside it.
    QPointer<Tab> m_location_tab;
    QString m_seeded_text;

    QLineEdit* m_field { nullptr };
    QScrollArea* m_scroll_area { nullptr };
    ElytraCommandBarList* m_list { nullptr };

    NonnullOwnPtr<WebView::ElytraCommandRegistry> m_commands;
    OwnPtr<SuggestionProvider> m_suggestion_provider;
    u64 m_next_query_id { 1 };
    u64 m_query_id { 0 };
    Vector<WebView::AutocompleteSuggestion> m_suggestions;

    HashMap<u64, QPointer<Tab>> m_tabs;
    Vector<WebView::ElytraCommandBarResult> m_results;
    bool m_selection_is_explicit { false };
};

// Where the texts of a row go in the room it has for them, and what is left of them there. The trailing text sits at the
// end, in a third of the room at most, and a text elides only once it is wider than the room it can have.
struct ElytraCommandBarRowLayout {
    QString title;
    QRect title_rect;
    QString detail;
    QRect detail_rect;
    QString trailing;
    QRect trailing_rect;
};
ElytraCommandBarRowLayout lay_out_elytra_command_bar_row(QRect const& room, QString const& title, QString const& detail, QString const& trailing, QFont const& title_font, QFont const& detail_font);

// Hooks for the application's actions.
// In the Elytra layout, Ctrl/Cmd+T opens the Command Bar, and New Tab, for a blank tab, moves to Ctrl/Cmd+Alt+N.
QAction* create_elytra_command_bar_action(QObject& parent);
void update_elytra_command_bar_actions(QAction& command_bar_action, QAction& new_tab_action);
// The sidebar's New Tab row opens the Command Bar in the Elytra layout too.
void update_elytra_new_tab_button(BrowserWindow&);
// Open Location… (Ctrl/Cmd+L) and Search Tabs… open the Command Bar in the Elytra layout. Return whether they did.
bool open_elytra_command_bar_for_location();
bool open_elytra_command_bar_for_tabs();

// Hook for a tab. In the Elytra layout, the address field in the sidebar shows the address, and a click on it opens the
// Command Bar. Returns whether the bar took the event.
bool elytra_command_bar_takes_location_edit_event(Tab&, QEvent&);
// Hook for a tab. In the Elytra layout, giving the address field the keyboard, as for a new blank tab, opens the Command
// Bar on the tab's address instead. Returns whether it did, or will once the window is active.
bool open_elytra_command_bar_for_location_editor(Tab&);

}
