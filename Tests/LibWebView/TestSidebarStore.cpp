/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <LibDatabase/Database.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/SidebarStore.h>

using WebView::SidebarItemId;
using WebView::SidebarLocation;
using WebView::SidebarStore;

static NonnullRefPtr<Database::Database> create_database()
{
    return MUST(Database::Database::create_memory_backed());
}

static NonnullOwnPtr<SidebarStore> create_store(Database::Database& database)
{
    EXPECT_EQ(MUST(SidebarStore::migrate_schema(database)), Database::MigrationOutcome::Success);
    return MUST(SidebarStore::create(database));
}

static URL::URL url(StringView spec)
{
    return URL::Parser::basic_parse(spec).release_value();
}

static SidebarItemId add_tab(SidebarStore& store, SidebarLocation location, StringView spec, Optional<size_t> index = {})
{
    return MUST(store.add_tab(location, index, MUST(String::from_utf8(spec)), url(spec)));
}

static Vector<SidebarItemId> ids(Vector<WebView::SidebarRow> const& rows)
{
    Vector<SidebarItemId> result;
    for (auto const& row : rows)
        result.append(row.id);
    return result;
}

TEST_CASE(tabs_are_created_in_their_locations)
{
    auto store = SidebarStore::create_memory_only();

    auto favorite = add_tab(*store, SidebarLocation::favorites(), "https://mail.example/"sv);
    auto pinned = add_tab(*store, SidebarLocation::pinned(), "https://docs.example/"sv);
    auto folder = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Work"_string));
    auto in_folder = add_tab(*store, SidebarLocation::pinned(folder), "https://tracker.example/"sv);

    EXPECT(store->item(favorite)->is_favorite());
    EXPECT(!store->item(pinned)->is_favorite());
    EXPECT_EQ(store->item(pinned)->space_id, WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT(store->item(folder)->is_folder());
    EXPECT_EQ(store->item(in_folder)->parent_folder_id, folder);
    EXPECT_EQ(store->item(in_folder)->home_url, url("https://tracker.example/"sv));

    EXPECT_EQ(store->children_of(SidebarLocation::favorites()), (Vector<SidebarItemId> { favorite }));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { pinned, folder }));
    EXPECT_EQ(store->tabs_in_sidebar_order(), (Vector<SidebarItemId> { favorite, pinned, in_folder }));
    EXPECT_EQ(store->find_tab_with_home_url(url("https://docs.example/"sv)), pinned);
}

TEST_CASE(invalid_locations_are_refused)
{
    auto store = SidebarStore::create_memory_only();

    auto tab = add_tab(*store, SidebarLocation::pinned(), "https://example.com/"sv);
    auto folder = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Folder"_string));

    // The Favorites are a grid, without folders.
    EXPECT(store->add_folder(SidebarLocation::favorites(), {}, "Folder"_string).is_error());
    EXPECT(store->move_item(folder, SidebarLocation::favorites(), 0).is_error());
    // Only a folder holds items.
    EXPECT(store->add_tab(SidebarLocation::pinned(tab), {}, "Tab"_string, url("https://example.org/"sv)).is_error());
    EXPECT(store->add_tab(SidebarLocation::pinned(1234), {}, "Tab"_string, url("https://example.org/"sv)).is_error());
    // A folder can't hold itself.
    EXPECT(store->move_item(folder, SidebarLocation::pinned(folder), 0).is_error());
    auto inner = MUST(store->add_folder(SidebarLocation::pinned(folder), {}, "Inner"_string));
    EXPECT(store->move_item(folder, SidebarLocation::pinned(inner), 0).is_error());
    EXPECT(store->move_item(9999, SidebarLocation::pinned(), 0).is_error());
}

TEST_CASE(items_are_reordered)
{
    auto store = SidebarStore::create_memory_only();

    auto a = add_tab(*store, SidebarLocation::pinned(), "https://a.example/"sv);
    auto b = add_tab(*store, SidebarLocation::pinned(), "https://b.example/"sv);
    auto c = add_tab(*store, SidebarLocation::pinned(), "https://c.example/"sv);
    auto d = add_tab(*store, SidebarLocation::pinned(), "https://d.example/"sv, 0);

    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { d, a, b, c }));

    MUST(store->move_item(d, SidebarLocation::pinned(), 3));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { a, b, c, d }));

    MUST(store->move_item(c, SidebarLocation::pinned(), 0));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { c, a, b, d }));

    // An index past the end puts the item last.
    MUST(store->move_item(c, SidebarLocation::pinned(), 100));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { a, b, d, c }));

    for (size_t index = 0; index < 4; ++index)
        EXPECT_EQ(store->item(store->children_of(SidebarLocation::pinned())[index])->order, static_cast<i64>(index));
}

