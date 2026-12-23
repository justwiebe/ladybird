/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibWebView/SidebarStore.h>
#include <UI/Qt/SessionStore.h>

#include <QObject>
#include <QPointer>

class QMenu;
class QAction;
class QWheelEvent;

namespace Ladybird {

class BrowserWindow;
class ElytraSpaceSwitcher;
class Tab;

// The spaces of a window of the Elytra layout. The window shows one space at a time: the Favorites, which every space
// shares, and the space's own pinned items and Today tabs. The tabs of the other spaces stay alive, out of the tab strip,
// until their space is shown again.
//
// NB: The tab strip only ever holds the shown space's tabs, so that the window's and the tab bar's code, which counts and
//     indexes the strip's tabs, needs to know nothing of spaces.
class ElytraSpaces final : public QObject {
    Q_OBJECT

public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSpaces(BrowserWindow&);
    virtual ~ElytraSpaces() override;

    // Hooks for the window.
    // As the window starts to show what the sidebar store holds: the shown space's tabs come into the strip, and the
    // others' leave it.
    void will_sync_with_sidebar_store();
    // The session keeps the tabs that are out of the strip, after those in it.
    void append_hidden_session_tabs(Vector<SessionTabId>&) const;
    // Whether the window stays open as its last shown tab closes, with a new tab, as other spaces still have tabs.
    bool keeps_window_open_without_tabs();

    bool is_active() const;
    WebView::SidebarSpaceId current_space_id() const;
    // Where a tab that is pinned in this window goes: among the shown space's pinned items, or in one of its folders.
    WebView::SidebarLocation pinned_location(Optional<WebView::SidebarItemId> parent_folder_id = {}) const;

    enum class Transition : u8 {
        None,
        Slide,
    };
    void switch_to_space(WebView::SidebarSpaceId, Transition = Transition::Slide);
    void switch_to_space_at(size_t index, Transition = Transition::Slide);
    void switch_to_neighboring_space(int direction);

    // The space a tab belongs to. A Favorite belongs to none, as every space shows it.
    Optional<WebView::SidebarSpaceId> space_of(Tab const&) const;
    bool tab_is_hidden(Tab const&) const;
    Vector<Tab*> hidden_tabs() const;
    void move_tab_to_space(Tab&, WebView::SidebarSpaceId);
    // A Favorite that is unpinned joins the space the window shows.
    void take_into_shown_space(Tab&);
    // The live tab of another window, such as a mini window, becomes the last of the space's Today tabs, and is shown. A
    // window that is still without tabs starts on the space.
    void take_tab_of_window(BrowserWindow& source, Tab&, Optional<WebView::SidebarSpaceId>);
    // The tabs that were selected in the window, the last one first. This is kept in memory only.
    Vector<Tab*> recently_used_tabs() const;

    enum class Confirm : u8 {
        No,
        Yes,
    };
    void create_space_with_dialog(Tab* tab_to_move = nullptr);
    void edit_space_with_dialog(WebView::SidebarSpaceId);
    void set_space_color(WebView::SidebarSpaceId, WebView::ColorTheme);
    void move_space(WebView::SidebarSpaceId, int offset);
    // Deleting a space deletes its pinned items, and closes its tabs in every window. The windows that show it go to
    // a neighboring space.
    void delete_space(WebView::SidebarSpaceId, Confirm = Confirm::Yes);

    void show_space_context_menu(Optional<WebView::SidebarSpaceId>, QPoint global_position);
    // Adds "Move to Space" to a tab's context menu, after the given action.
    void add_to_tab_context_menu(Tab&, QMenu&, QAction* after);

    ElytraSpaceSwitcher* switcher() const { return m_switcher; }

private:
    virtual bool eventFilter(QObject*, QEvent*) override;

    WebView::SidebarStore& store() const;
    void initialize();
    void tabs_did_change();
    void current_tab_did_change();
    void assign_space(Tab&, WebView::SidebarSpaceId);
    void persist_tab_spaces();
    void persist_window_space();
    Optional<WebView::SidebarSpaceId> desired_space_of(Tab&);
    void show_current_space(bool select_replacement);
    void hide_tab(Tab&);
    void show_hidden_tab(Tab&);
    void show_every_tab();
    void close_tabs_of_removed_spaces();
    Tab* replacement_tab() const;
    void update_chrome();
    bool handle_wheel(QWheelEvent&);

    BrowserWindow& m_window;
    QWidget* m_hidden_tab_holder { nullptr };
    ElytraSpaceSwitcher* m_switcher { nullptr };

    bool m_initialized { false };
    bool m_is_switching { false };
    bool m_is_moving_tabs { false };
    bool m_tab_space_write_is_pending { false };
    WebView::SidebarSpaceId m_current_space { WebView::DEFAULT_SIDEBAR_SPACE_ID };
    size_t m_current_space_index { 0 };
    Optional<WebView::SidebarSpaceId> m_tinted_space;
    Optional<WebView::ColorTheme> m_tint;

    HashMap<Tab const*, WebView::SidebarSpaceId> m_tab_spaces;
    Vector<QPointer<Tab>> m_hidden_tabs;
    HashMap<WebView::SidebarSpaceId, QPointer<Tab>> m_last_active_tabs;
    Vector<QPointer<Tab>> m_recently_used_tabs;

    // A two-finger swipe across the sidebar goes to the next or the previous space, once per swipe.
    qreal m_swipe_distance { 0 };
    bool m_swipe_switched { false };
    qint64 m_last_swipe_event_time { 0 };
};

}
