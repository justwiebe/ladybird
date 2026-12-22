/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/Array.h>
#include <AK/CharacterTypes.h>
#include <AK/HashTable.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibDatabase/Database.h>
#include <LibURL/Parser.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static constexpr u32 SIDEBAR_SCHEMA_BASELINE_VERSION = 1u;
static constexpr u32 SIDEBAR_SCHEMA_SPACES_VERSION = 2u;
static constexpr u32 SIDEBAR_SCHEMA_TAB_ITEMS_VERSION = 3u;
static constexpr u32 SIDEBAR_SCHEMA_TAB_SPLITS_VERSION = 4u;

// Before the store kept which item each tab shows, the session's tabs did, in a column that took the Sessions schema to
// this version, past the version 14 that upstream's Sessions schema had then.
static constexpr u32 SESSIONS_SCHEMA_WITH_TAB_ITEMS_VERSION = 15u;
static constexpr u32 SESSIONS_SCHEMA_WITHOUT_TAB_ITEMS_VERSION = 14u;

// NB: The database has no NULL for these, so these stand for none: Every ID is positive.
static constexpr i64 NO_SPACE = 0;
static constexpr i64 NO_PARENT = 0;

static Atomic<bool> s_has_warned_of_write_failure { false };

SidebarStore* SidebarStore::s_the { nullptr };

static constexpr StringView color_to_string(ColorTheme color)
{
    switch (color) {
#define __ENUMERATE_COLOR_THEME(name, string) \
    case ColorTheme::name:                    \
        return string##sv;
        ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    }
    VERIFY_NOT_REACHED();
}

static ColorTheme color_from_string(StringView color)
{
#define __ENUMERATE_COLOR_THEME(name, string) \
    if (color == string##sv)                  \
        return ColorTheme::name;
    ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    return ColorTheme::Neutral;
}

String SidebarSpace::display_icon() const
{
    if (!icon.is_empty())
        return icon;
    for (auto code_point : name.code_points()) {
        if (is_ascii_space(code_point))
            continue;
        StringBuilder builder;
        builder.append_code_point(code_point);
        return MUST(MUST(builder.to_string()).to_uppercase());
    }
    return "?"_string;
}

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
        // Spaces, and which space each window and tab of the session shows, by the session store's keys for them. The
        // pinned items from before there were spaces belong to the first one.
        {
            .version = SIDEBAR_SCHEMA_SPACES_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS SidebarSpaces (
                    id INTEGER PRIMARY KEY,
                    name TEXT NOT NULL,
                    icon TEXT NOT NULL DEFAULT '',
                    color TEXT NOT NULL DEFAULT '',
                    space_order INTEGER NOT NULL
                );
                CREATE TABLE IF NOT EXISTS SidebarWindowSpaces (
                    session_window_id INTEGER PRIMARY KEY,
                    space_id INTEGER NOT NULL
                );
                CREATE TABLE IF NOT EXISTS SidebarTabSpaces (
                    session_tab_id INTEGER PRIMARY KEY,
                    space_id INTEGER NOT NULL
                );
                INSERT OR IGNORE INTO SidebarSpaces (id, name, icon, color, space_order) VALUES (1, 'Personal', '', 'neutral', 0);
            )#"sv,
        },
        // Which item each tab of the session shows, by the session store's key for the tab.
        {
            .version = SIDEBAR_SCHEMA_TAB_ITEMS_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS SidebarTabItems (
                    session_tab_id INTEGER PRIMARY KEY,
                    item_id INTEGER NOT NULL
                );
            )#"sv,
        },
        // Which split each tab of the session is a pane of, by the session store's key for the tab.
        {
            .version = SIDEBAR_SCHEMA_TAB_SPLITS_VERSION,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS SidebarTabSplits (
                    session_tab_id INTEGER PRIMARY KEY,
                    split_id INTEGER NOT NULL,
                    place INTEGER NOT NULL,
                    share INTEGER NOT NULL,
                    is_stacked INTEGER NOT NULL DEFAULT 0
                );
            )#"sv,
        },
    });

    auto outcome = TRY(database.migrate("Sidebar"sv, migrations, mode));
    if (outcome == Database::MigrationOutcome::Success && mode == Database::MigrationMode::Apply)
        TRY(take_tab_items_from_sessions_schema(database));
    return outcome;
}

