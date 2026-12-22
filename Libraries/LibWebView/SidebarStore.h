/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibDatabase/Forward.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>
#include <LibWebView/Settings.h>

namespace WebView {

using SidebarItemId = i64;
using SidebarSpaceId = i64;

// The space that every store starts with, and that the pinned items from before there were spaces belong to.
static constexpr SidebarSpaceId DEFAULT_SIDEBAR_SPACE_ID = 1;

enum class SidebarItemKind : u8 {
    Tab = 0,
    Folder = 1,
    // NB: Reserved for split views, which hold several tabs in one item.
    Split = 2,
};

// Where an item sits: among the Favorites, which belong to no space, or among a space's pinned items, at their top
// level or in a folder.
struct WEBVIEW_API SidebarLocation {
    static SidebarLocation favorites() { return {}; }
    static SidebarLocation pinned(Optional<SidebarItemId> parent_folder_id = {}, SidebarSpaceId space_id = DEFAULT_SIDEBAR_SPACE_ID)
    {
        return { space_id, parent_folder_id };
    }

    bool is_favorites() const { return !space_id.has_value(); }
    bool operator==(SidebarLocation const&) const = default;

    Optional<SidebarSpaceId> space_id;
    Optional<SidebarItemId> parent_folder_id;
};

// An entry of the sidebar above its divider. A pinned tab exists whether or not a live tab shows it, and remembers the
// URL it was pinned at.
struct WEBVIEW_API SidebarItem {
    SidebarLocation location() const { return { space_id, parent_folder_id }; }
    bool is_favorite() const { return !space_id.has_value(); }
    bool is_folder() const { return kind == SidebarItemKind::Folder; }
    bool is_tab() const { return kind == SidebarItemKind::Tab; }

    SidebarItemId id { 0 };
    Optional<SidebarSpaceId> space_id;
    Optional<SidebarItemId> parent_folder_id;
    SidebarItemKind kind { SidebarItemKind::Tab };
    String title;
    Optional<URL::URL> home_url;
    // The item's favicon, as a PNG.
    Optional<ByteBuffer> icon;
    // The item's place among the items of its location, from 0.
    i64 order { 0 };
    bool collapsed { false };
};

struct SidebarRow {
    SidebarItemId id { 0 };
    size_t depth { 0 };
};

// A named set of pinned items and tabs, of which each window shows one. Its color is one of the color themes' tints,
// which the window's sidebar takes on while it shows the space. Neutral follows the application's color theme.
struct WEBVIEW_API SidebarSpace {
    // The emoji or the few characters that stand for the space in its switcher, or else its name's first letter.
    String display_icon() const;

    SidebarSpaceId id { 0 };
    String name;
    String icon;
    ColorTheme color { ColorTheme::Neutral };
    // The space's place among the spaces, from 0.
    i64 order { 0 };
};

// The keys that the session store gives its windows and tabs, by which the store remembers which space each shows.
using SidebarSessionWindowKey = i64;
using SidebarSessionTabKey = i64;

// A tab's place in a split, whose panes are the tabs with the same split ID.
struct SidebarTabSplit {
    bool operator==(SidebarTabSplit const&) const = default;

    i64 split_id { 0 };
    // The pane's place in the split, from 0.
    i64 place { 0 };
    // How large the pane is, next to the shares of the split's other panes.
    i64 share { 0 };
    // Whether the panes lie on top of each other, rather than side by side.
    bool is_stacked { false };
};

// Holds the tree of Favorites and pinned items, in memory and, unless it is memory only, in the database, which every
// change is written to at once.
class WEBVIEW_API SidebarStore {
    AK_MAKE_NONCOPYABLE(SidebarStore);
    AK_MAKE_NONMOVABLE(SidebarStore);

public:
    AK_ALLOC_WITH_KMALLOC;