TEST_CASE(items_move_between_folders)
{
    auto store = SidebarStore::create_memory_only();

    auto first = MUST(store->add_folder(SidebarLocation::pinned(), {}, "First"_string));
    auto second = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Second"_string));
    auto a = add_tab(*store, SidebarLocation::pinned(first), "https://a.example/"sv);
    auto b = add_tab(*store, SidebarLocation::pinned(first), "https://b.example/"sv);
    auto c = add_tab(*store, SidebarLocation::pinned(), "https://c.example/"sv);

    // Into a folder from the top level.
    MUST(store->move_item(c, SidebarLocation::pinned(second), 0));
    EXPECT_EQ(store->item(c)->parent_folder_id, second);
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { first, second }));

    // From one folder to another; the folder it leaves closes the gap.
    MUST(store->move_item(a, SidebarLocation::pinned(second), 1));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned(first)), (Vector<SidebarItemId> { b }));
    EXPECT_EQ(store->item(b)->order, 0);
    EXPECT_EQ(store->children_of(SidebarLocation::pinned(second)), (Vector<SidebarItemId> { c, a }));

    // A folder moves into another along with its contents.
    MUST(store->move_item(first, SidebarLocation::pinned(second), 0));
    EXPECT_EQ(ids(store->rows(SidebarLocation::pinned())), (Vector<SidebarItemId> { second, first, b, c, a }));
    EXPECT_EQ(store->rows(SidebarLocation::pinned())[2].depth, 2u);

    // Out to the top level again.
    MUST(store->move_item(b, SidebarLocation::pinned(), 0));
    EXPECT(!store->item(b)->parent_folder_id.has_value());
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { b, second }));
}

TEST_CASE(collapsed_folders_hide_their_contents)
{
    auto store = SidebarStore::create_memory_only();

    auto folder = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Folder"_string));
    auto inside = add_tab(*store, SidebarLocation::pinned(folder), "https://inside.example/"sv);
    auto outside = add_tab(*store, SidebarLocation::pinned(), "https://outside.example/"sv);

    store->set_collapsed(folder, true);
    EXPECT(store->item(folder)->collapsed);
    EXPECT_EQ(ids(store->rows(SidebarLocation::pinned(), SidebarStore::IncludeCollapsed::No)), (Vector<SidebarItemId> { folder, outside }));
    EXPECT_EQ(ids(store->rows(SidebarLocation::pinned())), (Vector<SidebarItemId> { folder, inside, outside }));
    // A collapsed folder's tabs still have their place among the tabs.
    EXPECT_EQ(store->tabs_in_sidebar_order(), (Vector<SidebarItemId> { inside, outside }));
}

TEST_CASE(pinning_and_unpinning)
{
    auto store = SidebarStore::create_memory_only();

    // Pinning creates an item; making it a Favorite moves it into the grid, and back.
    auto tab = add_tab(*store, SidebarLocation::pinned(), "https://example.com/"sv);
    MUST(store->move_item(tab, SidebarLocation::favorites(), 0));
    EXPECT(store->item(tab)->is_favorite());
    EXPECT(store->children_of(SidebarLocation::pinned()).is_empty());
    MUST(store->move_item(tab, SidebarLocation::pinned(), 0));
    EXPECT(!store->item(tab)->is_favorite());

    // Unpinning deletes it.
    EXPECT_EQ(store->remove_item(tab), (Vector<SidebarItemId> { tab }));
    EXPECT(!store->contains(tab));
    EXPECT(store->is_empty());
    EXPECT(store->remove_item(tab).is_empty());
}

