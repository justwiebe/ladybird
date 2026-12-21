/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The Elytra layout's tests of the browser's windows, kept apart from TestBrowserUI so that merges from upstream don't
// touch them.

#include "BrowserTest.h"
#include <AK/AnyOf.h>
#include <LibURL/URL.h>
#include <LibWebView/SidebarStore.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WindowToolbar.h>

#include <QPointer>
#include <QToolButton>
#include <QtCore/qtestsupport_core.h>

using namespace Ladybird;

ErrorOr<int> ladybird_main(Main::Arguments arguments)
{
    Array argument_strings {
        arguments.strings[0],
        "--test-mode"sv,
        "about:blank"sv,
    };
    return Test::run_browser_tests(arguments, argument_strings);
}

static void set_sidebar_layout(WebView::SidebarLayout layout)
{
    auto tabs = Application::settings().tab_settings();
    tabs.vertical_tabs_enabled = layout == WebView::SidebarLayout::Elytra;
    tabs.everything_in_sidebar = layout == WebView::SidebarLayout::Elytra;
    tabs.sidebar_layout = layout;
    Application::settings().set_tab_settings(tabs);
}

TEST_CASE(elytra_layout_pinned_items_outlive_their_tabs_and_show_in_every_window)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());

    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    window.activate_tab(2);

    // Pinning creates an item, which shows as a pinned tab at the start of the strip.
    auto* pinned = window.tab_at(1);
    window.pin_tab(*pinned);
    EXPECT_EQ(window.pinned_tab_count(), 1);
    EXPECT_EQ(window.tab_at(0), pinned);
    EXPECT(pinned->sidebar_item_id().has_value());
    auto item_id = *pinned->sidebar_item_id();
    EXPECT_EQ(store.children_of(WebView::SidebarLocation::pinned()), (Vector<WebView::SidebarItemId> { item_id }));
    EXPECT(window.elytra_sidebar().tab_is_pinned_item(*pinned));

    // Another window shows the item too, in a tab that waits to load.
    auto& other_window = Application::the().new_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return other_window.tab_count() == 2; }));
    EXPECT_EQ(other_window.pinned_tab_count(), 1);
    EXPECT_EQ(other_window.tab_at(0)->sidebar_item_id(), item_id);
    EXPECT(!other_window.tab_at(0)->is_loaded());

    // As a Favorite, it moves into the grid, and back.
    window.elytra_sidebar().set_tab_favorite(*pinned, true);
    EXPECT(store.item(item_id)->is_favorite());
    EXPECT(window.elytra_sidebar().tab_is_favorite(*pinned));
    window.elytra_sidebar().set_tab_favorite(*pinned, false);
    EXPECT(!store.item(item_id)->is_favorite());

    // Dropping a Today tab above the divider pins it after the first item, and below unpins it again.
    auto* dropped = window.tab_at(2);
    window.elytra_sidebar().drop_tab_in_sidebar(*dropped, { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = {}, .index = 1 });
    EXPECT_EQ(window.pinned_tab_count(), 2);
    EXPECT_EQ(window.tab_at(1), dropped);
    EXPECT_EQ(store.children_of(WebView::SidebarLocation::pinned()).size(), 2u);
    VERIFY(QTest::qWaitFor([&] { return other_window.pinned_tab_count() == 2; }));
    window.elytra_sidebar().drop_tab_in_sidebar(*dropped, { .section = SidebarDropTarget::Section::Today, .parent_folder_id = {}, .index = 0 });
    EXPECT_EQ(window.pinned_tab_count(), 1);
    EXPECT(!dropped->sidebar_item_id().has_value());
    EXPECT_EQ(store.children_of(WebView::SidebarLocation::pinned()).size(), 1u);
    VERIFY(QTest::qWaitFor([&] { return other_window.pinned_tab_count() == 1; }));

    // Closing a pinned item unloads its tab, and the row stays.
    window.activate_tab(0);
    window.tab_at(0)->request_close();
    VERIFY(QTest::qWaitFor([&] { return !window.tab_at(0)->is_loaded(); }));
    EXPECT_EQ(window.pinned_tab_count(), 1);
    EXPECT_EQ(window.tab_at(0)->sidebar_item_id(), item_id);
    EXPECT(window.current_tab() != window.tab_at(0));
    EXPECT(store.contains(item_id));

    // Unpinning deletes the item. The other window's tab for it, which never loaded, goes with it.
    window.unpin_tab(*window.tab_at(0));
    EXPECT(store.is_empty());
    EXPECT_EQ(window.pinned_tab_count(), 0);
    VERIFY(QTest::qWaitFor([&] { return other_window.tab_count() == 1; }));
    EXPECT_EQ(other_window.pinned_tab_count(), 0);

    other_window.close();
    window.close();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_layout_folders_hold_pinned_tabs)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());

    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto folder_id = MUST(store.add_folder(WebView::SidebarLocation::pinned(), {}, "Folder"_string));
    Application::the().sidebar_items_changed();

    window.activate_tab(1);
    auto* tab = window.tab_at(1);
    window.elytra_sidebar().drop_tab_in_sidebar(*tab, { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = folder_id, .index = 0 });
    EXPECT(tab->is_pinned());
    EXPECT_EQ(store.item(*tab->sidebar_item_id())->parent_folder_id, folder_id);

    // Deleting the folder unpins the tab in it, which has loaded, so it stays among Today's tabs.
    store.remove_item(folder_id);
    Application::the().sidebar_items_changed();
    EXPECT(store.is_empty());
    EXPECT(!tab->is_pinned());
    EXPECT(!tab->sidebar_item_id().has_value());
    EXPECT_EQ(window.tab_count(), 2);

    window.close();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