// The session's tabs used to name their items in a column of their own, SessionTabs.sidebar_item_id, which took the
// Sessions schema to version 15. The items move into the store's own table, and the column goes, which puts the Sessions
// schema back at upstream's version 14, so that upstream's own version 15 can follow it.
// NB: Upstream's later versions never add this column, so a Sessions schema at version 15 with it is the store's own.
ErrorOr<void> SidebarStore::take_tab_items_from_sessions_schema(Database::Database& database)
{
    if (TRY(database.schema_version("Sessions"sv)) != SESSIONS_SCHEMA_WITH_TAB_ITEMS_VERSION)
        return {};

    auto has_column_statement = TRY(database.prepare_statement("SELECT 1 FROM pragma_table_info('SessionTabs') WHERE name = 'sidebar_item_id';"sv));
    bool has_column = false;
    TRY(database.try_execute_statement(has_column_statement, [&](auto) -> ErrorOr<void> {
        has_column = true;
        return {};
    }));
    if (!has_column)
        return {};

    return database.transaction([&]() -> ErrorOr<void> {
        TRY(database.execute_raw(ByteString::formatted(R"#(
            INSERT OR REPLACE INTO SidebarTabItems (session_tab_id, item_id)
                SELECT id, sidebar_item_id FROM SessionTabs WHERE sidebar_item_id > 0;
            ALTER TABLE SessionTabs DROP COLUMN sidebar_item_id;
            UPDATE SchemaVersions SET version = {} WHERE store = 'Sessions';
        )#",
            SESSIONS_SCHEMA_WITHOUT_TAB_ITEMS_VERSION)));
        return {};
    });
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

    statements.upsert_space = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarSpaces (id, name, icon, color, space_order)
        VALUES (?, ?, ?, ?, ?)
        ON CONFLICT(id) DO UPDATE SET
            name = excluded.name,
            icon = excluded.icon,
            color = excluded.color,
            space_order = excluded.space_order;
    )#"sv));
    statements.delete_space = TRY(database.prepare_statement("DELETE FROM SidebarSpaces WHERE id = ?;"sv));
    statements.list_spaces = TRY(database.prepare_statement("SELECT id, name, icon, color, space_order FROM SidebarSpaces ORDER BY space_order ASC, id ASC;"sv));

    statements.upsert_window_space = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarWindowSpaces (session_window_id, space_id) VALUES (?, ?)
        ON CONFLICT(session_window_id) DO UPDATE SET space_id = excluded.space_id;
    )#"sv));
    statements.delete_window_space = TRY(database.prepare_statement("DELETE FROM SidebarWindowSpaces WHERE session_window_id = ?;"sv));
    statements.list_window_spaces = TRY(database.prepare_statement("SELECT session_window_id, space_id FROM SidebarWindowSpaces;"sv));

    statements.upsert_tab_space = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarTabSpaces (session_tab_id, space_id) VALUES (?, ?)
        ON CONFLICT(session_tab_id) DO UPDATE SET space_id = excluded.space_id;
    )#"sv));
    statements.delete_tab_space = TRY(database.prepare_statement("DELETE FROM SidebarTabSpaces WHERE session_tab_id = ?;"sv));
    statements.list_tab_spaces = TRY(database.prepare_statement("SELECT session_tab_id, space_id FROM SidebarTabSpaces;"sv));

    statements.upsert_tab_item = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarTabItems (session_tab_id, item_id) VALUES (?, ?)
        ON CONFLICT(session_tab_id) DO UPDATE SET item_id = excluded.item_id;
    )#"sv));
    statements.delete_tab_item = TRY(database.prepare_statement("DELETE FROM SidebarTabItems WHERE session_tab_id = ?;"sv));
    statements.list_tab_items = TRY(database.prepare_statement("SELECT session_tab_id, item_id FROM SidebarTabItems;"sv));

    statements.upsert_tab_split = TRY(database.prepare_statement(R"#(
        INSERT INTO SidebarTabSplits (session_tab_id, split_id, place, share, is_stacked) VALUES (?, ?, ?, ?, ?)
        ON CONFLICT(session_tab_id) DO UPDATE SET
            split_id = excluded.split_id,
            place = excluded.place,
            share = excluded.share,
            is_stacked = excluded.is_stacked;
    )#"sv));
    statements.delete_tab_split = TRY(database.prepare_statement("DELETE FROM SidebarTabSplits WHERE session_tab_id = ?;"sv));
    statements.list_tab_splits = TRY(database.prepare_statement("SELECT session_tab_id, split_id, place, share, is_stacked FROM SidebarTabSplits;"sv));

    auto store = adopt_own(*new SidebarStore { database, move(statements) });
    store->load_spaces();
    store->load_items();
    store->load_session_spaces();
    return store;
}