TEST_CASE(removing_a_folder_removes_its_contents)
{
    auto store = SidebarStore::create_memory_only();

    auto before = add_tab(*store, SidebarLocation::pinned(), "https://before.example/"sv);
    auto folder = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Folder"_string));
    auto a = add_tab(*store, SidebarLocation::pinned(folder), "https://a.example/"sv);
    auto inner = MUST(store->add_folder(SidebarLocation::pinned(folder), {}, "Inner"_string));
    auto b = add_tab(*store, SidebarLocation::pinned(inner), "https://b.example/"sv);
    auto after = add_tab(*store, SidebarLocation::pinned(), "https://after.example/"sv);

    auto removed = store->remove_item(folder);
    EXPECT_EQ(removed.size(), 4u);
    for (auto id : { folder, a, inner, b }) {
        EXPECT(removed.contains_slow(id));
        EXPECT(!store->contains(id));
    }
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { before, after }));
    EXPECT_EQ(store->item(after)->order, 1);
}

TEST_CASE(items_persist)
{
    auto database = create_database();

    SidebarItemId favorite { 0 };
    SidebarItemId folder { 0 };
    SidebarItemId in_folder { 0 };
    SidebarItemId pinned { 0 };
    {
        auto store = create_store(database);
        favorite = MUST(store->add_tab(SidebarLocation::favorites(), {}, "Mail"_string, url("https://mail.example/"sv), MUST(ByteBuffer::copy("PNG"sv.bytes()))));
        folder = MUST(store->add_folder(SidebarLocation::pinned(), {}, "Work"_string));
        in_folder = add_tab(*store, SidebarLocation::pinned(folder), "https://tracker.example/"sv);
        pinned = add_tab(*store, SidebarLocation::pinned(), "https://docs.example/"sv, 0);
        store->set_collapsed(folder, true);
        store->set_title(folder, "Projects"_string);
        store->set_home_url(pinned, url("https://docs.example/start"sv));
        auto removed = add_tab(*store, SidebarLocation::pinned(), "https://gone.example/"sv);
        store->remove_item(removed);
    }

    auto store = create_store(database);
    EXPECT_EQ(store->children_of(SidebarLocation::favorites()), (Vector<SidebarItemId> { favorite }));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { pinned, folder }));
    EXPECT_EQ(store->children_of(SidebarLocation::pinned(folder)), (Vector<SidebarItemId> { in_folder }));

    auto const& favorite_item = *store->item(favorite);
    EXPECT_EQ(favorite_item.title, "Mail"_string);
    EXPECT_EQ(favorite_item.home_url, url("https://mail.example/"sv));
    EXPECT(favorite_item.icon.has_value());
    EXPECT_EQ(favorite_item.icon->bytes(), "PNG"sv.bytes());
    EXPECT(favorite_item.is_favorite());

    EXPECT_EQ(store->item(folder)->title, "Projects"_string);
    EXPECT(store->item(folder)->collapsed);
    EXPECT(!store->item(in_folder)->icon.has_value());
    EXPECT_EQ(store->item(pinned)->home_url, url("https://docs.example/start"sv));

    // New IDs follow those already used.
    auto next = add_tab(*store, SidebarLocation::pinned(), "https://next.example/"sv);
    EXPECT(next > pinned);
}

TEST_CASE(items_whose_folder_is_gone_move_to_the_top_level)
{
    auto database = create_database();
    {
        auto store = create_store(database);
        add_tab(*store, SidebarLocation::pinned(), "https://first.example/"sv);
    }

    // A tab whose folder was lost, and one without a URL.
    auto insert = MUST(database->prepare_statement("INSERT INTO SidebarItems (id, space_id, parent_folder_id, kind, title, home_url, item_order) VALUES (?, 1, ?, 0, 'Tab', ?, 0);"sv));
    database->execute_statement(insert, {}, static_cast<i64>(10), static_cast<i64>(77), "https://orphan.example/"_string);
    database->execute_statement(insert, {}, static_cast<i64>(11), static_cast<i64>(0), String {});

    auto store = create_store(database);
    EXPECT(!store->contains(11));
    EXPECT(store->contains(10));
    EXPECT(!store->item(10)->parent_folder_id.has_value());
    auto top_level = store->children_of(SidebarLocation::pinned());
    EXPECT_EQ(top_level.size(), 2u);
    EXPECT_EQ(top_level.last(), 10);
}

TEST_CASE(memory_only_stores_are_not_persistent)
{
    auto store = SidebarStore::create_memory_only();
    EXPECT(!store->is_persistent());
    auto database = create_database();
    EXPECT(create_store(database)->is_persistent());
}