    // Migrates the store's own schema, and then takes the store's data out of the Sessions schema, where an earlier
    // version of the store kept it (see take_tab_items_from_sessions_schema()).
    // NB: Call this before the session store migrates its schema, which is then back at a version that it knows.
    static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database&, Database::MigrationMode = Database::MigrationMode::Apply);

    static ErrorOr<NonnullOwnPtr<SidebarStore>> create(Database::Database&);
    static NonnullOwnPtr<SidebarStore> create_memory_only();

    ~SidebarStore();

    // NB: The store that the browser's sidebar and its settings page share, once the browser has made it.
    static SidebarStore* the() { return s_the; }
    static void set_the(SidebarStore* store) { s_the = store; }

    bool is_persistent() const { return m_database; }
    // Whether there are no items. There is always at least one space.
    bool is_empty() const { return m_items.is_empty(); }

    Optional<SidebarItem const&> item(SidebarItemId) const;
    bool contains(SidebarItemId id) const { return item(id).has_value(); }

    // The items of a location, in order.
    Vector<SidebarItemId> children_of(SidebarLocation) const;

    enum class IncludeCollapsed : u8 {
        No,
        Yes,
    };
    // The items of a location and of the folders in it, depth first, with each folder before its contents.
    Vector<SidebarRow> rows(SidebarLocation, IncludeCollapsed = IncludeCollapsed::Yes) const;
    // Every tab, the Favorites first and then the pinned tabs, in the order the sidebar shows them: those of one space,
    // or of every space, space by space.
    Vector<SidebarItemId> tabs_in_sidebar_order(Optional<SidebarSpaceId> = {}) const;
    Optional<SidebarItemId> find_tab_with_home_url(URL::URL const&) const;

    // An index past the end of the location puts the item at its end.
    ErrorOr<SidebarItemId> add_tab(SidebarLocation, Optional<size_t> index, String title, URL::URL home_url, Optional<ByteBuffer> icon = {});
    ErrorOr<SidebarItemId> add_folder(SidebarLocation, Optional<size_t> index, String title);

    // The index is the item's place among the location's other items, so it doesn't count the item in its old place.
    ErrorOr<void> move_item(SidebarItemId, SidebarLocation, size_t index);

    // Removes the item and, for a folder, everything in it. Returns the IDs of the items that were removed.
    Vector<SidebarItemId> remove_item(SidebarItemId);

    void set_title(SidebarItemId, String);
    void set_home_url(SidebarItemId, URL::URL);
    void set_icon(SidebarItemId, Optional<ByteBuffer>);
    void set_collapsed(SidebarItemId, bool);

    // The spaces, in order.
    Vector<SidebarSpace> const& spaces() const { return m_spaces; }
    Optional<SidebarSpace const&> space(SidebarSpaceId) const;
    bool has_space(SidebarSpaceId id) const { return space(id).has_value(); }
    SidebarSpaceId first_space_id() const { return m_spaces.first().id; }
    Optional<size_t> index_of_space(SidebarSpaceId) const;

    // An index past the end puts the space last.
    ErrorOr<SidebarSpaceId> add_space(String name, String icon, ColorTheme, Optional<size_t> index = {});
    void set_space_name(SidebarSpaceId, String);
    void set_space_icon(SidebarSpaceId, String);
    void set_space_color(SidebarSpaceId, ColorTheme);
    ErrorOr<void> move_space(SidebarSpaceId, size_t index);
    // Removes the space with its pinned items and folders, and forgets which windows and tabs showed it. The last space
    // stays. Returns the IDs of the items that were removed.
    ErrorOr<Vector<SidebarItemId>> remove_space(SidebarSpaceId);