NonnullOwnPtr<SidebarStore> SidebarStore::create_memory_only()
{
    auto store = adopt_own(*new SidebarStore {});
    store->ensure_a_space();
    return store;
}

SidebarStore::SidebarStore(Database::Database& database, Statements&& statements)
    : m_database(&database)
    , m_statements(move(statements))
{
}

SidebarStore::~SidebarStore()
{
    if (s_the == this)
        s_the = nullptr;
}

void SidebarStore::load_spaces()
{
    m_database->execute_statement(
        m_statements.list_spaces,
        [&](auto statement_id) -> ErrorOr<void> {
            auto id = m_database->result_i64_checked(statement_id, 0);
            if (id.is_error() || id.value() <= 0)
                return {};

            SidebarSpace space;
            space.id = id.value();
            space.name = m_database->result_column<String>(statement_id, 1);
            space.icon = m_database->result_column<String>(statement_id, 2);
            space.color = color_from_string(m_database->result_column<String>(statement_id, 3));
            space.order = m_database->result_column<i64>(statement_id, 4);

            m_last_used_space_id = max(m_last_used_space_id, space.id);
            m_spaces.append(move(space));
            return {};
        });

    ensure_a_space();
    // NB: Places are made whole again, from 0.
    auto before = m_spaces;
    sort_and_renumber_spaces();
    if (before.size() != m_spaces.size() || any_of(before, [&](auto const& space) { return space.order != this->space(space.id)->order; }))
        persist_all_spaces();
}

// A store always has a space, which every window can show.
void SidebarStore::ensure_a_space()
{
    if (!m_spaces.is_empty())
        return;
    auto id = m_last_used_space_id < DEFAULT_SIDEBAR_SPACE_ID ? DEFAULT_SIDEBAR_SPACE_ID : m_last_used_space_id + 1;
    m_last_used_space_id = max(m_last_used_space_id, id);
    m_spaces.append({ .id = id, .name = "Personal"_string, .icon = {}, .color = ColorTheme::Neutral, .order = 0 });
    persist_spaces({ id });
}

