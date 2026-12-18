/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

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