    // Which space a session's window shows, and which space each of its tabs belongs to, so that launch restore brings
    // them back on their spaces.
    Optional<SidebarSpaceId> window_space(SidebarSessionWindowKey) const;
    void set_window_space(SidebarSessionWindowKey, SidebarSpaceId);
    Optional<SidebarSpaceId> tab_space(SidebarSessionTabKey) const;
    void set_tab_space(SidebarSessionTabKey, SidebarSpaceId);
    // Which Favorite or pinned item each tab of the session shows, so that launch restore brings the tab back showing it.
    Optional<SidebarItemId> tab_item(SidebarSessionTabKey) const;
    void set_tab_item(SidebarSessionTabKey, Optional<SidebarItemId>);
    // Which split each tab of the session is a pane of, so that launch restore brings the split back.
    Optional<SidebarTabSplit> tab_split(SidebarSessionTabKey) const;
    void set_tab_split(SidebarSessionTabKey, Optional<SidebarTabSplit>);
    // An ID that no split has had while the store was open, nor any split that it remembers.
    i64 new_split_id() { return ++m_last_used_split_id; }
    // Forgets the windows and tabs that the session no longer has.
    void forget_session_keys_except(HashTable<SidebarSessionWindowKey> const& windows, HashTable<SidebarSessionTabKey> const& tabs);

    // Called by those that change the spaces from outside the browser's windows, such as the settings page, for the
    // windows to show the change.
    Function<void()> on_spaces_changed_elsewhere;

private:
    struct Statements {
        Database::StatementID upsert_item { 0 };
        Database::StatementID delete_item { 0 };
        Database::StatementID list_items { 0 };
        Database::StatementID upsert_space { 0 };
        Database::StatementID delete_space { 0 };
        Database::StatementID list_spaces { 0 };
        Database::StatementID upsert_window_space { 0 };
        Database::StatementID delete_window_space { 0 };
        Database::StatementID list_window_spaces { 0 };
        Database::StatementID upsert_tab_space { 0 };
        Database::StatementID delete_tab_space { 0 };
        Database::StatementID list_tab_spaces { 0 };
        Database::StatementID upsert_tab_item { 0 };
        Database::StatementID delete_tab_item { 0 };
        Database::StatementID list_tab_items { 0 };
        Database::StatementID upsert_tab_split { 0 };
        Database::StatementID delete_tab_split { 0 };
        Database::StatementID list_tab_splits { 0 };
    };

    static ErrorOr<void> take_tab_items_from_sessions_schema(Database::Database&);

    SidebarStore() = default;
    SidebarStore(Database::Database&, Statements&&);

    void load_spaces();
    void load_items();
    void load_session_spaces();
    void ensure_a_space();

    Optional<SidebarItem&> mutable_item(SidebarItemId);
    ErrorOr<void> validate_location(SidebarLocation, SidebarItemKind, Optional<SidebarItemId> moving_item = {}) const;
    bool is_in_subtree_of(SidebarItemId folder_id, SidebarItemId candidate) const;
    // Gives the items of a location their places, from 0 in their current order, and returns their IDs in that order.
    Vector<SidebarItemId> renumber(SidebarLocation);
    void insert_into(SidebarItemId, SidebarLocation, Optional<size_t> index);

    void persist(Vector<SidebarItemId> const&);
    void persist_removal(Vector<SidebarItemId> const&);
    Optional<SidebarSpace&> mutable_space(SidebarSpaceId);
    void sort_and_renumber_spaces();
    void persist_spaces(Vector<SidebarSpaceId> const&);
    void persist_all_spaces();

    static SidebarStore* s_the;

    RefPtr<Database::Database> m_database;
    Statements m_statements;

    Vector<SidebarItem> m_items;
    SidebarItemId m_last_used_id { 0 };

    Vector<SidebarSpace> m_spaces;
    SidebarSpaceId m_last_used_space_id { 0 };
    HashMap<SidebarSessionWindowKey, SidebarSpaceId> m_window_spaces;
    HashMap<SidebarSessionTabKey, SidebarSpaceId> m_tab_spaces;
    HashMap<SidebarSessionTabKey, SidebarItemId> m_tab_items;
    HashMap<SidebarSessionTabKey, SidebarTabSplit> m_tab_splits;
    i64 m_last_used_split_id { 0 };
};

}
