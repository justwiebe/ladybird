/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/HashTable.h>
#include <AK/QuickSort.h>
#include <LibDatabase/Database.h>
#include <LibURL/Parser.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static constexpr u32 SIDEBAR_SCHEMA_BASELINE_VERSION = 1u;

// NB: The database has no NULL for these, so these stand for none: Every ID is positive.
static constexpr i64 NO_SPACE = 0;
static constexpr i64 NO_PARENT = 0;

static Atomic<bool> s_has_warned_of_write_failure { false };

ErrorOr<Database::MigrationOutcome> SidebarStore::migrate_schema(Database::Database& database, Database::MigrationMode mode)
{
    auto migrations = to_array<Database::Migration>({
        {
            .version = SIDEBAR_SCHEMA_BASELINE_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS SidebarItems (
                    id INTEGER PRIMARY KEY,
                    space_id INTEGER NOT NULL DEFAULT 0,
                    parent_folder_id INTEGER NOT NULL DEFAULT 0,
                    kind INTEGER NOT NULL,
                    title TEXT NOT NULL,
                    home_url TEXT NOT NULL,
                    icon BLOB,
                    item_order INTEGER NOT NULL,
                    collapsed INTEGER NOT NULL DEFAULT 0
                );
            )#"sv,
        },
    });

    return database.migrate("Sidebar"sv, migrations, mode);
}

