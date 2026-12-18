/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibDatabase/Forward.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

using SidebarItemId = i64;
using SidebarSpaceId = i64;

// Until there are spaces, every pinned item belongs to this one.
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

// Holds the tree of Favorites and pinned items, in memory and, unless it is memory only, in the database, which every
// change is written to at once.
class WEBVIEW_API SidebarStore {
    AK_MAKE_NONCOPYABLE(SidebarStore);
    AK_MAKE_NONMOVABLE(SidebarStore);

public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database&, Database::MigrationMode = Database::MigrationMode::Apply);

    static ErrorOr<NonnullOwnPtr<SidebarStore>> create(Database::Database&);
    static NonnullOwnPtr<SidebarStore> create_memory_only();

    ~SidebarStore();

    bool is_persistent() const { return m_database; }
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
    // Every tab, the Favorites first and then the pinned tabs, in the order the sidebar shows them.
    Vector<SidebarItemId> tabs_in_sidebar_order() const;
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

private:
    struct Statements {
        Database::StatementID upsert_item { 0 };
        Database::StatementID delete_item { 0 };
        Database::StatementID list_items { 0 };
    };

    SidebarStore() = default;
    SidebarStore(Database::Database&, Statements&&);

    void load_items();

    Optional<SidebarItem&> mutable_item(SidebarItemId);
    ErrorOr<void> validate_location(SidebarLocation, SidebarItemKind, Optional<SidebarItemId> moving_item = {}) const;
    bool is_in_subtree_of(SidebarItemId folder_id, SidebarItemId candidate) const;
    // Gives the items of a location their places, from 0 in their current order, and returns their IDs in that order.
    Vector<SidebarItemId> renumber(SidebarLocation);
    void insert_into(SidebarItemId, SidebarLocation, Optional<size_t> index);

    void persist(Vector<SidebarItemId> const&);
    void persist_removal(Vector<SidebarItemId> const&);

    RefPtr<Database::Database> m_database;
    Statements m_statements;

    Vector<SidebarItem> m_items;
    SidebarItemId m_last_used_id { 0 };
};

}