TEST_CASE(a_store_starts_with_one_space)
{
    auto store = SidebarStore::create_memory_only();
    EXPECT_EQ(store->spaces().size(), 1u);
    EXPECT_EQ(store->first_space_id(), WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT_EQ(store->spaces()[0].name, "Personal"_string);
    EXPECT_EQ(store->spaces()[0].display_icon(), "P"_string);
    EXPECT(store->is_empty());

    auto database = create_database();
    auto persistent = create_store(database);
    EXPECT_EQ(persistent->spaces().size(), 1u);
    EXPECT_EQ(persistent->first_space_id(), WebView::DEFAULT_SIDEBAR_SPACE_ID);
}

TEST_CASE(spaces_are_created_renamed_and_reordered)
{
    auto database = create_database();
    WebView::SidebarSpaceId work { 0 };
    WebView::SidebarSpaceId travel { 0 };
    {
        auto store = create_store(database);
        work = MUST(store->add_space("Work"_string, "💼"_string, WebView::ColorTheme::Harbor));
        travel = MUST(store->add_space("Travel"_string, {}, WebView::ColorTheme::Lagoon, 0));
        EXPECT_EQ(store->spaces().size(), 3u);
        EXPECT_EQ(store->spaces()[0].id, travel);
        EXPECT_EQ(store->spaces()[2].id, work);
        EXPECT_EQ(store->space(work)->display_icon(), "💼"_string);
        EXPECT_EQ(store->space(travel)->display_icon(), "T"_string);

        store->set_space_name(work, "Office"_string);
        store->set_space_icon(travel, "✈️"_string);
        store->set_space_color(work, WebView::ColorTheme::Moss);
        MUST(store->move_space(work, 0));
        EXPECT_EQ(store->index_of_space(work), 0u);
        EXPECT_EQ(store->index_of_space(travel), 1u);
        EXPECT(store->move_space(9999, 0).is_error());
    }

    auto store = create_store(database);
    EXPECT_EQ(store->spaces().size(), 3u);
    EXPECT_EQ(store->spaces()[0].id, work);
    EXPECT_EQ(store->spaces()[1].id, travel);
    EXPECT_EQ(store->spaces()[2].id, WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT_EQ(store->space(work)->name, "Office"_string);
    EXPECT_EQ(store->space(work)->color, WebView::ColorTheme::Moss);
    EXPECT_EQ(store->space(travel)->icon, "✈️"_string);
    for (size_t index = 0; index < 3; ++index)
        EXPECT_EQ(store->spaces()[index].order, static_cast<i64>(index));

    // New IDs follow those already used.
    EXPECT(MUST(store->add_space("Next"_string, {}, WebView::ColorTheme::Neutral)) > work);
}

TEST_CASE(each_space_has_its_own_pinned_items)
{
    auto store = SidebarStore::create_memory_only();
    auto personal = store->first_space_id();
    auto work = MUST(store->add_space("Work"_string, {}, WebView::ColorTheme::Harbor));

    auto favorite = add_tab(*store, SidebarLocation::favorites(), "https://mail.example/"sv);
    auto personal_tab = add_tab(*store, SidebarLocation::pinned({}, personal), "https://news.example/"sv);
    auto folder = MUST(store->add_folder(SidebarLocation::pinned({}, work), {}, "Projects"_string));
    auto work_tab = add_tab(*store, SidebarLocation::pinned(folder, work), "https://tracker.example/"sv);

    // A space's sidebar shows the Favorites, then its own pinned tabs.
    EXPECT_EQ(store->tabs_in_sidebar_order(personal), (Vector<SidebarItemId> { favorite, personal_tab }));
    EXPECT_EQ(store->tabs_in_sidebar_order(work), (Vector<SidebarItemId> { favorite, work_tab }));
    EXPECT_EQ(store->tabs_in_sidebar_order(), (Vector<SidebarItemId> { favorite, personal_tab, work_tab }));

    // A folder holds only items of its own space, and there is no space that doesn't exist.
    EXPECT(store->move_item(personal_tab, SidebarLocation::pinned(folder, personal), 0).is_error());
    EXPECT(store->add_tab(SidebarLocation::pinned({}, 9999), {}, "Tab"_string, url("https://example.org/"sv)).is_error());

    // A pinned tab moves to another space, and a folder takes its contents along.
    MUST(store->move_item(personal_tab, SidebarLocation::pinned({}, work), 0));
    EXPECT_EQ(store->item(personal_tab)->space_id, work);
    MUST(store->move_item(folder, SidebarLocation::pinned({}, personal), 0));
    EXPECT_EQ(store->item(work_tab)->space_id, personal);
    EXPECT_EQ(store->tabs_in_sidebar_order(personal), (Vector<SidebarItemId> { favorite, work_tab }));
}

TEST_CASE(removing_a_space_removes_its_items_but_not_the_favorites)
{
    auto database = create_database();
    auto store = create_store(database);
    auto personal = store->first_space_id();
    auto work = MUST(store->add_space("Work"_string, {}, WebView::ColorTheme::Harbor));

    auto favorite = add_tab(*store, SidebarLocation::favorites(), "https://mail.example/"sv);
    auto personal_tab = add_tab(*store, SidebarLocation::pinned({}, personal), "https://news.example/"sv);
    auto folder = MUST(store->add_folder(SidebarLocation::pinned({}, work), {}, "Projects"_string));
    auto in_folder = add_tab(*store, SidebarLocation::pinned(folder, work), "https://tracker.example/"sv);
    auto work_tab = add_tab(*store, SidebarLocation::pinned({}, work), "https://docs.example/"sv);

    store->set_window_space(10, work);
    store->set_window_space(11, personal);
    store->set_tab_space(20, work);
    store->set_tab_space(21, personal);

    auto removed = MUST(store->remove_space(work));
    EXPECT_EQ(removed.size(), 3u);
    for (auto id : { folder, in_folder, work_tab })
        EXPECT(!store->contains(id));
    EXPECT(store->contains(favorite));
    EXPECT(store->contains(personal_tab));
    EXPECT(!store->has_space(work));
    EXPECT(!store->window_space(10).has_value());
    EXPECT_EQ(store->window_space(11), personal);
    EXPECT(!store->tab_space(20).has_value());
    EXPECT_EQ(store->tab_space(21), personal);

    // The last space stays.
    EXPECT(store->remove_space(personal).is_error());
    EXPECT(store->remove_space(9999).is_error());

    auto reopened = create_store(database);
    EXPECT_EQ(reopened->spaces().size(), 1u);
    EXPECT(reopened->contains(favorite));
    EXPECT(!reopened->contains(work_tab));
    EXPECT(!reopened->window_space(10).has_value());
    EXPECT(!reopened->tab_space(20).has_value());
}

TEST_CASE(windows_and_tabs_keep_their_spaces)
{
    auto database = create_database();
    WebView::SidebarSpaceId work { 0 };
    {
        auto store = create_store(database);
        work = MUST(store->add_space("Work"_string, {}, WebView::ColorTheme::Harbor));
        store->set_window_space(1, work);
        store->set_window_space(2, store->first_space_id());
        store->set_tab_space(100, work);
        store->set_tab_space(101, store->first_space_id());
        store->set_tab_space(102, work);
        store->set_tab_space(102, store->first_space_id());
    }

    auto store = create_store(database);
    EXPECT_EQ(store->window_space(1), work);
    EXPECT_EQ(store->window_space(2), WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT_EQ(store->tab_space(100), work);
    EXPECT_EQ(store->tab_space(102), WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT(!store->tab_space(103).has_value());

    // The windows and tabs that the session no longer has are forgotten.
    HashTable<WebView::SidebarSessionWindowKey> windows;
    windows.set(1);
    HashTable<WebView::SidebarSessionTabKey> tabs;
    tabs.set(100);
    store->forget_session_keys_except(windows, tabs);
    EXPECT(!store->window_space(2).has_value());
    EXPECT(!store->tab_space(101).has_value());
    EXPECT_EQ(store->tab_space(100), work);

    auto reopened = create_store(database);
    EXPECT(!reopened->window_space(2).has_value());
    EXPECT(!reopened->tab_space(102).has_value());
    EXPECT_EQ(reopened->window_space(1), work);
}

TEST_CASE(a_version_1_database_migrates_to_spaces)
{
    auto database = create_database();

    // A store from before spaces, whose pinned items are in space 1, and one in a space that never existed.
    auto migrations = to_array<Database::Migration>({
        { .version = 1, .sql = "CREATE TABLE SidebarItems (id INTEGER PRIMARY KEY, space_id INTEGER NOT NULL DEFAULT 0, parent_folder_id INTEGER NOT NULL DEFAULT 0, kind INTEGER NOT NULL, title TEXT NOT NULL, home_url TEXT NOT NULL, icon BLOB, item_order INTEGER NOT NULL, collapsed INTEGER NOT NULL DEFAULT 0);"sv },
    });
    EXPECT_EQ(MUST(database->migrate("Sidebar"sv, migrations)), Database::MigrationOutcome::Success);
    MUST(database->execute_raw("INSERT INTO SidebarItems (id, space_id, kind, title, home_url, item_order) VALUES (1, 1, 0, 'Docs', 'https://docs.example/', 0), (2, 0, 0, 'Mail', 'https://mail.example/', 0), (3, 7, 0, 'Lost', 'https://lost.example/', 0);"sv));

    auto store = create_store(database);
    EXPECT_EQ(MUST(database->schema_version("Sidebar"sv)), Optional<u32> { 4u });
    EXPECT_EQ(store->spaces().size(), 1u);
    EXPECT_EQ(store->first_space_id(), WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT_EQ(store->item(1)->space_id, WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT(store->item(2)->is_favorite());
    // An item of a space that is gone joins the first space.
    EXPECT_EQ(store->item(3)->space_id, WebView::DEFAULT_SIDEBAR_SPACE_ID);
    EXPECT_EQ(store->children_of(SidebarLocation::pinned()), (Vector<SidebarItemId> { 1, 3 }));
}

TEST_CASE(tabs_keep_their_items)
{
    auto database = create_database();
    {
        auto store = create_store(database);
        store->set_tab_item(100, 7);
        store->set_tab_item(101, 8);
        store->set_tab_item(102, 9);
        store->set_tab_item(102, {});
    }

    auto store = create_store(database);
    EXPECT_EQ(store->tab_item(100), 7);
    EXPECT_EQ(store->tab_item(101), 8);
    EXPECT(!store->tab_item(102).has_value());

    // The tabs that the session no longer has are forgotten.
    HashTable<WebView::SidebarSessionWindowKey> windows;
    HashTable<WebView::SidebarSessionTabKey> tabs;
    tabs.set(100);
    store->forget_session_keys_except(windows, tabs);
    EXPECT(!store->tab_item(101).has_value());

    auto reopened = create_store(database);
    EXPECT_EQ(reopened->tab_item(100), 7);
    EXPECT(!reopened->tab_item(101).has_value());
}

// The items that tabs showed used to be a column of the session's tabs, at version 15 of the Sessions schema. They move
// into the store's own table, and the Sessions schema goes back to version 14.
TEST_CASE(tab_items_move_out_of_the_sessions_schema)
{
    auto database = create_database();
    auto sessions = to_array<Database::Migration>({
        { .version = 15, .sql = "CREATE TABLE SessionTabs (id INTEGER PRIMARY KEY, active_url TEXT NOT NULL, pinned INTEGER NOT NULL DEFAULT 0, sidebar_item_id INTEGER NOT NULL DEFAULT 0);"sv },
    });
    EXPECT_EQ(MUST(database->migrate("Sessions"sv, sessions)), Database::MigrationOutcome::Success);
    MUST(database->execute_raw("INSERT INTO SessionTabs (id, active_url, pinned, sidebar_item_id) VALUES (1, 'https://a.example/', 1, 42), (2, 'https://b.example/', 1, 0), (3, 'https://c.example/', 0, 0);"sv));

    auto store = create_store(database);
    EXPECT_EQ(MUST(database->schema_version("Sessions"sv)), Optional<u32> { 14u });
    EXPECT_EQ(store->tab_item(1), 42);
    EXPECT(!store->tab_item(2).has_value());
    EXPECT(!store->tab_item(3).has_value());

    // The column is gone, and the rest of the session's tabs stay.
    size_t columns = 0;
    auto count_columns = MUST(database->prepare_statement("SELECT name FROM pragma_table_info('SessionTabs');"sv));
    MUST(database->try_execute_statement(count_columns, [&](auto) -> ErrorOr<void> {
        ++columns;
        return {};
    }));
    EXPECT_EQ(columns, 3u);

    // A Sessions schema that has gone on past version 15 without the column is left as it is.
    MUST(database->execute_raw("UPDATE SchemaVersions SET version = 15 WHERE store = 'Sessions';"sv));
    EXPECT_EQ(MUST(SidebarStore::migrate_schema(database)), Database::MigrationOutcome::Success);
    EXPECT_EQ(MUST(database->schema_version("Sessions"sv)), Optional<u32> { 15u });
}

TEST_CASE(tabs_keep_their_places_in_splits)
{
    WebView::SidebarTabSplit left { .split_id = 0, .place = 0, .share = 7000, .is_stacked = false };
    WebView::SidebarTabSplit right { .split_id = 0, .place = 1, .share = 3000, .is_stacked = false };

    auto database = create_database();
    {
        auto store = create_store(database);
        left.split_id = right.split_id = store->new_split_id();
        store->set_tab_split(100, left);
        store->set_tab_split(101, right);
        store->set_tab_split(102, right);
        store->set_tab_split(102, {});
        left.share = 6000;
        left.is_stacked = true;
        store->set_tab_split(100, left);
    }

    auto store = create_store(database);
    EXPECT(store->tab_split(100) == left);
    EXPECT(store->tab_split(101) == right);
    EXPECT(!store->tab_split(102).has_value());
    // A new split never gets the ID of one that the store remembers.
    EXPECT(store->new_split_id() > left.split_id);

    // The tabs that the session no longer has are forgotten.
    HashTable<WebView::SidebarSessionTabKey> tabs;
    tabs.set(100);
    store->forget_session_keys_except({}, tabs);
    EXPECT(!store->tab_split(101).has_value());

    auto reopened = create_store(database);
    EXPECT(reopened->tab_split(100) == left);
    EXPECT(!reopened->tab_split(101).has_value());
}

TEST_CASE(a_version_3_database_migrates_to_splits)
{
    auto database = create_database();
    auto migrations = to_array<Database::Migration>({
        { .version = 3, .sql = R"#(
            CREATE TABLE SidebarItems (id INTEGER PRIMARY KEY, space_id INTEGER NOT NULL DEFAULT 0, parent_folder_id INTEGER NOT NULL DEFAULT 0, kind INTEGER NOT NULL, title TEXT NOT NULL, home_url TEXT NOT NULL, icon BLOB, item_order INTEGER NOT NULL, collapsed INTEGER NOT NULL DEFAULT 0);
            CREATE TABLE SidebarSpaces (id INTEGER PRIMARY KEY, name TEXT NOT NULL, icon TEXT NOT NULL DEFAULT '', color TEXT NOT NULL DEFAULT '', space_order INTEGER NOT NULL);
            CREATE TABLE SidebarWindowSpaces (session_window_id INTEGER PRIMARY KEY, space_id INTEGER NOT NULL);
            CREATE TABLE SidebarTabSpaces (session_tab_id INTEGER PRIMARY KEY, space_id INTEGER NOT NULL);
            CREATE TABLE SidebarTabItems (session_tab_id INTEGER PRIMARY KEY, item_id INTEGER NOT NULL);
        )#"sv },
    });
    EXPECT_EQ(MUST(database->migrate("Sidebar"sv, migrations)), Database::MigrationOutcome::Success);
    MUST(database->execute_raw(R"#(
        INSERT INTO SidebarSpaces (id, name, space_order) VALUES (1, 'Personal', 0), (2, 'Work', 1);
        INSERT INTO SidebarItems (id, space_id, kind, title, home_url, item_order) VALUES (1, 2, 0, 'Docs', 'https://docs.example/', 0);
        INSERT INTO SidebarTabSpaces (session_tab_id, space_id) VALUES (100, 2);
        INSERT INTO SidebarTabItems (session_tab_id, item_id) VALUES (101, 1);
    )#"sv));

    auto store = create_store(database);
    EXPECT_EQ(MUST(database->schema_version("Sidebar"sv)), Optional<u32> { 4u });
    EXPECT_EQ(store->spaces().size(), 2u);
    EXPECT_EQ(store->item(1)->space_id, 2);
    EXPECT_EQ(store->tab_space(100), 2);
    EXPECT_EQ(store->tab_item(101), 1);
    EXPECT(!store->tab_split(100).has_value());
    store->set_tab_split(100, WebView::SidebarTabSplit { .split_id = store->new_split_id(), .place = 0, .share = 5000 });
    EXPECT_EQ(create_store(database)->tab_split(100)->split_id, 1);
}
