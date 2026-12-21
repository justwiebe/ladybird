/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <LibDatabase/Forward.h>
#include <LibWebView/SidebarStore.h>
#include <UI/Qt/Elytra/ElytraSidebarSections.h>
#include <UI/Qt/SessionStore.h>

#include <QObject>
#include <QPoint>

class QAction;
class QMenu;

namespace Ladybird {

class BrowserWindow;
class Tab;

// The Favorites and pinned items of a window of the Elytra layout. The application's sidebar store holds them, and every
// window that isn't private shows them. A pinned tab shows one of them, and closing it unloads it rather than closing
// it. The sidebar also has folders for the pinned items, and a divider above Today's tabs, with a Clear button.
//
// NB: The window owns this, and calls into it from its hooks (marked "Elytra:").
class ElytraSidebar final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSidebar(BrowserWindow&);

    // Whether the window shows the sidebar's items: it is of the Elytra layout, and neither private nor a popup.
    bool is_active() const;
    bool tab_is_pinned_item(Tab const&) const;
    bool tab_is_favorite(Tab const&) const;
    bool tab_is_away_from_pinned_url(Tab const&) const;
    bool tab_is_away_from_pinned_site(Tab const&) const;
    void set_tab_favorite(Tab&, bool);
    void go_back_to_pinned_url(Tab&);
    void set_pinned_url_to_current_page(Tab&);
    void drop_tab_in_sidebar(Tab&, SidebarDropTarget);
    void clear_today_tabs();
    // Shows what the store holds: a tab for each item, in the store's order, and no item for a tab whose item is gone.
    void sync_with_sidebar_store();

    // Hooks for the window.
    // In the Elytra layout, pinning a tab makes it one of the sidebar's items. Returns whether it did.
    bool pin_tab_as_item(Tab&);
    // Unpinning a tab that shows one of the sidebar's items deletes the item, in every window, and leaves the tab among
    // Today's tabs. The other windows show the change once the window has unpinned the tab.
    class [[nodiscard]] ItemRemoval {
        AK_MAKE_NONCOPYABLE(ItemRemoval);
        AK_MAKE_NONMOVABLE(ItemRemoval);

    public:
        ~ItemRemoval();

    private:
        friend class ElytraSidebar;
        explicit ItemRemoval(bool removed)
            : m_removed(removed)
        {
        }
        bool m_removed { false };
    };
    ItemRemoval will_unpin_tab(Tab&);
    // Closing a Favorite or a pinned item unloads it, and its row stays. Returns whether it did.
    bool close_tab_unloads_it(int index, SessionStore::KeepForReopening);
    // A pinned tab has no close button, but for a pinned item that has loaded, which closing unloads.
    bool tab_has_close_button(Tab const&) const;
    // Launch restore brings a tab back showing the item it showed.
    bool restored_tab_has_item(RestoredSessionTab const&) const;
    void restore_item_of_tab(Tab&, RestoredSessionTab const&);
    // Adds the sidebar's entries to a tab's context menu, after its Pin Tab item, and updates them, and the Move to New
    // Window item, whenever the menu shows.
    void add_to_tab_context_menu(Tab&, QMenu&, QAction* pin_tab_action, QAction* move_to_new_window_action);

private:
    bool shows_sidebar_items() const;
    Optional<WebView::SidebarItem const&> sidebar_item_of(Tab const&) const;
    void bind_tab_to_sidebar_item(Tab&, Optional<WebView::SidebarItemId>);
    void pin_tab_in_sidebar(Tab&, WebView::SidebarLocation, Optional<size_t> index);
    Tab& create_tab_for_sidebar_item(WebView::SidebarItem const&, int index);
    void unload_pinned_tab(Tab&);
    void populate_move_to_folder_menu(Tab&, QMenu&);
    void create_sidebar_folder(Optional<WebView::SidebarItemId> parent_folder_id, Tab* tab_to_move);
    void rename_sidebar_folder(WebView::SidebarItemId);
    void delete_sidebar_folder(WebView::SidebarItemId);
    void toggle_sidebar_folder(WebView::SidebarItemId);
    void show_sidebar_folder_context_menu(WebView::SidebarItemId, QPoint global_position);
    void show_sidebar_divider_context_menu(QPoint global_position);
    QMenu* reset_sidebar_menu();

    BrowserWindow& m_window;
    QMenu* m_sidebar_menu { nullptr };
    bool m_is_syncing_with_sidebar_store { false };
};

// The application's sidebar store, kept beside the session in its database. Its schema is migrated before the session
// store's, as it takes its own data out of the Sessions schema (see WebView::SidebarStore::migrate_schema()).
ErrorOr<Database::MigrationOutcome> migrate_elytra_sidebar_schema(Database::Database&);
OwnPtr<WebView::SidebarStore> create_elytra_sidebar_store(Database::Database&, ErrorOr<Database::MigrationOutcome> const& migration);

// In the Elytra layout, Ctrl/Cmd+D pins the current tab, or unpins it, as in Arc. Bookmarking keeps the star in the
// address field and the Bookmarks menu.
QAction* create_elytra_toggle_pin_tab_action(QObject& parent);
void update_elytra_toggle_pin_tab_action(QAction&, BrowserWindow*);
void update_elytra_toggle_bookmark_shortcut(QAction& toggle_bookmark_action);

}