void SidebarStore::load_session_spaces()
{
    m_database->execute_statement(
        m_statements.list_window_spaces,
        [&](auto statement_id) -> ErrorOr<void> {
            m_window_spaces.set(m_database->result_column<i64>(statement_id, 0), m_database->result_column<i64>(statement_id, 1));
            return {};
        });
    m_database->execute_statement(
        m_statements.list_tab_spaces,
        [&](auto statement_id) -> ErrorOr<void> {
            m_tab_spaces.set(m_database->result_column<i64>(statement_id, 0), m_database->result_column<i64>(statement_id, 1));
            return {};
        });
    m_database->execute_statement(
        m_statements.list_tab_items,
        [&](auto statement_id) -> ErrorOr<void> {
            m_tab_items.set(m_database->result_column<i64>(statement_id, 0), m_database->result_column<i64>(statement_id, 1));
            return {};
        });
    m_database->execute_statement(
        m_statements.list_tab_splits,
        [&](auto statement_id) -> ErrorOr<void> {
            SidebarTabSplit split {
                .split_id = m_database->result_column<i64>(statement_id, 1),
                .place = m_database->result_column<i64>(statement_id, 2),
                .share = m_database->result_column<i64>(statement_id, 3),
                .is_stacked = m_database->result_column<bool>(statement_id, 4),
            };
            m_last_used_split_id = max(m_last_used_split_id, split.split_id);
            m_tab_splits.set(m_database->result_column<i64>(statement_id, 0), split);
            return {};
        });
}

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
        // An item of a space that is gone joins the first space, at its top level.
        if (item.space_id.has_value() && !has_space(*item.space_id)) {
            item.space_id = first_space_id();
            item.parent_folder_id = {};
            item.order = NumericLimits<i64>::max();
            repaired.append(item.id);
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

Vector<SidebarItemId> SidebarStore::tabs_in_sidebar_order(Optional<SidebarSpaceId> only_space) const
{
    Vector<SidebarItemId> tabs;
    auto append_tabs = [&](SidebarLocation location) {
        for (auto const& row : rows(location)) {
            if (item(row.id)->is_tab())
                tabs.append(row.id);
        }
    };
    append_tabs(SidebarLocation::favorites());
    if (only_space.has_value()) {
        append_tabs(SidebarLocation::pinned({}, *only_space));
        return tabs;
    }
    for (auto const& space : m_spaces)
        append_tabs(SidebarLocation::pinned({}, space.id));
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
    if (location.space_id.has_value() && !has_space(*location.space_id))
        return Error::from_string_literal("No such space");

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

Optional<SidebarSpace const&> SidebarStore::space(SidebarSpaceId id) const
{
    for (auto const& space : m_spaces) {
        if (space.id == id)
            return space;
    }
    return {};
}

Optional<SidebarSpace&> SidebarStore::mutable_space(SidebarSpaceId id)
{
    for (auto& space : m_spaces) {
        if (space.id == id)
            return space;
    }
    return {};
}

Optional<size_t> SidebarStore::index_of_space(SidebarSpaceId id) const
{
    return m_spaces.find_first_index_if([&](auto const& space) { return space.id == id; });
}

void SidebarStore::sort_and_renumber_spaces()
{
    quick_sort(m_spaces, [](auto const& a, auto const& b) {
        if (a.order != b.order)
            return a.order < b.order;
        return a.id < b.id;
    });
    for (size_t index = 0; index < m_spaces.size(); ++index)
        m_spaces[index].order = static_cast<i64>(index);
}

ErrorOr<SidebarSpaceId> SidebarStore::add_space(String name, String icon, ColorTheme color, Optional<size_t> index)
{
    auto id = ++m_last_used_space_id;
    auto position = min(index.value_or(m_spaces.size()), m_spaces.size());
    m_spaces.insert(position, { .id = id, .name = move(name), .icon = move(icon), .color = color, .order = 0 });
    for (size_t i = 0; i < m_spaces.size(); ++i)
        m_spaces[i].order = static_cast<i64>(i);
    persist_all_spaces();
    return id;
}

void SidebarStore::set_space_name(SidebarSpaceId id, String name)
{
    if (auto space = mutable_space(id); space.has_value() && space->name != name) {
        space->name = move(name);
        persist_spaces({ id });
    }
}

void SidebarStore::set_space_icon(SidebarSpaceId id, String icon)
{
    if (auto space = mutable_space(id); space.has_value() && space->icon != icon) {
        space->icon = move(icon);
        persist_spaces({ id });
    }
}

void SidebarStore::set_space_color(SidebarSpaceId id, ColorTheme color)
{
    if (auto space = mutable_space(id); space.has_value() && space->color != color) {
        space->color = color;
        persist_spaces({ id });
    }
}

ErrorOr<void> SidebarStore::move_space(SidebarSpaceId id, size_t index)
{
    auto current = index_of_space(id);
    if (!current.has_value())
        return Error::from_string_literal("No such space");
    auto space = m_spaces.take(*current);
    m_spaces.insert(min(index, m_spaces.size()), move(space));
    for (size_t i = 0; i < m_spaces.size(); ++i)
        m_spaces[i].order = static_cast<i64>(i);
    persist_all_spaces();
    return {};
}

ErrorOr<Vector<SidebarItemId>> SidebarStore::remove_space(SidebarSpaceId id)
{
    auto index = index_of_space(id);
    if (!index.has_value())
        return Error::from_string_literal("No such space");
    if (m_spaces.size() == 1)
        return Error::from_string_literal("The last space can't be removed");

    Vector<SidebarItemId> removed;
    for (auto const& row : rows(SidebarLocation::pinned({}, id)))
        removed.append(row.id);
    m_items.remove_all_matching([&](auto const& item) { return removed.contains_slow(item.id); });
    persist_removal(removed);

    m_spaces.remove(*index);
    for (size_t i = 0; i < m_spaces.size(); ++i)
        m_spaces[i].order = static_cast<i64>(i);

    Vector<SidebarSessionWindowKey> windows;
    for (auto const& [window, space_id] : m_window_spaces) {
        if (space_id == id)
            windows.append(window);
    }
    Vector<SidebarSessionTabKey> tabs;
    for (auto const& [tab, space_id] : m_tab_spaces) {
        if (space_id == id)
            tabs.append(tab);
    }
    for (auto window : windows)
        m_window_spaces.remove(window);
    for (auto tab : tabs)
        m_tab_spaces.remove(tab);

    if (m_database) {
        auto result = m_database->transaction([&]() -> ErrorOr<void> {
            TRY(m_database->try_execute_statement(m_statements.delete_space, {}, id));
            for (auto window : windows)
                TRY(m_database->try_execute_statement(m_statements.delete_window_space, {}, window));
            for (auto tab : tabs)
                TRY(m_database->try_execute_statement(m_statements.delete_tab_space, {}, tab));
            return {};
        });
        warn_of_store_delete_failure("sidebar"sv, result);
    }
    persist_all_spaces();
    return removed;
}

Optional<SidebarSpaceId> SidebarStore::window_space(SidebarSessionWindowKey window) const
{
    return m_window_spaces.get(window).copy();
}

void SidebarStore::set_window_space(SidebarSessionWindowKey window, SidebarSpaceId space_id)
{
    if (m_window_spaces.get(window) == space_id)
        return;
    m_window_spaces.set(window, space_id);
    if (!m_database)
        return;
    auto result = m_database->try_execute_statement(m_statements.upsert_window_space, {}, window, space_id);
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
}

Optional<SidebarSpaceId> SidebarStore::tab_space(SidebarSessionTabKey tab) const
{
    return m_tab_spaces.get(tab).copy();
}

void SidebarStore::set_tab_space(SidebarSessionTabKey tab, SidebarSpaceId space_id)
{
    if (m_tab_spaces.get(tab) == space_id)
        return;
    m_tab_spaces.set(tab, space_id);
    if (!m_database)
        return;
    auto result = m_database->try_execute_statement(m_statements.upsert_tab_space, {}, tab, space_id);
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
}

Optional<SidebarItemId> SidebarStore::tab_item(SidebarSessionTabKey tab) const
{
    return m_tab_items.get(tab).copy();
}

void SidebarStore::set_tab_item(SidebarSessionTabKey tab, Optional<SidebarItemId> item_id)
{
    if (m_tab_items.get(tab).copy() == item_id)
        return;
    if (item_id.has_value())
        m_tab_items.set(tab, *item_id);
    else
        m_tab_items.remove(tab);
    if (!m_database)
        return;
    auto result = item_id.has_value()
        ? m_database->try_execute_statement(m_statements.upsert_tab_item, {}, tab, *item_id)
        : m_database->try_execute_statement(m_statements.delete_tab_item, {}, tab);
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
}

Optional<SidebarTabSplit> SidebarStore::tab_split(SidebarSessionTabKey tab) const
{
    return m_tab_splits.get(tab).copy();
}

void SidebarStore::set_tab_split(SidebarSessionTabKey tab, Optional<SidebarTabSplit> split)
{
    if (m_tab_splits.get(tab).copy() == split)
        return;
    if (split.has_value())
        m_tab_splits.set(tab, *split);
    else
        m_tab_splits.remove(tab);
    if (!m_database)
        return;
    auto result = split.has_value()
        ? m_database->try_execute_statement(m_statements.upsert_tab_split, {}, tab, split->split_id, split->place, split->share, split->is_stacked)
        : m_database->try_execute_statement(m_statements.delete_tab_split, {}, tab);
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
}

void SidebarStore::forget_session_keys_except(HashTable<SidebarSessionWindowKey> const& windows, HashTable<SidebarSessionTabKey> const& tabs)
{
    Vector<SidebarSessionWindowKey> gone_windows;
    for (auto const& entry : m_window_spaces) {
        if (!windows.contains(entry.key))
            gone_windows.append(entry.key);
    }
    Vector<SidebarSessionTabKey> gone_tabs;
    for (auto const& entry : m_tab_spaces) {
        if (!tabs.contains(entry.key))
            gone_tabs.append(entry.key);
    }
    Vector<SidebarSessionTabKey> gone_tab_items;
    for (auto const& entry : m_tab_items) {
        if (!tabs.contains(entry.key))
            gone_tab_items.append(entry.key);
    }
    Vector<SidebarSessionTabKey> gone_tab_splits;
    for (auto const& entry : m_tab_splits) {
        if (!tabs.contains(entry.key))
            gone_tab_splits.append(entry.key);
    }
    for (auto tab : gone_tab_splits)
        set_tab_split(tab, {});
    for (auto window : gone_windows)
        m_window_spaces.remove(window);
    for (auto tab : gone_tabs)
        m_tab_spaces.remove(tab);
    for (auto tab : gone_tab_items)
        m_tab_items.remove(tab);

    if (!m_database || (gone_windows.is_empty() && gone_tabs.is_empty() && gone_tab_items.is_empty()))
        return;
    auto result = m_database->transaction([&]() -> ErrorOr<void> {
        for (auto window : gone_windows)
            TRY(m_database->try_execute_statement(m_statements.delete_window_space, {}, window));
        for (auto tab : gone_tabs)
            TRY(m_database->try_execute_statement(m_statements.delete_tab_space, {}, tab));
        for (auto tab : gone_tab_items)
            TRY(m_database->try_execute_statement(m_statements.delete_tab_item, {}, tab));
        return {};
    });
    warn_of_store_delete_failure("sidebar"sv, result);
}

void SidebarStore::persist_all_spaces()
{
    Vector<SidebarSpaceId> ids;
    for (auto const& space : m_spaces)
        ids.append(space.id);
    persist_spaces(ids);
}

void SidebarStore::persist_spaces(Vector<SidebarSpaceId> const& ids)
{
    if (!m_database || ids.is_empty())
        return;

    auto result = m_database->transaction([&]() -> ErrorOr<void> {
        for (auto id : ids) {
            auto space = this->space(id);
            if (!space.has_value())
                continue;
            TRY(m_database->try_execute_statement(m_statements.upsert_space, {}, space->id, space->name, space->icon, MUST(String::from_utf8(color_to_string(space->color))), space->order));
        }
        return {};
    });
    warn_of_store_write_failure("sidebar"sv, s_has_warned_of_write_failure, result);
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