// In the Elytra layout, the sidebar's footer holds only the space switcher, and the sidebar's toggle starts its top row.
TEST_CASE(elytra_sidebar_footer_holds_only_the_space_switcher)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = Application::the().new_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));

    auto& footer = window.toolbar().sidebar_footer();
    auto* column = window.findChild<QWidget*>("LadybirdVerticalTabBar");
    auto* toggle = window.findChild<QToolButton*>("LadybirdVerticalTabsToggleButton");
    auto* all_tabs = window.findChild<QToolButton*>("LadybirdAllTabsButton");
    auto* bookmarks = window.findChild<QToolButton*>("LadybirdSidebarBookmarksButton");
    auto* feedback = window.findChild<QToolButton*>("LadybirdFeedbackButton");
    VERIFY(column && toggle && all_tabs && bookmarks);

    auto shows_in_footer = [&](QWidget* widget) {
        return widget && footer.isAncestorOf(widget) && !widget->isHidden();
    };
    VERIFY(QTest::qWaitFor([&] {
        return AK::any_of(footer.findChildren<QWidget*>(Qt::FindDirectChildrenOnly), [](auto* widget) {
            return widget->accessibleName() == "Spaces" && !widget->isHidden();
        });
    }));
    EXPECT(!shows_in_footer(all_tabs));
    EXPECT(!shows_in_footer(toggle));
    EXPECT(all_tabs->isHidden());
    EXPECT(bookmarks->isHidden());
    EXPECT(!shows_in_footer(feedback));
    if (feedback)
        EXPECT(feedback->isHidden());

    // The toggle sits in the sidebar's top row, above the footer, and still hides and shows the sidebar.
    EXPECT_EQ(toggle->parentWidget(), column);
    EXPECT(!toggle->isHidden());
    VERIFY(QTest::qWaitFor([&] { return toggle->geometry().bottom() < footer.geometry().top(); }));
    toggle->click();
    EXPECT(!Application::settings().tab_settings().vertical_tabs_expanded);
    toggle->click();
    EXPECT(Application::settings().tab_settings().vertical_tabs_expanded);

    // The other layouts show the all-tabs and feedback buttons again.
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_sidebar().is_active(); }));
    EXPECT_EQ(all_tabs->isHidden(), !Application::settings().appearance().show_all_tabs_button);
    if (feedback)
        EXPECT_EQ(feedback->isHidden(), !Application::settings().config_variable_as_bool(WebView::ConfigVariableID::ShowFeedbackButton));

    window.close();
}

