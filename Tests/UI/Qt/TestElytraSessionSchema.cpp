/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The Elytra layout's data beside the session's, kept apart from TestSessionStore so that merges from upstream don't
// touch it.

#include <LibDatabase/Database.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/SessionStore.h>

using namespace Ladybird;

static i64 select_i64(Database::Database& database, StringView sql)
{
    auto statement = MUST(database.prepare_statement(sql));
    i64 value = -1;
    database.execute_statement(statement, [&](auto statement_id) -> ErrorOr<void> {
        value = database.result_column<i64>(statement_id, 0);
        return {};
    });
    return value;
}

// The Elytra layout once kept the item that each tab shows in a column of the session's tabs, which took the Sessions
// schema to version 15. A profile from then still opens its session, with the items in the sidebar store, and the
// Sessions schema back at upstream's version.
TEST_CASE(a_sessions_database_with_tab_items_migrates_to_the_sidebar_store)
{
    auto database = MUST(Database::Database::create_memory_backed({ .foreign_keys = Database::Database::ForeignKeys::Yes }));
    MUST(SessionStore::migrate_schema(*database));
    auto upstream_version = MUST(database->schema_version("Sessions"sv));
    EXPECT(upstream_version.has_value());
    MUST(database->execute_raw(R"#(
        ALTER TABLE SessionTabs ADD COLUMN sidebar_item_id INTEGER NOT NULL DEFAULT 0;
        UPDATE SchemaVersions SET version = 15 WHERE store = 'Sessions';
        INSERT INTO Sessions (id, kind, closed_time, active_tab_index) VALUES (1, 0, 0, 0);
        INSERT INTO SessionTabs (id, session_id, tab_ordinal, active_url, current_used_step_index, pinned, sidebar_item_id)
            VALUES (10, 1, 0, 'https://a.example/', 0, 1, 42), (11, 1, 1, 'https://b.example/', 0, 0, 0);
    )#"sv));

    auto sidebar_schema = migrate_elytra_sidebar_schema(*database);
    EXPECT(!sidebar_schema.is_error());
    EXPECT_EQ(MUST(SessionStore::migrate_schema(*database)), Database::MigrationOutcome::Success);
    EXPECT_EQ(MUST(database->schema_version("Sessions"sv)), upstream_version);
    EXPECT_EQ(select_i64(*database, "SELECT COUNT(*) FROM SessionTabs;"sv), 2);

    auto store = create_elytra_sidebar_store(*database, sidebar_schema);
    EXPECT(store);
    EXPECT_EQ(store->tab_item(10), 42);
    EXPECT(!store->tab_item(11).has_value());
    EXPECT(!SessionStore::create(*database).is_error());
}