ErrorOr<NonnullOwnPtr<SidebarStore>> SidebarStore::create(Database::Database& database)
{
    Statements statements {};

    statements.upsert_item = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarItems (id, space_id, parent_folder_id, kind, title, home_url, icon, item_order, collapsed)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(id) DO UPDATE SET
            space_id = excluded.space_id,
            parent_folder_id = excluded.parent_folder_id,
            kind = excluded.kind,
            title = excluded.title,
            home_url = excluded.home_url,
            icon = excluded.icon,
            item_order = excluded.item_order,
            collapsed = excluded.collapsed;
    )#"sv));

    statements.delete_item = TRY(database.prepare_statement(R"#(
        DELETE FROM SidebarItems
        WHERE id = ?;
    )#"sv));

    statements.list_items = TRY(database.prepare_statement(R"#(
        SELECT id, space_id, parent_folder_id, kind, title, home_url, IFNULL(icon, X''), item_order, collapsed
        FROM SidebarItems
        ORDER BY item_order ASC, id ASC;
    )#"sv));

    auto store = adopt_own(*new SidebarStore { database, move(statements) });
    store->load_items();
    return store;
}

NonnullOwnPtr<SidebarStore> SidebarStore::create_memory_only()
{
    return adopt_own(*new SidebarStore {});
}

SidebarStore::SidebarStore(Database::Database& database, Statements&& statements)
    : m_database(&database)
    , m_statements(move(statements))
{
}

SidebarStore::~SidebarStore() = default;

void SidebarStore::load_items()
{
    m_database->execute_statement(
        m_statements.list_items,
        [&](auto statement_id) -> ErrorOr<void> {
            auto id = m_database->result_i64_checked(statement_id, 0);
            if (id.is_error() || id.value() <= 0)
                return {};

            auto kind = m_database->result_column<u8>(statement_id, 3);
            if (kind > to_underlying(SidebarItemKind::Split))
                return {};

            SidebarItem item;
            item.id = id.value();
            if (auto space_id = m_database->result_column<i64>(statement_id, 1); space_id != NO_SPACE)
                item.space_id = space_id;
            if (auto parent_folder_id = m_database->result_column<i64>(statement_id, 2); parent_folder_id != NO_PARENT)
                item.parent_folder_id = parent_folder_id;
            item.kind = static_cast<SidebarItemKind>(kind);
            item.title = m_database->result_column<String>(statement_id, 4);
            if (auto home_url = m_database->result_column<String>(statement_id, 5); !home_url.is_empty())
                item.home_url = URL::Parser::basic_parse(home_url);
            if (auto icon = m_database->result_column<ByteBuffer>(statement_id, 6); !icon.is_empty())
                item.icon = move(icon);
            item.order = m_database->result_column<i64>(statement_id, 7);
            item.collapsed = m_database->result_column<bool>(statement_id, 8);

            m_last_used_id = max(m_last_used_id, item.id);
            m_items.append(move(item));
            return {};
        });

    // An item whose folder is gone, or is not a folder of its space, moves to the top level of its space. A tab without a
    // URL has nothing to show, so it goes.
    Vector<SidebarItemId> repaired;
    Vector<SidebarItemId> broken;
    for (auto& item : m_items) {
        if (item.is_tab() && !item.home_url.has_value()) {
            broken.append(item.id);
            continue;
        }
        if (!item.parent_folder_id.has_value())
            continue;
        auto parent = this->item(*item.parent_folder_id);
        if (!parent.has_value() || !parent->is_folder() || parent->space_id != item.space_id || item.is_favorite() || is_in_subtree_of(item.id, *item.parent_folder_id)) {
            item.parent_folder_id = {};
            item.order = NumericLimits<i64>::max();
            repaired.append(item.id);
        }
    }
    for (auto id : broken)
        m_items.remove_first_matching([&](auto const& item) { return item.id == id; });
    persist_removal(broken);

    // NB: Places are made whole again, from 0 in each location, which also places the repaired items last.
    Vector<SidebarLocation> locations;
    for (auto const& item : m_items) {
        if (!locations.contains_slow(item.location()))
            locations.append(item.location());
    }
    Vector<SidebarItemId> changed;
    for (auto const& location : locations) {
        auto before = children_of(location);
        Vector<i64> old_orders;
        for (auto id : before)
            old_orders.append(item(id)->order);
        renumber(location);
        for (size_t i = 0; i < before.size(); ++i) {
            if (old_orders[i] != static_cast<i64>(i) || repaired.contains_slow(before[i]))
                changed.append(before[i]);
        }
    }
    persist(changed);
}

Optional<SidebarItem const&> SidebarStore::item(SidebarItemId id) const
{
    for (auto const& item : m_items) {
        if (item.id == id)
            return item;
    }
    return {};
}

Optional<SidebarItem&> SidebarStore::mutable_item(SidebarItemId id)
{
    for (auto& item : m_items) {
        if (item.id == id)
            return item;
    }
    return {};
}

Vector<SidebarItemId> SidebarStore::children_of(SidebarLocation location) const
{
    Vector<SidebarItem const*> children;
    for (auto const& item : m_items) {
        if (item.location() == location)
            children.append(&item);
    }
    quick_sort(children, [](auto const* a, auto const* b) {
        if (a->order != b->order)
            return a->order < b->order;
        return a->id < b->id;
    });

    Vector<SidebarItemId> ids;
    ids.ensure_capacity(children.size());
    for (auto const* child : children)
        ids.unchecked_append(child->id);
    return ids;
}

Vector<SidebarRow> SidebarStore::rows(SidebarLocation location, IncludeCollapsed include_collapsed) const
{
    Vector<SidebarRow> rows;
    auto append_rows = [&](auto const& self, SidebarLocation location, size_t depth) -> void {
        for (auto id : children_of(location)) {
            rows.append({ id, depth });
            auto const& child = *item(id);
            if (child.is_folder() && (include_collapsed == IncludeCollapsed::Yes || !child.collapsed))
                self(self, SidebarLocation { child.space_id, child.id }, depth + 1);
        }
    };
    append_rows(append_rows, location, 0);
    return rows;
}

Vector<SidebarItemId> SidebarStore::tabs_in_sidebar_order() const
{
    Vector<SidebarItemId> tabs;
    auto append_tabs = [&](SidebarLocation location) {
        for (auto const& row : rows(location)) {
            if (item(row.id)->is_tab())
                tabs.append(row.id);
        }
    };
    append_tabs(SidebarLocation::favorites());

    // NB: Until there are spaces, the sidebar shows the pinned items of every space there is, by space.
    Vector<SidebarSpaceId> spaces;
    for (auto const& item : m_items) {
        if (item.space_id.has_value() && !spaces.contains_slow(*item.space_id))
            spaces.append(*item.space_id);
    }
    quick_sort(spaces);
    for (auto space_id : spaces)
        append_tabs(SidebarLocation::pinned({}, space_id));
    return tabs;
}

Optional<SidebarItemId> SidebarStore::find_tab_with_home_url(URL::URL const& url) const
{
    for (auto id : tabs_in_sidebar_order()) {
        if (auto const& home_url = item(id)->home_url; home_url.has_value() && home_url->equals(url, URL::ExcludeFragment::Yes))
            return id;
    }
    return {};
}

bool SidebarStore::is_in_subtree_of(SidebarItemId folder_id, SidebarItemId candidate) const
{
    // NB: A broken tree may have a cycle, so the walk ends after as many steps as there are items.
    Optional<SidebarItemId> current = candidate;
    for (size_t steps = 0; current.has_value() && steps <= m_items.size(); ++steps) {
        if (*current == folder_id)
            return true;
        auto current_item = item(*current);
        if (!current_item.has_value())
            return false;
        current = current_item->parent_folder_id;
    }
    return current.has_value();
}

ErrorOr<void> SidebarStore::validate_location(SidebarLocation location, SidebarItemKind kind, Optional<SidebarItemId> moving_item) const
{
    if (location.space_id.has_value() && *location.space_id <= 0)
        return Error::from_string_literal("A space's ID is positive");

    // The Favorites are a grid of tiles, which has no room for folders.
    if (location.is_favorites()) {
        if (location.parent_folder_id.has_value())
            return Error::from_string_literal("The Favorites have no folders");
        if (kind == SidebarItemKind::Folder)
            return Error::from_string_literal("A folder can't be a Favorite");
        return {};
    }

    if (!location.parent_folder_id.has_value())
        return {};

    auto parent = item(*location.parent_folder_id);
    if (!parent.has_value() || !parent->is_folder())
        return Error::from_string_literal("An item can only be put in a folder");
    if (parent->space_id != location.space_id)
        return Error::from_string_literal("A folder holds only items of its own space");
    if (moving_item.has_value() && is_in_subtree_of(*moving_item, *location.parent_folder_id))
        return Error::from_string_literal("A folder can't be put in itself");
    return {};
}

Vector<SidebarItemId> SidebarStore::renumber(SidebarLocation location)
{
    auto ids = children_of(location);
    for (size_t index = 0; index < ids.size(); ++index)
        mutable_item(ids[index])->order = static_cast<i64>(index);
    return ids;
}

void SidebarStore::insert_into(SidebarItemId id, SidebarLocation location, Optional<size_t> index)
{
    auto siblings = children_of(location);
    siblings.remove_first_matching([&](auto sibling) { return sibling == id; });
    auto position = min(index.value_or(siblings.size()), siblings.size());
    siblings.insert(position, id);

    auto& item = *mutable_item(id);
    item.space_id = location.space_id;
    item.parent_folder_id = location.parent_folder_id;
    for (size_t i = 0; i < siblings.size(); ++i)
        mutable_item(siblings[i])->order = static_cast<i64>(i);
}

ErrorOr<SidebarItemId> SidebarStore::add_tab(SidebarLocation location, Optional<size_t> index, String title, URL::URL home_url, Optional<ByteBuffer> icon)
{
    TRY(validate_location(location, SidebarItemKind::Tab));

    SidebarItem item;
    item.id = ++m_last_used_id;
    item.kind = SidebarItemKind::Tab;
    item.title = move(title);
    item.home_url = move(home_url);
    item.icon = move(icon);
    item.order = NumericLimits<i64>::max();
    m_items.append(move(item));

    auto id = m_last_used_id;
    insert_into(id, location, index);
    persist(children_of(location));
    return id;
}

ErrorOr<SidebarItemId> SidebarStore::add_folder(SidebarLocation location, Optional<size_t> index, String title)
{
    TRY(validate_location(location, SidebarItemKind::Folder));

    SidebarItem item;
    item.id = ++m_last_used_id;
    item.kind = SidebarItemKind::Folder;
    item.title = move(title);
    item.order = NumericLimits<i64>::max();
    m_items.append(move(item));

    auto id = m_last_used_id;
    insert_into(id, location, index);
    persist(children_of(location));
    return id;
}

ErrorOr<void> SidebarStore::move_item(SidebarItemId id, SidebarLocation location, size_t index)
{
    auto item = mutable_item(id);
    if (!item.has_value())
        return Error::from_string_literal("No such sidebar item");
    TRY(validate_location(location, item->kind, id));

    auto old_location = item->location();
    // The folder's contents move along with it, into the other space.
    Vector<SidebarItemId> moved_contents;
    if (item->is_folder() && old_location.space_id != location.space_id) {
        for (auto const& row : rows({ item->space_id, id })) {
            mutable_item(row.id)->space_id = location.space_id;
            moved_contents.append(row.id);
        }
    }

    insert_into(id, location, index);

    auto changed = children_of(location);
    if (old_location != location)
        changed.extend(renumber(old_location));
    changed.extend(move(moved_contents));
    persist(changed);
    return {};
}

Vector<SidebarItemId> SidebarStore::remove_item(SidebarItemId id)
{
    auto item = this->item(id);
    if (!item.has_value())
        return {};

    auto location = item->location();
    Vector<SidebarItemId> removed { id };
    if (item->is_folder()) {
        for (auto const& row : rows({ item->space_id, id }))
            removed.append(row.id);
    }

    m_items.remove_all_matching([&](auto const& item) { return removed.contains_slow(item.id); });
    persist_removal(removed);
    persist(renumber(location));
    return removed;
}

void SidebarStore::set_title(SidebarItemId id, String title)
{
    if (auto item = mutable_item(id); item.has_value() && item->title != title) {
        item->title = move(title);
        persist({ id });
    }
}

void SidebarStore::set_home_url(SidebarItemId id, URL::URL home_url)
{
    if (auto item = mutable_item(id); item.has_value() && item->is_tab()) {
        item->home_url = move(home_url);
        persist({ id });
    }
}

void SidebarStore::set_icon(SidebarItemId id, Optional<ByteBuffer> icon)
{
    if (auto item = mutable_item(id); item.has_value() && item->icon != icon) {
        item->icon = move(icon);
        persist({ id });
    }
}

void SidebarStore::set_collapsed(SidebarItemId id, bool collapsed)
{
    if (auto item = mutable_item(id); item.has_value() && item->is_folder() && item->collapsed != collapsed) {
        item->collapsed = collapsed;
        persist({ id });
    }
}

void SidebarStore::persist(Vector<SidebarItemId> const& ids)
{
    if (!m_database || ids.is_empty())
        return;

    auto result = m_database->transaction([&]() -> ErrorOr<void> {
        for (auto id : ids) {
            auto item = this->item(id);
            if (!item.has_value())
                continue;

            TRY(m_database->try_execute_statement(
                m_statements.upsert_item,
                {},
                item->id,
                item->space_id.value_or(NO_SPACE),
                item->parent_folder_id.value_or(NO_PARENT),
                to_underlying(item->kind),
                item->title,
                item->home_url.has_value() ? item->home_url->serialize() : String {},
                item->icon.has_value() ? Optional<ReadonlyBytes> { item->icon->bytes() } : Optional<ReadonlyBytes> {},
                item->order,
                item->collapsed));
        }
        return {};
    });
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
}

void SidebarStore::persist_removal(Vector<SidebarItemId> const& ids)
{
    if (!m_database || ids.is_empty())
        return;

    auto result = m_database->transaction([&]() -> ErrorOr<void> {
        for (auto id : ids)
            TRY(m_database->try_execute_statement(m_statements.delete_item, {}, id));
        return {};
    });
    warn_of_store_delete_failure("sidebar"sv, result);
}

}