TEST_CASE(elytra_spaces_each_show_their_own_tabs)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());
    VERIFY(store.spaces().size() == 1);
    auto personal = store.first_space_id();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Harbor));
    Application::the().sidebar_items_changed();

    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto& spaces = window.elytra_spaces();
    EXPECT_EQ(spaces.current_space_id(), personal);

    // A pinned tab of the personal space, a Favorite, and the Today tabs.
    auto* pinned = window.tab_at(0);
    window.pin_tab(*pinned);
    EXPECT_EQ(store.item(*pinned->sidebar_item_id())->space_id, personal);
    auto* favorite = window.tab_at(1);
    window.pin_tab(*favorite);
    window.elytra_sidebar().set_tab_favorite(*favorite, true);
    window.activate_tab(2);
    auto* today = window.tab_at(2);
    EXPECT_EQ(spaces.space_of(*today), personal);
    EXPECT_EQ(window.tab_count(), 3);

    // The work space has no tabs yet, so it shows the Favorite and a new tab, and the personal space's tabs stay alive.
    spaces.switch_to_space(work, ElytraSpaces::Transition::None);
    EXPECT_EQ(spaces.current_space_id(), work);
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(window.tab_at(0), favorite);
    EXPECT(window.tab_index(pinned) < 0);
    EXPECT(window.tab_index(today) < 0);
    EXPECT(spaces.tab_is_hidden(*pinned));
    EXPECT(spaces.tab_is_hidden(*today));
    auto* work_tab = window.current_tab();
    EXPECT(work_tab != favorite);
    EXPECT_EQ(spaces.space_of(*work_tab), work);
    if (auto window_id = window.session_window_id(); window_id.has_value())
        EXPECT_EQ(store.window_space(*window_id), work);

    // Going back selects the tab that was selected last in the space.
    spaces.switch_to_space(personal, ElytraSpaces::Transition::None);
    EXPECT_EQ(window.tab_count(), 3);
    EXPECT_EQ(window.current_tab(), today);
    EXPECT(window.tab_index(pinned) >= 0);
    EXPECT(spaces.tab_is_hidden(*work_tab));

    // A new tab joins the space the window shows.
    auto& new_tab = window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    EXPECT_EQ(spaces.space_of(new_tab), personal);

    // In the other layouts, every tab is in the strip again.
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_sidebar().is_active(); }));
    EXPECT(spaces.hidden_tabs().is_empty());
    EXPECT(window.tab_index(work_tab) >= 0);
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    EXPECT(spaces.tab_is_hidden(*work_tab));

    window.close();
    for (auto id : store.tabs_in_sidebar_order())
        store.remove_item(id);
    MUST(store.remove_space(work));
    Application::the().sidebar_items_changed();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_tabs_move_to_another_space)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());
    auto personal = store.first_space_id();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Moss));
    Application::the().sidebar_items_changed();

    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank(), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto& other_window = Application::the().new_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return other_window.elytra_sidebar().is_active(); }));
    auto& spaces = window.elytra_spaces();

    // A Today tab moves alone, and leaves the strip. The current tab gives its place to another first.
    window.activate_tab(1);
    auto* today = window.tab_at(1);
    spaces.move_tab_to_space(*today, work);
    EXPECT_EQ(spaces.space_of(*today), work);
    EXPECT(spaces.tab_is_hidden(*today));
    EXPECT(window.current_tab() != today);
    EXPECT_EQ(window.tab_count(), 2);

    // A pinned tab moves with its item, in every window.
    auto* pinned = window.tab_at(0);
    window.pin_tab(*pinned);
    auto item_id = *pinned->sidebar_item_id();
    VERIFY(QTest::qWaitFor([&] { return other_window.pinned_tab_count() == 1; }));
    spaces.move_tab_to_space(*pinned, work);
    EXPECT_EQ(store.item(item_id)->space_id, work);
    EXPECT(spaces.tab_is_hidden(*pinned));
    VERIFY(QTest::qWaitFor([&] { return other_window.pinned_tab_count() == 0; }));

    // The work space shows both, with the pinned tab among its pinned items.
    spaces.switch_to_space(work, ElytraSpaces::Transition::None);
    EXPECT(window.tab_index(today) >= 0);
    EXPECT_EQ(window.tab_index(pinned), 0);
    EXPECT_EQ(window.pinned_tab_count(), 1);
    EXPECT_EQ(window.current_tab(), today);
    EXPECT_EQ(store.children_of(WebView::SidebarLocation::pinned({}, work)), (Vector<WebView::SidebarItemId> { item_id }));
    EXPECT(store.children_of(WebView::SidebarLocation::pinned({}, personal)).is_empty());

    other_window.close();
    window.close();
    for (auto id : store.tabs_in_sidebar_order())
        store.remove_item(id);
    MUST(store.remove_space(work));
    Application::the().sidebar_items_changed();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_deleting_a_space_closes_its_tabs)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());
    auto personal = store.first_space_id();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Cherry));
    Application::the().sidebar_items_changed();

    auto& window = Application::the().new_window({ URL::about_blank(), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto& spaces = window.elytra_spaces();
    QPointer<Tab> first = window.tab_at(0);
    QPointer<Tab> second = window.tab_at(1);

    // The work space gets a pinned tab and a Today tab.
    spaces.switch_to_space(work, ElytraSpaces::Transition::None);
    QPointer<Tab> work_today = window.current_tab();
    QPointer<Tab> work_pinned = &window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    window.pin_tab(*work_pinned);
    EXPECT_EQ(store.item(*work_pinned->sidebar_item_id())->space_id, work);
    EXPECT_EQ(store.spaces().size(), 2u);

    // Deleting the space it shows takes the window to the neighboring space, deletes the pinned items, and closes the
    // space's tabs. The personal space's tabs stay.
    spaces.delete_space(work, ElytraSpaces::Confirm::No);
    EXPECT_EQ(store.spaces().size(), 1u);
    EXPECT_EQ(spaces.current_space_id(), personal);
    EXPECT(store.is_empty());
    VERIFY(QTest::qWaitFor([&] { return !work_today && !work_pinned; }));
    EXPECT(first && second);
    EXPECT(window.tab_index(first) >= 0 && window.tab_index(second) >= 0);
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT(spaces.hidden_tabs().is_empty());
    for (int i = 0; i < window.tab_count(); ++i)
        EXPECT_EQ(spaces.space_of(*window.tab_at(i)), personal);

    // The last space stays.
    spaces.delete_space(personal, ElytraSpaces::Confirm::No);
    EXPECT_EQ(store.spaces().size(), 1u);

    window.close();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}
