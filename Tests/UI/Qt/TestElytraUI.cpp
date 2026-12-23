/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The Elytra layout's tests of the browser's windows, kept apart from TestBrowserUI so that merges from upstream don't
// touch them.

#include "BrowserTest.h"
#include <AK/AnyOf.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/URL.h>
#include <Tests/LibWebView/PageServer.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraCommandBar.h>
#include <UI/Qt/Elytra/ElytraMiniWindow.h>
#include <UI/Qt/Elytra/ElytraPeek.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSidebarSections.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/FindInPageWidget.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WindowToolbar.h>

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCursor>
#include <QFontMetricsF>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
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

static URL::URL parse_url(StringView spec)
{
    return URL::Parser::basic_parse(spec).release_value();
}

// The window's action that a shortcut runs.
static QAction* action_with_shortcut(BrowserWindow& window, QKeySequence const& shortcut)
{
    for (auto* action : window.actions()) {
        if (action->isEnabled() && action->shortcuts().contains(shortcut))
            return action;
    }
    return nullptr;
}

static void press_key(QWidget& widget, int key, QString const& text = {})
{
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QApplication::sendEvent(&widget, &release);
}

static void type_text(QLineEdit& field, QString const& text)
{
    for (auto character : text)
        press_key(field, 0, QString(character));
}

static BrowserWindow& new_active_window(Vector<URL::URL> const& urls)
{
    auto& window = Application::the().new_window(urls);
    VERIFY(QTest::qWaitFor([&] { return Application::the().active_window_if_any() == &window; }));
    return window;
}

TEST_CASE(elytra_command_bar_opens_on_ctrl_t_and_switches_to_an_open_tab)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ parse_url("data:text/html,<title>Unicorn Ranch</title>"sv), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto* unicorn = window.tab_at(0);
    VERIFY(QTest::qWaitFor([&] { return unicorn->title() == "Unicorn Ranch"; }));
    window.activate_tab(1);
    auto tab_count = window.tab_count();

    // Ctrl/Cmd+T opens the bar, and New Tab, for a blank tab, moves to Ctrl/Cmd+Alt+N.
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);
    EXPECT_EQ(action->objectName(), "LadybirdElytraCommandBarAction");
    EXPECT_EQ(Application::the().new_tab_action()->shortcut(), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N));
    action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar);
    EXPECT(bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::NewTab);
    EXPECT(bar->field().text().isEmpty());
    // It suggests the other tab before anything is typed.
    VERIFY(!bar->results().is_empty());
    EXPECT(bar->results().first().switches_to_tab());

    // Typing an open tab's title finds it first, and Return switches to it rather than opening a new tab.
    type_text(bar->field(), "unicorn");
    VERIFY(!bar->results().is_empty());
    EXPECT(bar->results().first().switches_to_tab());
    EXPECT_EQ(bar->selected_index(), 0u);
    press_key(bar->field(), Qt::Key_Return);
    EXPECT_EQ(window.current_tab(), unicorn);
    EXPECT_EQ(window.tab_count(), tab_count);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));

    // Esc closes it.
    action->trigger();
    EXPECT(bar->isVisible());
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));

    window.close();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

// A tab that waits to load has no view or address field yet, and the bar lists it all the same.
TEST_CASE(elytra_command_bar_lists_tabs_that_wait_to_load)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());

    auto& window = new_active_window({ parse_url("data:text/html,<title>Unicorn Ranch</title>"sv), URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    VERIFY(QTest::qWaitFor([&] { return window.tab_at(0)->title() == "Unicorn Ranch"; }));
    window.pin_tab(*window.tab_at(0));

    // Another window shows the pinned item in a tab that waits to load.
    auto& other_window = new_active_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return other_window.tab_count() == 2; }));
    auto* waiting = other_window.tab_at(0);
    VERIFY(!waiting->is_loaded());

    auto* action = action_with_shortcut(other_window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);
    action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(other_window);
    VERIFY(bar);
    EXPECT(bar->isVisible());
    // NB: A pinned item that hasn't loaded isn't among the open tabs that are suggested.
    EXPECT(!any_of(bar->results(), [](auto const& result) { return result.switches_to_tab(); }));

    type_text(bar->field(), "unicorn");
    VERIFY(!bar->results().is_empty());
    press_key(bar->field(), Qt::Key_Return);
    EXPECT_EQ(other_window.current_tab(), waiting);
    EXPECT(waiting->is_loaded());
    VERIFY(QTest::qWaitFor([&] { return !waiting->view().is_loading() && waiting->view().title() == "Unicorn Ranch"_utf16; }));
    EXPECT_EQ(other_window.tab_count(), 2);

    window.unpin_tab(*window.tab_at(0));
    EXPECT(store.is_empty());

    // Closing one window activates the other a little later, which must not reach into the next test.
    QPointer<BrowserWindow> first_window = &window;
    QPointer<BrowserWindow> second_window = &other_window;
    other_window.close();
    VERIFY(QTest::qWaitFor([&] { return !second_window; }));
    window.close();
    VERIFY(QTest::qWaitFor([&] { return !first_window; }));
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_edits_the_address)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ parse_url("data:text/html,<title>Before</title>"sv) });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto* tab = window.current_tab();
    VERIFY(QTest::qWaitFor([&] { return tab->title() == "Before"; }));
    auto tab_count = window.tab_count();

    // Ctrl/Cmd+L opens the bar on the address, selected.
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_L));
    VERIFY(action);
    action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::EditLocation);
    auto address = qstring_from_ak_string(WebView::url_for_editing(tab->url()));
    EXPECT_EQ(bar->field().text(), address);
    EXPECT_EQ(bar->field().selectedText(), address);
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));

    // A click on the address field in the sidebar opens it the same way.
    tab->view().setFocus();
    auto& field = tab->location_edit();
    QMouseEvent press(QEvent::MouseButtonPress, field.rect().center(), field.mapToGlobal(field.rect().center()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&field, &press);
    VERIFY(bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::EditLocation);
    EXPECT_EQ(bar->field().text(), address);

    // Return loads what was typed in the same tab.
    type_text(bar->field(), "data:text/html,<title>After</title>");
    press_key(bar->field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return tab->title() == "After"; }));
    EXPECT_EQ(window.current_tab(), tab);
    EXPECT_EQ(window.tab_count(), tab_count);

    window.close();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_runs_commands)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Lagoon));
    Application::the().sidebar_items_changed();

    auto& window = new_active_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);

    // ">" lists commands, and Return runs the one selected.
    action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar);
    type_text(bar->field(), ">");
    VERIFY(!bar->results().is_empty());
    EXPECT(all_of(bar->results(), [](auto const& result) { return result.kind == WebView::ElytraCommandBarResultKind::Command; }));

    type_text(bar->field(), " switch to space: work");
    VERIFY(!bar->results().is_empty());
    EXPECT_EQ(bar->results().first().command_id, MUST(String::formatted("switch-to-space:{}", work)));
    press_key(bar->field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return window.elytra_spaces().current_space_id() == work; }));

    // Tab completes a command that asks for more, which then lists the commands it leads to.
    action->trigger();
    type_text(bar->field(), "switch to sp");
    VERIFY(!bar->results().is_empty());
    EXPECT_EQ(bar->results().first().command_id, "switch-to-space"sv);
    press_key(bar->field(), Qt::Key_Tab);
    EXPECT_EQ(bar->field().text(), "> Switch to Space");
    press_key(bar->field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return bar->isVisible() && bar->field().text() == "> Switch to Space: "; }));
    auto switch_to_personal = MUST(String::formatted("switch-to-space:{}", store.first_space_id()));
    EXPECT(any_of(bar->results(), [&](auto const& result) { return result.command_id == switch_to_personal; }));
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));

    // Search Tabs… opens the bar on the window's tabs alone.
    Application::the().search_tabs_action()->trigger();
    VERIFY(bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::SearchTabs);
    EXPECT(!bar->results().is_empty());
    EXPECT(all_of(bar->results(), [](auto const& result) { return result.switches_to_tab() || result.closed_tab_id.has_value(); }));
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));

    window.close();
    for (auto id : store.tabs_in_sidebar_order())
        store.remove_item(id);
    MUST(store.remove_space(work));
    Application::the().sidebar_items_changed();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

static ElytraCommandBar& open_command_bar(BrowserWindow& window)
{
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);
    action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    return *bar;
}

static void close_window_and_wait(BrowserWindow& window)
{
    QPointer<BrowserWindow> pointer = &window;
    // NB: A page that starts to load as its window closes keeps the window open, as a new tab does shortly after it opens.
    VERIFY(QTest::qWaitFor([&] {
        if (pointer)
            pointer->close();
        return !pointer;
    }));
}

// NB: A window of an earlier test that closes late can take the activation away, and the offscreen platform doesn't give
//     it back to a window whose popup closes.
static void activate_window(BrowserWindow& window)
{
    window.activateWindow();
    VERIFY(QTest::qWaitFor([&] { return window.isActiveWindow() && Application::the().active_window_if_any() == &window; }));
}

TEST_CASE(elytra_command_bar_switches_between_dark_and_light)
{
    using WebView::ThemePreference;
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto original = Application::settings().appearance();
    auto appearance = original;
    appearance.interface_theme = ThemePreference::Light;
    appearance.website_color_scheme = ThemePreference::Light;
    Application::settings().set_appearance(appearance);

    // The page's title tells which color scheme it sees, which it only learns from the Hub.
    auto& window = new_active_window({ parse_url("data:text/html,<script>const q=matchMedia('(prefers-color-scheme: dark)');const f=()=>document.title=q.matches?'Sees dark':'Sees light';q.onchange=f;f()</script>"sv) });
    auto* tab = window.current_tab();
    VERIFY(QTest::qWaitFor([&] { return tab->title() == "Sees light"; }));
    VERIFY(QTest::qWaitFor([&] { return !Theme::is_dark(); }));

    auto run_first_result_for = [&](QString const& text) {
        auto& bar = open_command_bar(window);
        type_text(bar.field(), text);
        VERIFY(!bar.results().is_empty());
        auto id = bar.results().first().command_id;
        press_key(bar.field(), Qt::Key_Return);
        return id;
    };

    // Websites that were set to light follow the window.
    EXPECT_EQ(run_first_result_for("dark"), "toggle-dark-mode"sv);
    EXPECT_EQ(Application::settings().appearance().interface_theme, ThemePreference::Dark);
    EXPECT_EQ(Application::settings().appearance().website_color_scheme, ThemePreference::System);
    VERIFY(QTest::qWaitFor([&] { return Theme::is_dark() && tab->title() == "Sees dark"; }));

    // In a dark window, "dark" finds the choice in use rather than the way out of it.
    auto& bar = open_command_bar(window);
    type_text(bar.field(), "dark");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "appearance:dark"sv);
    EXPECT_EQ(bar.results().first().state, "Current"sv);
    bar.close_immediately();

    for (auto const* text : { "theme", "mode", "appearance", "light" }) {
        auto& bar = open_command_bar(window);
        type_text(bar.field(), text);
        VERIFY(!bar.results().is_empty());
        EXPECT_EQ(bar.results().first().command_id, "toggle-dark-mode"sv);
        bar.close_immediately();
    }

    EXPECT_EQ(run_first_result_for("light"), "toggle-dark-mode"sv);
    EXPECT_EQ(Application::settings().appearance().interface_theme, ThemePreference::Light);
    VERIFY(QTest::qWaitFor([&] { return !Theme::is_dark() && tab->title() == "Sees light"; }));

    EXPECT_EQ(run_first_result_for("appearance: system"), "appearance:system"sv);
    EXPECT_EQ(Application::settings().appearance().interface_theme, ThemePreference::System);
    EXPECT_EQ(Application::settings().appearance().show_home_button, original.show_home_button);

    close_window_and_wait(window);
    Application::settings().set_appearance(original);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_flips_switches_and_opens_settings_sections)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ URL::about_blank() });
    auto shown = Application::settings().appearance().show_home_button;

    for (auto expected : { !shown, shown }) {
        auto& bar = open_command_bar(window);
        type_text(bar.field(), "show home");
        VERIFY(!bar.results().is_empty());
        EXPECT_EQ(bar.results().first().command_id, "show-home-button"sv);
        EXPECT_EQ(bar.results().first().state, expected ? "Off"sv : "On"sv);
        press_key(bar.field(), Qt::Key_Return);
        EXPECT_EQ(Application::settings().appearance().show_home_button, expected);
    }

    // The second section opens in the tab that shows the first.
    for (auto const& [text, url] : { std::pair { "settings: priv", "about:settings#privacy"sv }, std::pair { "settings: adv", "about:settings#advanced"sv } }) {
        auto& bar = open_command_bar(window);
        type_text(bar.field(), text);
        VERIFY(!bar.results().is_empty());
        press_key(bar.field(), Qt::Key_Return);
        VERIFY(QTest::qWaitFor([&] { return window.current_tab()->url().serialize() == url; }));
        EXPECT_EQ(window.tab_count(), 2);
        VERIFY(QTest::qWaitFor([&] { return !window.current_tab()->is_loading(); }));
    }

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_suggests_recent_tabs_and_sites)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    Application::history_store().record_visit(parse_url("https://often.example/"sv), "Often"_string);
    auto has_site = [](ElytraCommandBar& bar) {
        return any_of(bar.results(), [](auto const& result) { return result.text_to_load == "https://often.example/"sv; });
    };

    auto& window = new_active_window({ parse_url("data:text/html,<title>One</title>"sv), parse_url("data:text/html,<title>Two</title>"sv), parse_url("data:text/html,<title>Three</title>"sv) });
    for (int index = 0; index < 3; ++index)
        VERIFY(QTest::qWaitFor([&] { return window.tab_at(index)->title() == QStringList { "One", "Two", "Three" }[index]; }));
    window.activate_tab(2);
    window.activate_tab(0);
    window.activate_tab(1);

    auto& bar = open_command_bar(window);
    VERIFY(bar.results().size() >= 3);
    EXPECT_EQ(bar.results()[0].title, "One"sv);
    EXPECT_EQ(bar.results()[1].title, "Three"sv);
    EXPECT(has_site(bar));
    // Clearing the field brings them back.
    type_text(bar.field(), "x");
    press_key(bar.field(), Qt::Key_Backspace);
    EXPECT_EQ(bar.results()[0].title, "One"sv);
    press_key(bar.field(), Qt::Key_Return);
    EXPECT_EQ(window.current_tab(), window.tab_at(0));
    close_window_and_wait(window);

    // A private window has nothing of the other windows' history, tabs or closed tabs.
    auto& private_window = Application::the().new_window({ parse_url("data:text/html,<title>Private</title>"sv) }, Application::the().configuration_for_new_window(), BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes);
    VERIFY(QTest::qWaitFor([&] { return Application::the().active_window_if_any() == &private_window; }));
    VERIFY(QTest::qWaitFor([&] { return private_window.current_tab()->title() == "Private"; }));
    auto& private_bar = open_command_bar(private_window);
    EXPECT(private_bar.results().is_empty());
    private_bar.close_immediately();
    Application::the().search_tabs_action()->trigger();
    VERIFY(private_bar.isVisible());
    EXPECT(!any_of(private_bar.results(), [](auto const& result) { return result.closed_tab_id.has_value(); }));
    private_bar.close_immediately();
    close_window_and_wait(private_window);

    Application::history_store().remove_entry_for_url(parse_url("https://often.example/"sv));
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_reopens_closed_tabs)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ URL::about_blank(), parse_url("data:text/html,<title>Closed Unicorn</title>"sv) });
    VERIFY(QTest::qWaitFor([&] { return window.tab_at(1)->title() == "Closed Unicorn"; }));
    window.definitely_close_tab(1);
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 1; }));

    Application::the().search_tabs_action()->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    type_text(bar->field(), "unicorn");
    VERIFY(!bar->results().is_empty());
    EXPECT(bar->results().first().closed_tab_id.has_value());
    press_key(bar->field(), Qt::Key_Return);
    EXPECT_EQ(window.tab_count(), 2);
    VERIFY(QTest::qWaitFor([&] { return window.current_tab()->title() == "Closed Unicorn"; }));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_new_tab_row_opens_the_command_bar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ URL::about_blank() });
    VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    auto* button = window.findChild<QToolButton*>("LadybirdNewTabButton");
    VERIFY(button);
    QCoreApplication::processEvents();
    button->click();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::NewTab);
    EXPECT_EQ(window.tab_count(), 1);
    bar->close_immediately();

    set_sidebar_layout(WebView::SidebarLayout::Classic);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_sidebar().is_active(); }));
    activate_window(window);
    button->click();
    EXPECT(!bar->isVisible());
    EXPECT_EQ(window.tab_count(), 2);
    VERIFY(QTest::qWaitFor([&] { return window.current_tab()->url() == Application::settings().new_tab_page_url() && !window.current_tab()->is_loading(); }));
    close_window_and_wait(window);
}

// Whoever gives the address field the keyboard opens the bar instead, once, and closing the bar doesn't open it again.
TEST_CASE(elytra_address_field_focus_opens_the_command_bar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& window = new_active_window({ parse_url("data:text/html,<title>Page</title>"sv) });
    auto* page = window.current_tab();
    VERIFY(QTest::qWaitFor([&] { return page->title() == "Page"; }));

    activate_window(window);
    page->view().setFocus();
    page->focus_location_editor();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    EXPECT_EQ(bar->purpose(), ElytraCommandBar::Purpose::EditLocation);
    EXPECT_EQ(bar->field().text(), qstring_from_ak_string(WebView::url_for_editing(page->url())));
    EXPECT(!page->location_edit().hasFocus());
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));
    QTest::qWait(100);
    EXPECT(!bar->isVisible());
    EXPECT(!page->location_edit().hasFocus());

    activate_window(window);
    // A new blank tab opens it empty, with nothing selected, and what is typed loads in that tab.
    Application::the().new_tab_action()->trigger();
    EXPECT_EQ(window.tab_count(), 2);
    auto* blank = window.current_tab();
    VERIFY(bar->isVisible());
    EXPECT(bar->field().text().isEmpty());
    EXPECT(!bar->selected_index().has_value());
    EXPECT(!blank->url_is_hidden());
    press_key(bar->field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar->isVisible(); }));
    QTest::qWait(100);
    EXPECT(!bar->isVisible());
    EXPECT_EQ(window.tab_count(), 2);

    // NB: The tab is at about:blank until the new tab page starts to load, and only the latter's address is never shown.
    VERIFY(QTest::qWaitFor([&] { return Application::settings().is_builtin_new_tab_page(blank->url()); }));
    // In a window that isn't active, it opens once the window is.
    blank->focus_location_editor();
    EXPECT(!bar->isVisible());
    activate_window(window);
    VERIFY(QTest::qWaitFor([&] { return bar->isVisible(); }));
    EXPECT(bar->field().text().isEmpty());
    type_text(bar->field(), "data:text/html,<title>Typed</title>");
    press_key(bar->field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return blank->title() == "Typed"; }));
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT(!blank->location_edit().text().isEmpty());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

// A row's texts only elide once they're wider than the room they can have, whatever fraction of a pixel they measure.
TEST_CASE(elytra_command_bar_rows_elide_only_texts_without_room)
{
    auto title_font = QApplication::font();
    title_font.setPixelSize(13);
    auto detail_font = QApplication::font();
    detail_font.setPixelSize(12);
    QRect room { 36, 0, 580, 34 };

    for (auto const* title : { "Add to Favorites", "Clear Browsing Data…", "Clear Today", "Close Current Window", "Close Tab", "Command Bar…", "Copy URL", "Downloads", "Appearance: Dark" }) {
        for (auto const* trailing : { "⇧⌘W", "⌥⌘L", "⇧⌘⌫", "Ctrl+Shift+W", "Switch to Tab · Work", "" }) {
            for (auto const* detail : { "example.com/a/page", "" }) {
                auto row = lay_out_elytra_command_bar_row(room, title, detail, trailing, title_font, detail_font);
                EXPECT_EQ(row.title, QString(title));
                EXPECT_EQ(row.trailing, QString(trailing));
                EXPECT_EQ(row.detail, QString(detail));
            }
        }
    }

    // A text that is too long elides, and stays clear of the one after it.
    QString long_text = QString("A very long title ").repeated(20);
    auto row = lay_out_elytra_command_bar_row(room, long_text, {}, "⇧⌘W", title_font, detail_font);
    EXPECT(row.title.endsWith("…"));
    EXPECT_EQ(row.trailing, "⇧⌘W");
    EXPECT(row.title_rect.right() < row.trailing_rect.left());
    EXPECT(QFontMetricsF(title_font).horizontalAdvance(row.title) <= row.title_rect.width());

    row = lay_out_elytra_command_bar_row(room, long_text, long_text, long_text, title_font, detail_font);
    EXPECT(row.title.endsWith("…"));
    EXPECT(row.detail.contains("…"));
    EXPECT(row.trailing.endsWith("…"));
    EXPECT(row.title_rect.right() < row.detail_rect.left());
    EXPECT(row.detail_rect.right() < row.trailing_rect.left());
    EXPECT(room.contains(row.trailing_rect));
}

// The other layouts keep Ctrl/Cmd+T for a blank tab, and have no Command Bar.
TEST_CASE(other_layouts_open_a_blank_tab_on_ctrl_t)
{
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    auto& window = new_active_window({ URL::about_blank() });
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);
    EXPECT_EQ(action, Application::the().new_tab_action());
    auto tab_count = window.tab_count();
    action->trigger();
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == tab_count + 1; }));
    EXPECT(!ElytraCommandBar::existing_for_window(window));

    window.close();
}

// Pages that are a link all over. A click on one that the page follows tells, in the page's title, that it was clicked.
static Test::PageServer page_of_links_server()
{
    return Test::PageServer { [](StringView path) -> Test::PageResponse {
        if (path == "/same-site"sv)
            return { .body = "<title>Links</title><a href='/plain' style='position:fixed;inset:0'>Same site</a>"sv };
        if (path == "/other-site"sv)
            return { .body = "<title>Links</title><a style='position:fixed;inset:0'>Other site</a><script>document.querySelector('a').href = `http://localhost:${location.port}/plain`</script>"sv };
        if (path == "/new-tab"sv)
            return { .body = "<title>Links</title><a href='/plain' target='_blank' style='position:fixed;inset:0'>New tab</a>"sv };
        if (path == "/script"sv)
            return { .body = "<title>Links</title><body onclick='location.href = `http://localhost:${location.port}/plain`' style='position:fixed;inset:0'>"sv };
        if (path == "/form"sv)
            return { .body = "<title>Links</title><form method='get'><button style='position:fixed;inset:0;width:100%'>Go</button></form><script>document.forms[0].action = `http://localhost:${location.port}/plain`</script>"sv };
        return { .body = "<title>Plain</title><body onclick='document.title = \"Clicked\"'><a href='/plain?next' style='position:fixed;inset:50% 0 0 0'>Next</a>"sv };
    } };
}

static void click_page(Tab& tab, Qt::KeyboardModifiers modifiers = Qt::NoModifier, QPointF where = { 0.5, 0.5 })
{
    auto& view = tab.view();
    QPointF position { view.width() * where.x(), view.height() * where.y() };
    QMouseEvent press(QEvent::MouseButtonPress, position, view.mapToGlobal(position), Qt::LeftButton, Qt::LeftButton, modifiers);
    QApplication::sendEvent(&view, &press);
    // NB: Only a press that comes from the system gives the view the focus.
    view.setFocus();
    QMouseEvent release(QEvent::MouseButtonRelease, position, view.mapToGlobal(position), Qt::LeftButton, Qt::NoButton, modifiers);
    QApplication::sendEvent(&view, &release);
}

static void wait_for_page(Tab& tab, QString const& title)
{
    VERIFY(QTest::qWaitFor([&] { return tab.is_loaded() && tab.title() == title && !tab.view().is_loading(); }));
}

static BrowserWindow& new_window_with_page(URL::URL const& url, WebView::IsPrivate is_private = WebView::IsPrivate::No)
{
    auto& window = Application::the().new_window({ url }, Application::the().configuration_for_new_window(), BrowserWindow::IsPopupWindow::No, is_private);
    // NB: A window of an earlier test can still be closing, and take the activation away as it goes.
    VERIFY(QTest::qWaitFor([&] {
        if (window.isActiveWindow() && Application::the().active_window_if_any() == &window)
            return true;
        window.activateWindow();
        return false;
    }));
    // NB: A private window shows no pinned items.
    if (is_private == WebView::IsPrivate::No)
        VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    wait_for_page(*window.current_tab(), "Links");
    return window;
}

static Tab& shift_click_into_peek(BrowserWindow& window)
{
    click_page(*window.current_tab(), Qt::ShiftModifier);
    VERIFY(QTest::qWaitFor([&] { return window.elytra_peek().shown_tab() != nullptr; }));
    auto& peek = *window.elytra_peek().shown_tab();
    wait_for_page(peek, "Plain");
    return peek;
}

TEST_CASE(elytra_shift_click_opens_a_peek)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* owner = window.current_tab();
    auto closed_units = Application::session_store(WebView::IsPrivate::No).recently_closed_units(100).size();

    QPointer<Tab> peek = &shift_click_into_peek(window);
    EXPECT_EQ(peek->url(), server.url("127.0.0.1"sv, "/plain"sv));
    EXPECT_EQ(owner->title(), "Links");

    // The card lies over the page, which is dimmed, with room all round, and follows it.
    auto* card = window.findChild<QWidget*>("LadybirdElytraPeek");
    auto* scrim = window.findChild<QWidget*>("LadybirdElytraPeekScrim");
    VERIFY(card && scrim);
    EXPECT(card->isVisible());
    EXPECT(scrim->isVisible());
    auto lies_in_scrim = [&] {
        return scrim->size() == owner->size() && scrim->geometry().adjusted(16, 16, -16, -16).contains(card->geometry());
    };
    EXPECT(lies_in_scrim());
    auto old_width = card->width();
    window.resize(window.width() + 60, window.height() + 40);
    EXPECT(QTest::qWaitFor([&] { return lies_in_scrim() && card->width() > old_width; }));

    // It has the focus, and is what the window's commands act on, but is no tab of the window or the session.
    EXPECT(peek->view().hasFocus());
    EXPECT_EQ(window.front_tab(), peek);
    EXPECT_EQ(window.current_tab(), owner);
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT(window.tab_index(peek) < 0);
    EXPECT(!peek->session_tab_id().has_value());
    EXPECT_EQ(Application::history_store().list_entries("localhost"_string).size(), 0u);
    EXPECT(QTest::qWaitFor([&] { return !Application::history_store().list_entries("plain"_string).is_empty(); }));

    // Links in it open in it, with Shift too.
    click_page(*peek, Qt::ShiftModifier, { 0.5, 0.75 });
    EXPECT(QTest::qWaitFor([&] { return peek && peek->url() == server.url("127.0.0.1"sv, "/plain?next"sv); }));
    EXPECT_EQ(window.elytra_peek().tabs().size(), 1u);
    EXPECT_EQ(window.tab_count(), 1);
    wait_for_page(*peek, "Plain");

    // Esc closes it, once the page has left the key alone, and gives the page behind the focus back.
    press_key(peek->view(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !peek; }));
    EXPECT(!window.elytra_peek().shown_tab());
    EXPECT_EQ(window.front_tab(), owner);
    EXPECT(owner->view().hasFocus());
    EXPECT_EQ(Application::session_store(WebView::IsPrivate::No).recently_closed_units(100).size(), closed_units);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_shift_click_on_a_new_tab_link_opens_a_peek)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/new-tab"sv));

    shift_click_into_peek(window);
    EXPECT_EQ(window.tab_count(), 1);
    window.elytra_peek().request_close_shown();
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));

    // Without Shift, it opens a tab.
    click_page(*window.current_tab());
    EXPECT(QTest::qWaitFor([&] { return window.tab_count() == 2; }));
    EXPECT(window.elytra_peek().tabs().is_empty());
    wait_for_page(*window.tab_at(1), "Plain");

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_peek_closes_with_the_close_shortcut_and_the_dimmed_page)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* owner = window.current_tab();

    shift_click_into_peek(window);
    auto* close_action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_W));
    VERIFY(close_action);
    close_action->trigger();
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(window.current_tab(), owner);
    VERIFY(QTest::qWaitFor([&] { return !window.findChild<QWidget*>("LadybirdElytraPeekScrim"); }));

    shift_click_into_peek(window);
    auto* scrim = window.findChild<QWidget*>("LadybirdElytraPeekScrim");
    VERIFY(scrim);
    QPointF corner { 2, 2 };
    QMouseEvent press(QEvent::MouseButtonPress, corner, scrim->mapToGlobal(corner), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(scrim, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, corner, scrim->mapToGlobal(corner), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(scrim, &release);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));
    EXPECT_EQ(owner->title(), "Links");

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

// Counts how often the pointer moves over a widget, unless a filter that was installed later keeps that from it.
class PointerMoveCounter final : public QObject {
public:
    explicit PointerMoveCounter(QWidget& widget)
    {
        widget.installEventFilter(this);
    }

    size_t moves { 0 };
    size_t leaves { 0 };

private:
    virtual bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::MouseMove)
            ++moves;
        if (event->type() == QEvent::Leave)
            ++leaves;
        return false;
    }
};

// macOS tells the page behind of the pointer too.
TEST_CASE(elytra_page_behind_a_peek_ignores_the_pointer)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto& view = window.current_tab()->view();
    PointerMoveCounter counter { view };
    auto move_pointer = [&] {
        QPointF position { view.width() * 0.5, view.height() * 0.5 };
        QMouseEvent move(QEvent::MouseMove, position, view.mapToGlobal(position), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
    };
    move_pointer();
    EXPECT_EQ(counter.moves, 1u);

    // The link that opened the Peek stops being highlighted, and stays so.
    auto leaves = counter.leaves;
    shift_click_into_peek(window);
    EXPECT(counter.leaves > leaves);
    auto moves = counter.moves;
    move_pointer();
    EXPECT_EQ(counter.moves, moves);

    window.elytra_peek().request_close_shown();
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));
    moves = counter.moves;
    move_pointer();
    EXPECT_EQ(counter.moves, moves + 1);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

#if defined(AK_OS_MACOS)
// What an earlier Peek painted is still there when the next one paints.
TEST_CASE(elytra_peek_dims_the_page_the_same_each_time)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));

    shift_click_into_peek(window);
    auto* scrim = window.findChild<QWidget*>("LadybirdElytraPeekScrim");
    VERIFY(scrim);
    QImage image(scrim->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    scrim->render(&image, {}, {}, QWidget::DrawChildren);
    auto first_color = image.pixelColor(2, 2);
    EXPECT(first_color.alpha() > 0);
    scrim->render(&image, {}, {}, QWidget::DrawChildren);
    EXPECT_EQ(image.pixelColor(2, 2).alpha(), first_color.alpha());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}
#endif

// The find bar of a Peek takes Esc before the Peek does.
TEST_CASE(elytra_find_in_page_acts_on_the_peek)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto& peek = shift_click_into_peek(window);

    Application::the().find_in_page_action()->trigger();
    auto* bar = peek.findChild<FindInPageWidget*>();
    VERIFY(bar && bar->isVisible());
    EXPECT(!window.current_tab()->findChild<FindInPageWidget*>());
    click_page(peek, Qt::NoModifier, { 0.5, 0.25 });
    VERIFY(QTest::qWaitFor([&] { return peek.title() == "Clicked"; }));
    press_key(peek.view(), Qt::Key_Escape);
    EXPECT(QTest::qWaitFor([&] { return !bar->isVisible(); }));
    EXPECT_EQ(window.elytra_peek().shown_tab(), &peek);

    // Reload is the Peek's as well.
    Application::the().reload_action()->trigger();
    wait_for_page(peek, "Plain");

    press_key(peek.view(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));
    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_peek_opens_as_a_tab_with_its_live_page)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    auto& peek = shift_click_into_peek(window);
    click_page(peek, Qt::NoModifier, { 0.5, 0.25 });
    VERIFY(QTest::qWaitFor([&] { return peek.title() == "Clicked"; }));

    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
    QApplication::sendEvent(&peek.view(), &press);
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 3; }));
    EXPECT_EQ(window.tab_at(1), &peek);
    EXPECT_EQ(window.current_tab(), &peek);
    EXPECT(window.elytra_peek().tabs().is_empty());
    EXPECT(peek.view().hasFocus());
    EXPECT(peek.session_tab_id().has_value());
    EXPECT_EQ(window.elytra_spaces().space_of(peek), window.elytra_spaces().current_space_id());
    VERIFY(QTest::qWaitFor([&] { return !window.findChild<QWidget*>("LadybirdElytraPeek"); }));

    // The page is still the one that was clicked, and it still works.
    EXPECT_EQ(peek.title(), "Clicked");
    EXPECT(peek.view().isVisible());
    click_page(peek, Qt::NoModifier, { 0.5, 0.75 });
    EXPECT(QTest::qWaitFor([&] { return peek.url() == server.url("127.0.0.1"sv, "/plain?next"sv); }));
    wait_for_page(peek, "Plain");

    // As any tab does, it now opens a Peek of its own.
    click_page(peek, Qt::ShiftModifier, { 0.5, 0.75 });
    EXPECT(QTest::qWaitFor([&] { return window.elytra_peek().tab_over(peek) != nullptr; }));
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().tab_over(peek)->view().is_loading(); }));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_links_from_a_pinned_tab_to_other_sites_open_a_peek)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    VERIFY(store.is_empty());
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/other-site"sv));
    auto* tab = window.current_tab();
    window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    window.pin_tab(*tab);
    // NB: The window tells the view of its item a little later.
    QTest::qWait(50);

    auto load = [&](StringView host, StringView path) {
        tab->view().load(server.url(host, path));
        VERIFY(QTest::qWaitFor([&] { return tab->url() == server.url(host, path); }));
        wait_for_page(*tab, "Links");
    };

    click_page(*tab);
    VERIFY(QTest::qWaitFor([&] { return window.elytra_peek().shown_tab() != nullptr; }));
    auto& peek = *window.elytra_peek().shown_tab();
    wait_for_page(peek, "Plain");
    EXPECT_EQ(peek.url(), server.url("localhost"sv, "/plain"sv));
    EXPECT_EQ(tab->url(), server.url("127.0.0.1"sv, "/other-site"sv));

    // As a tab, the page is the first of Today's.
    window.elytra_peek().open_shown_as_tab();
    EXPECT_EQ(window.tab_at(1), &peek);
    EXPECT(!peek.is_pinned());
    window.activate_tab(0);

    // A link to the same site stays in the tab, and so does a page or a form that goes elsewhere by itself.
    for (auto path : { "/same-site"sv, "/script"sv, "/form"sv }) {
        load("127.0.0.1"sv, path);
        click_page(*tab);
        VERIFY(QTest::qWaitFor([&] { return tab->title() == "Plain" && !tab->view().is_loading(); }));
        EXPECT(window.elytra_peek().tabs().is_empty());
    }

    // Away from its site, the tab follows links as any tab does.
    load("localhost"sv, "/same-site"sv);
    click_page(*tab);
    wait_for_page(*tab, "Plain");
    EXPECT(window.elytra_peek().tabs().is_empty());

    window.unpin_tab(*tab);
    EXPECT(store.is_empty());

    // So does one that isn't pinned.
    QTest::qWait(50);
    load("127.0.0.1"sv, "/other-site"sv);
    click_page(*tab);
    wait_for_page(*tab, "Plain");
    EXPECT_EQ(tab->url(), server.url("localhost"sv, "/plain"sv));
    EXPECT(window.elytra_peek().tabs().is_empty());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_peek_belongs_to_the_tab_it_was_opened_from)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    auto personal = store.first_space_id();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Harbor));
    Application::the().sidebar_items_changed();
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* owner = window.current_tab();
    auto& other_tab = window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());

    QPointer<Tab> peek = &shift_click_into_peek(window);
    auto* card = window.findChild<QWidget*>("LadybirdElytraPeek");
    auto* scrim = window.findChild<QWidget*>("LadybirdElytraPeekScrim");
    VERIFY(card && scrim);

    // Another tab, or another space, hides it, and coming back shows it.
    window.activate_tab(window.tab_index(&other_tab));
    EXPECT(!card->isVisible());
    EXPECT(!scrim->isVisible());
    EXPECT_EQ(window.front_tab(), &other_tab);
    window.activate_tab(window.tab_index(owner));
    EXPECT(card->isVisible());
    EXPECT(scrim->isVisible());
    EXPECT_EQ(window.front_tab(), peek);
    window.elytra_spaces().switch_to_space(work, ElytraSpaces::Transition::None);
    EXPECT(!card->isVisible());
    EXPECT(window.front_tab() != peek);
    window.elytra_spaces().switch_to_space(personal, ElytraSpaces::Transition::None);
    window.activate_tab(window.tab_index(owner));
    EXPECT(card->isVisible());
    EXPECT_EQ(window.front_tab(), peek);
    EXPECT_EQ(peek->title(), "Plain");

    // It closes with its tab.
    window.definitely_close_tab(window.tab_index(owner));
    VERIFY(QTest::qWaitFor([&] { return !peek; }));
    EXPECT(window.elytra_peek().tabs().is_empty());
    EXPECT_EQ(window.front_tab(), window.current_tab());

    close_window_and_wait(window);
    for (auto id : store.tabs_in_sidebar_order())
        store.remove_item(id);
    MUST(store.remove_space(work));
    Application::the().sidebar_items_changed();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_peek_closes_with_its_window_and_with_the_layout)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& session_store = Application::session_store(WebView::IsPrivate::No);

    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    QPointer<Tab> peek = &shift_click_into_peek(window);
    close_window_and_wait(window);
    EXPECT(!peek);

    // The window that closed has just the tab.
    auto closed_units = session_store.recently_closed_units(1);
    VERIFY(closed_units.size() == 1);
    EXPECT(closed_units.first().was_window);
    EXPECT_EQ(closed_units.first().tab_count, 1u);
    EXPECT_EQ(closed_units.first().active_url, server.url("127.0.0.1"sv, "/same-site"sv));

    auto& other_window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    peek = &shift_click_into_peek(other_window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    VERIFY(QTest::qWaitFor([&] { return !peek; }));
    EXPECT_EQ(other_window.front_tab(), other_window.current_tab());

    // The other layouts have no Peek. Shift-click does there what it always did.
    click_page(*other_window.current_tab(), Qt::ShiftModifier);
    wait_for_page(*other_window.current_tab(), "Plain");
    EXPECT(other_window.elytra_peek().tabs().is_empty());
    close_window_and_wait(other_window);
}

TEST_CASE(elytra_peek_of_a_private_window_is_private)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    Application::history_store().remove_entries_accessed_since(UnixDateTime::epoch());

    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv), WebView::IsPrivate::Yes);
    auto& peek = shift_click_into_peek(window);
    EXPECT_EQ(peek.view().is_private(), WebView::IsPrivate::Yes);
    QTest::qWait(50);
    EXPECT(Application::history_store().list_entries("127.0.0.1"_string).is_empty());

    // It joins the private window as a tab.
    window.elytra_peek().open_shown_as_tab();
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(window.current_tab(), &peek);
    EXPECT_EQ(peek.title(), "Plain");

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_command_bar_acts_on_the_peek)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* owner = window.current_tab();
    auto has_command = [](ElytraCommandBar& bar, StringView id) {
        return any_of(bar.results(), [&](auto const& result) { return result.command_id == id; });
    };

    auto& bar = open_command_bar(window);
    type_text(bar.field(), "> peek");
    EXPECT(!has_command(bar, "close-peek"sv));
    EXPECT(!has_command(bar, "open-peek-as-tab"sv));
    bar.close_immediately();

    auto& peek = shift_click_into_peek(window);

    // Ctrl/Cmd+L edits the Peek's address, and Return loads the page there.
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_L));
    VERIFY(action);
    action->trigger();
    VERIFY(bar.isVisible());
    EXPECT_EQ(bar.field().text(), qstring_from_ak_string(WebView::url_for_editing(peek.url())));
    type_text(bar.field(), qstring_from_ak_string(server.url("127.0.0.1"sv, "/plain?typed"sv).serialize()));
    press_key(bar.field(), Qt::Key_Return);
    EXPECT(QTest::qWaitFor([&] { return peek.url() == server.url("127.0.0.1"sv, "/plain?typed"sv); }));
    wait_for_page(peek, "Plain");
    EXPECT_EQ(owner->title(), "Links");
    EXPECT_EQ(window.tab_count(), 1);

    // The bar closes before the Peek does.
    open_command_bar(window);
    press_key(bar.field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar.isVisible(); }));
    EXPECT_EQ(window.elytra_peek().shown_tab(), &peek);

    activate_window(window);
    open_command_bar(window);
    type_text(bar.field(), "> open peek as tab");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "open-peek-as-tab"sv);
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 2; }));
    EXPECT_EQ(window.current_tab(), &peek);

    activate_window(window);
    window.activate_tab(0);
    shift_click_into_peek(window);
    open_command_bar(window);
    type_text(bar.field(), "> close peek");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "close-peek"sv);
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return !window.elytra_peek().shown_tab(); }));
    EXPECT_EQ(window.tab_count(), 2);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

// Each page's title is its path, whether it is visible, and whether it was clicked.
static Test::PageServer page_of_panes_server()
{
    return Test::PageServer { [](StringView path) -> Test::PageResponse {
        if (path == "/links"sv)
            return { .body = "<title>Links</title><a href='/plain' style='position:fixed;inset:0'>Same site</a>"sv };
        if (path == "/plain"sv)
            return { .body = "<title>Plain</title>"sv };
        return { .body = "<script>let clicked = '';const update = () => document.title = `${location.pathname} ${document.visibilityState}${clicked}`;onclick = () => { clicked = ' clicked'; update(); };document.onvisibilitychange = update;update();</script><body style='position:fixed;inset:0'>find me"sv };
    } };
}

static bool title_becomes(Tab& tab, QString const& title)
{
    return QTest::qWaitFor([&] { return tab.is_loaded() && tab.title() == title && !tab.view().is_loading(); });
}

// A window with a tab for each path, all loaded, and the first one selected.
static BrowserWindow& new_window_with_panes(Test::PageServer& server, Vector<StringView> const& paths, WebView::IsPrivate is_private = WebView::IsPrivate::No)
{
    Vector<URL::URL> urls;
    for (auto path : paths)
        urls.append(server.url("127.0.0.1"sv, path));
    auto& window = Application::the().new_window(urls, Application::the().configuration_for_new_window(), BrowserWindow::IsPopupWindow::No, is_private);
    window.resize(1200, 800);
    // NB: A window of an earlier test can still be closing, and take the activation away as it goes.
    VERIFY(QTest::qWaitFor([&] {
        if (window.isActiveWindow() && Application::the().active_window_if_any() == &window)
            return true;
        window.activateWindow();
        return false;
    }));
    VERIFY(QTest::qWaitFor([&] { return window.elytra_splits().is_available() && window.tab_count() == static_cast<int>(paths.size()); }));
    if (is_private == WebView::IsPrivate::No)
        VERIFY(QTest::qWaitFor([&] { return window.elytra_sidebar().is_active(); }));
    for (int i = window.tab_count() - 1; i >= 0; --i) {
        window.activate_tab(i);
        VERIFY(QTest::qWaitFor([&] { return window.tab_at(i)->is_loaded() && !window.tab_at(i)->view().is_loading() && !window.tab_at(i)->title().isEmpty(); }));
    }
    return window;
}

static void click_tab_in_sidebar(BrowserWindow& window, int index)
{
    auto& tab_bar = *window.tab_widget().tab_bar();
    QPointF position = tab_bar.elytra_sections().rect_of_tab(index).center();
    QMouseEvent press(QEvent::MouseButtonPress, position, tab_bar.mapToGlobal(position), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&tab_bar, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, position, tab_bar.mapToGlobal(position), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&tab_bar, &release);
}

static QWidget* shown_divider(BrowserWindow& window, qsizetype index = 0)
{
    QList<QWidget*> dividers;
    for (auto* divider : window.findChildren<QWidget*>("LadybirdElytraSplitDivider")) {
        if (divider->isVisible())
            dividers.append(divider);
    }
    return index < dividers.size() ? dividers[index] : nullptr;
}

static void drag_divider(QWidget& divider, QPoint distance)
{
    QPointF start = divider.rect().center();
    auto global_start = divider.mapToGlobal(start);
    auto global_end = global_start + distance;
    QMouseEvent press(QEvent::MouseButtonPress, start, global_start, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&divider, &press);
    QMouseEvent move(QEvent::MouseMove, start + distance, global_end, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&divider, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, start + distance, global_end, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&divider, &release);
}

TEST_CASE(elytra_pane_lengths_keep_to_the_minimum)
{
    EXPECT_EQ(elytra_pane_lengths(1008, Array<i64, 2> { 1, 1 }, 8, 240), (Vector<int> { 500, 500 }));
    EXPECT_EQ(elytra_pane_lengths(1008, Array<i64, 2> { 9000, 1000 }, 8, 240), (Vector<int> { 760, 240 }));
    EXPECT_EQ(elytra_pane_lengths(1016, Array<i64, 3> { 100, 100, 9800 }, 8, 240), (Vector<int> { 240, 240, 520 }));
    // What is left over goes to a pane, and without room for the minimum, all of them are equally long.
    EXPECT_EQ(elytra_pane_lengths(108, Array<i64, 3> { 1, 1, 1 }, 8, 10), (Vector<int> { 30, 30, 32 }));
    EXPECT_EQ(elytra_pane_lengths(308, Array<i64, 2> { 1, 9 }, 8, 240), (Vector<int> { 150, 150 }));
    EXPECT(elytra_pane_lengths(100, {}, 8, 10).is_empty());
}

TEST_CASE(elytra_split_shows_two_live_pages_side_by_side)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT(title_becomes(c, "/c hidden"));

    // The pane lands beside the current tab, in the strip too, and has the focus.
    EXPECT(splits.split(a, c));
    EXPECT_EQ(window.tab_at(0), &a);
    EXPECT_EQ(window.tab_at(1), &c);
    EXPECT_EQ(window.tab_at(2), &b);
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT_EQ(window.front_tab(), &c);
    EXPECT(c.view().hasFocus());
    EXPECT(a.isVisible() && c.isVisible() && !b.isVisible());
    EXPECT(splits.shows_page_of(a) && splits.shows_page_of(c) && !splits.shows_page_of(b));
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT(title_becomes(c, "/c visible"));
    EXPECT(title_becomes(b, "/b hidden"));

    // They share the page area, each with a page host of its own, and follow the window's size.
    auto lies_side_by_side = [&] {
        return a.geometry().right() + 1 + ElytraSplits::PANE_GAP == c.geometry().left() && a.height() == c.height() && a.x() == 0 && c.geometry().right() == a.parentWidget()->rect().right() && abs(a.width() - c.width()) <= 1;
    };
    EXPECT(lies_side_by_side());
    EXPECT(a.view().page_host() && c.view().page_host() && a.view().page_host() != c.view().page_host());
    auto old_width = a.width();
    window.resize(window.width() + 100, window.height() + 50);
    EXPECT(QTest::qWaitFor([&] { return lies_side_by_side() && a.width() > old_width; }));

    // A click in the other pane reaches its page, and gives it the focus.
    click_page(a);
    EXPECT_EQ(window.current_tab(), &a);
    EXPECT(a.view().hasFocus());
    EXPECT(title_becomes(a, "/a visible clicked"));
    EXPECT(title_becomes(c, "/c visible"));

    // Another tab hides the whole split, and either pane brings it back whole.
    window.activate_tab(2);
    EXPECT(!a.isVisible() && !c.isVisible() && b.isVisible());
    EXPECT_EQ(b.geometry(), b.parentWidget()->rect());
    EXPECT(title_becomes(a, "/a hidden clicked"));
    EXPECT(title_becomes(c, "/c hidden"));
    EXPECT(title_becomes(b, "/b visible"));
    EXPECT(!shown_divider(window));
    window.activate_tab(1);
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT(a.isVisible() && c.isVisible() && !b.isVisible());
    EXPECT(lies_side_by_side());
    EXPECT(title_becomes(a, "/a visible clicked"));
    EXPECT(title_becomes(b, "/b hidden"));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_panes_are_unloaded_only_while_their_split_is_hidden)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& other = window.new_tab_from_url(server.url("localhost"sv, "/other"sv), Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    EXPECT(title_becomes(other, "/other hidden"));
    EXPECT(splits.split(a, b));
    EXPECT_EQ(window.current_tab(), &b);

    // Neither pane may be unloaded while both show, and a discard that was already on its way is declined.
    EXPECT(!window.other_tabs_to_unload_with(a).has_value());
    EXPECT(!window.other_tabs_to_unload_with(b).has_value());
    window.discard_tab(a);
    EXPECT_EQ(window.tab_at(0), &a);
    EXPECT(a.is_loaded() && a.isVisible());

    // A hidden pane may be. The tab that stands in for it is a pane of the same split.
    window.activate_tab(window.tab_index(&other));
    EXPECT(title_becomes(a, "/a hidden"));
    EXPECT(title_becomes(b, "/b hidden"));
    VERIFY(QTest::qWaitFor([&] { return window.other_tabs_to_unload_with(a).has_value(); }));
    window.unload_tab(a);
    VERIFY(QTest::qWaitFor([&] { return !window.tab_at(0)->is_loaded(); }));
    EXPECT_EQ(window.tab_count(), 3);
    EXPECT(splits.are_in_same_split(*window.tab_at(0), *window.tab_at(1)));

    // Selecting either pane loads and shows both again.
    window.activate_tab(1);
    EXPECT(title_becomes(*window.tab_at(0), "/a visible"));
    EXPECT(title_becomes(*window.tab_at(1), "/b visible"));
    EXPECT_EQ(window.current_tab(), window.tab_at(1));
    EXPECT(window.tab_at(0)->isVisible() && window.tab_at(1)->isVisible());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_split_focus_moves_between_panes)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    splits.split(a, b);
    splits.split(b, c);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b, &c }));

    splits.focus_neighboring_pane(1);
    EXPECT_EQ(window.current_tab(), &a);
    splits.focus_neighboring_pane(-1);
    EXPECT_EQ(window.current_tab(), &c);
    splits.focus_neighboring_pane(-1);
    EXPECT_EQ(window.current_tab(), &b);

    // Find in page and the address act on the pane with the focus.
    auto* find_action = action_with_shortcut(window, QKeySequence(QKeySequence::Find));
    VERIFY(find_action);
    find_action->trigger();
    auto* find = b.findChild<FindInPageWidget*>();
    EXPECT(find && find->isVisible());
    EXPECT(!a.findChild<FindInPageWidget*>() || !a.findChild<FindInPageWidget*>()->isVisible());
    auto* location_action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_L));
    VERIFY(location_action);
    activate_window(window);
    location_action->trigger();
    auto* bar = ElytraCommandBar::existing_for_window(window);
    VERIFY(bar && bar->isVisible());
    EXPECT_EQ(bar->field().text(), qstring_from_ak_string(WebView::url_for_editing(b.url())));
    type_text(bar->field(), qstring_from_ak_string(server.url("127.0.0.1"sv, "/typed"sv).serialize()));
    press_key(bar->field(), Qt::Key_Return);
    EXPECT(title_becomes(b, "/typed visible"));
    EXPECT_EQ(splits.panes_of(a).size(), 3u);

    // The close shortcut closes that pane, and the one after it takes over.
    activate_window(window);
    auto* close_action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::Key_W));
    VERIFY(close_action);
    close_action->trigger();
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 2; }));
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT(a.isVisible() && c.isVisible());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &c }));

    // A split with one pane left is a tab again.
    close_action->trigger();
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 1; }));
    EXPECT_EQ(window.current_tab(), &a);
    EXPECT(!splits.has_splits());
    EXPECT_EQ(a.geometry(), a.parentWidget()->rect());
    EXPECT(a.view().page_host() && a.view().page_host()->shows(a.view()));
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT(!Application::sidebar_store().tab_split(*a.session_tab_id()).has_value());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_split_is_one_row_of_the_sidebar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv, "/d"sv });
    auto& splits = window.elytra_splits();
    auto& sections = window.tab_widget().tab_bar()->elytra_sections();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto& d = *window.tab_at(3);
    auto row_height = sections.rect_of_tab(0).height();
    auto content_height = *sections.content_height();
    splits.split(b, c);

    auto rect_of = [&](Tab& tab) { return sections.rect_of_tab(window.tab_index(&tab)); };
    EXPECT_EQ(rect_of(b).top(), rect_of(a).top() + row_height);
    EXPECT_EQ(rect_of(c).top(), rect_of(b).top());
    EXPECT(rect_of(c).left() > rect_of(b).center().x());
    EXPECT_EQ(rect_of(b).left(), rect_of(a).left());
    EXPECT(abs(rect_of(c).right() - rect_of(a).right()) <= 1);
    EXPECT_EQ(rect_of(d).top(), rect_of(b).top() + row_height);
    EXPECT_EQ(*sections.content_height(), content_height - row_height);

    // A click on a segment selects the split, with that pane focused.
    click_tab_in_sidebar(window, window.tab_index(&a));
    EXPECT_EQ(window.current_tab(), &a);
    click_tab_in_sidebar(window, window.tab_index(&b));
    EXPECT_EQ(window.current_tab(), &b);
    EXPECT(b.isVisible() && c.isVisible());
    click_tab_in_sidebar(window, window.tab_index(&c));
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT(b.isVisible() && c.isVisible());

    // A pane takes the others along, and no tab stays among them.
    window.move_tab(window.tab_index(&b), 0);
    EXPECT(QTest::qWaitFor([&] { return window.tab_at(0) == &b && window.tab_at(1) == &c && window.tab_at(2) == &a; }));
    window.move_tab(window.tab_index(&a), 1);
    EXPECT(QTest::qWaitFor([&] { return window.tab_index(&c) == window.tab_index(&b) + 1; }));
    auto& new_tab = window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::at_index(window.tab_index(&c)));
    EXPECT_EQ(window.tab_index(&c), window.tab_index(&b) + 1);
    EXPECT_EQ(window.tab_index(&new_tab), window.tab_index(&c) + 1);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_split_dividers_resize_the_panes)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    splits.split(a, b);
    auto* divider = shown_divider(window);
    VERIFY(divider);

    auto old_width = a.width();
    drag_divider(*divider, { 60, 0 });
    EXPECT(abs(a.width() - (old_width + 60)) <= 1);
    EXPECT_EQ(b.x(), a.geometry().right() + 1 + ElytraSplits::PANE_GAP);
    auto stored = Application::sidebar_store().tab_split(*a.session_tab_id());
    VERIFY(stored.has_value());
    EXPECT(stored->share > 5000);

    drag_divider(*divider, { 5000, 0 });
    EXPECT(abs(b.width() - ElytraSplits::MINIMUM_PANE_WIDTH) <= 1);
    drag_divider(*divider, { -5000, 0 });
    EXPECT(abs(a.width() - ElytraSplits::MINIMUM_PANE_WIDTH) <= 1);
    QMouseEvent double_click(QEvent::MouseButtonDblClick, QPointF(2, 2), divider->mapToGlobal(QPointF(2, 2)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(divider, &double_click);
    EXPECT(abs(a.width() - b.width()) <= 1);

    splits.set_stacked(a, true);
    EXPECT_EQ(a.width(), b.width());
    EXPECT_EQ(b.y(), a.geometry().bottom() + 1 + ElytraSplits::PANE_GAP);
    auto old_height = a.height();
    drag_divider(*divider, { 0, -40 });
    EXPECT(abs(a.height() - (old_height - 40)) <= 1);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_are_made_from_the_command_bar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& c = *window.tab_at(2);

    // "Split with…" asks for the tab.
    auto& bar = open_command_bar(window);
    type_text(bar.field(), "> split with");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "split-with"sv);
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return bar.isVisible() && bar.field().text() == "> Split with: "; }));
    type_text(bar.field(), "> Split with: /c");
    VERIFY(!bar.results().is_empty());
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return splits.has_splits(); }));
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &c }));

    // A new pane gets what is chosen in the bar, and nothing changes when it's dismissed.
    activate_window(window);
    splits.choose_new_pane();
    VERIFY(bar.isVisible());
    EXPECT_EQ(bar.purpose(), ElytraCommandBar::Purpose::NewPane);
    press_key(bar.field(), Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !bar.isVisible(); }));
    EXPECT_EQ(window.tab_count(), 3);
    EXPECT_EQ(splits.panes_of(a).size(), 2u);

    activate_window(window);
    splits.choose_new_pane();
    type_text(bar.field(), qstring_from_ak_string(server.url("127.0.0.1"sv, "/new"sv).serialize()));
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 4; }));
    EXPECT_EQ(splits.panes_of(a).size(), 3u);
    EXPECT(title_becomes(*window.current_tab(), "/new visible"));
    EXPECT_EQ(splits.panes_of(a)[2], window.current_tab());

    activate_window(window);
    splits.choose_new_pane();
    type_text(bar.field(), "/b");
    VERIFY(!bar.results().is_empty());
    EXPECT(bar.results().first().tab_id.has_value());
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return splits.panes_of(a).size() == 4; }));
    EXPECT(!splits.can_add_pane_to(a));
    activate_window(window);
    splits.choose_new_pane();
    EXPECT(!bar.isVisible());

    open_command_bar(window);
    type_text(bar.field(), "> stack panes");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "toggle-stacked-split"sv);
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return splits.is_stacked(a); }));

    activate_window(window);
    auto* focused = window.current_tab();
    open_command_bar(window);
    type_text(bar.field(), "> separate split");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "separate-split"sv);
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return !splits.has_splits(); }));
    EXPECT_EQ(window.tab_count(), 4);
    EXPECT_EQ(window.current_tab(), focused);
    EXPECT(!a.isVisible() && focused->isVisible());
    EXPECT(title_becomes(a, "/a hidden"));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_are_made_from_the_tab_menu_and_by_a_drop_on_the_page)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);

    auto action_of = [](Tab& tab, QString const& text) -> QAction* {
        emit tab.context_menu()->aboutToShow();
        for (auto* action : tab.context_menu()->actions()) {
            if (action->text().remove('&') == text)
                return action;
        }
        return nullptr;
    };
    auto* open_action = action_of(b, "Open in Split View");
    VERIFY(open_action);
    EXPECT(open_action->isVisible() && open_action->isEnabled());
    EXPECT(!action_of(b, "Separate Split")->isVisible());
    EXPECT(!action_of(a, "Open in Split View")->isVisible());
    EXPECT(action_of(a, "Add Split Pane…")->isVisible() && action_of(a, "Add Split Pane…")->isEnabled());
    EXPECT(!action_of(b, "Add Split Pane…")->isVisible());
    open_action->trigger();
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT(!action_of(b, "Open in Split View")->isVisible());
    action_of(b, "Separate Split")->trigger();
    EXPECT(!splits.has_splits());

    // The press on the dragged tab selected it, so the page beside it is that of the tab before it.
    window.activate_tab(window.tab_index(&a));
    window.activate_tab(window.tab_index(&c));
    auto& page_area = *a.parentWidget();
    auto left_edge = page_area.mapToGlobal(QPoint(20, 200));
    auto middle = page_area.mapToGlobal(QPoint(page_area.width() / 2, 200));
    EXPECT(splits.update_page_drag(c, left_edge, {}, {}));
    EXPECT_EQ(window.current_tab(), &a);
    auto* drop_zone = window.findChild<QWidget*>("LadybirdElytraSplitDropZone");
    VERIFY(drop_zone);
    EXPECT(drop_zone->isVisible());
    auto left_zone = drop_zone->geometry();
    EXPECT(splits.update_page_drag(c, middle, {}, {}));
    EXPECT(drop_zone->isVisible() && drop_zone->x() > left_zone.right());
    EXPECT(!splits.update_page_drag(c, page_area.mapToGlobal(QPoint(-60, 200)), {}, {}));
    EXPECT(splits.update_page_drag(c, left_edge, {}, {}));
    EXPECT(splits.drop_on_page(c, left_edge));
    EXPECT(!drop_zone->isVisible());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &c, &a }));
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT(!splits.update_page_drag(c, left_edge, {}, {}));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_tab_dragged_from_the_sidebar_splits_at_the_edges_of_the_page)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto& tab_bar = *window.tab_widget().tab_bar();
    auto send = [&](QEvent::Type type, QPoint global_position, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QCursor::setPos(global_position);
        QMouseEvent event(type, tab_bar.mapFromGlobal(QPointF(global_position)), QPointF(global_position), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&tab_bar, &event);
    };
    auto drag_to = [&](Tab& tab, QPoint page_position, Qt::MouseButton release = Qt::LeftButton) {
        auto start = tab_bar.mapToGlobal(tab_bar.elytra_sections().rect_of_tab(window.tab_index(&tab)).center());
        send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        EXPECT_EQ(window.current_tab(), &tab);
        send(QEvent::MouseMove, start + QPoint(0, QApplication::startDragDistance() + 4), Qt::NoButton, Qt::LeftButton);
        EXPECT_EQ(TabBar::dragged_tab(), &tab);
        auto& page_area = *tab.parentWidget();
        auto destination = page_area.mapToGlobal(page_position);
        send(QEvent::MouseMove, page_area.mapToGlobal(QPoint(page_area.width() / 2, page_position.y())), Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseMove, destination, Qt::NoButton, Qt::LeftButton);
        auto* drop_zone = window.findChild<QWidget*>("LadybirdElytraSplitDropZone");
        EXPECT(drop_zone && drop_zone->isVisible());
        if (release == Qt::LeftButton)
            send(QEvent::MouseButtonRelease, destination, Qt::LeftButton, Qt::NoButton);
        else
            press_key(tab_bar, Qt::Key_Escape);
        EXPECT(!drop_zone->isVisible());
        EXPECT(!TabBar::dragged_tab());
    };
    auto right_edge = QPoint(a.parentWidget()->width() - 20, 300);

    // Escape cancels the drag.
    drag_to(c, right_edge, Qt::NoButton);
    EXPECT(!splits.has_splits());
    window.activate_tab(0);

    drag_to(c, right_edge);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &c }));
    EXPECT(a.isVisible() && c.isVisible());
    drag_to(b, { 20, 300 });
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &b, &a, &c }));
    EXPECT_EQ(window.current_tab(), &b);
    EXPECT_EQ(window.tab_count(), 3);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

static void open_link_in_split(bool from_pinned_tab)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/links"sv });
    auto& splits = window.elytra_splits();
    auto& links = *window.tab_at(1);
    if (from_pinned_tab)
        window.pin_tab(links);
    window.activate_tab(window.tab_index(&links));

    auto position = links.view().rect().center();
    // NB: The menu runs an event loop of its own until it closes.
    QPointer<QAction> open_action;
    QTimer menu_timer;
    QObject::connect(&menu_timer, &QTimer::timeout, &window, [&] {
        auto* menu = as_if<QMenu>(QApplication::activePopupWidget());
        if (!menu)
            return;
        menu_timer.stop();
        for (auto* action : menu->actions()) {
            if (action->text().remove('&') == "Open Link in Split View")
                open_action = action;
        }
        if (open_action)
            open_action->trigger();
        menu->close();
    });
    menu_timer.start(20);
    QContextMenuEvent event(QContextMenuEvent::Mouse, position, links.view().mapToGlobal(position));
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(position), QPointF(links.view().mapToGlobal(position)), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(&links.view(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(position), QPointF(links.view().mapToGlobal(position)), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&links.view(), &release);
    QApplication::sendEvent(&links.view(), &event);
    VERIFY(QTest::qWaitFor([&] { return splits.is_in_split(links); }));
    EXPECT_EQ(window.tab_count(), 3);
    auto& opened = *splits.panes_of(links)[1];
    EXPECT_EQ(window.current_tab(), &opened);
    EXPECT(QTest::qWaitFor([&] { return opened.url().serialize_path() == "/plain"sv; }));
    EXPECT_EQ(links.is_pinned(), from_pinned_tab);
    EXPECT(!opened.is_pinned());
    if (from_pinned_tab)
        window.unpin_tab(links);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_link_opens_in_a_split)
{
    open_link_in_split(false);
    open_link_in_split(true);
}

TEST_CASE(elytra_hidden_sidebar_stays_out_and_takes_drops_during_a_drag)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& tab_bar = *window.tab_widget().tab_bar();
    auto& chrome = window.tab_widget().elytra_chrome();
    chrome.set_vertical_tabs_expanded(false);
    // NB: The sidebar slides away again without the pointer over it, and has its place once it is all the way out.
    QCursor::setPos(window.tab_widget().mapToGlobal(QPoint(3, 300)));
    chrome.reveal_hidden_sidebar();
    QTest::qWait(300);

    auto send = [&](QEvent::Type type, QPoint global_position, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QCursor::setPos(global_position);
        QMouseEvent event(type, tab_bar.mapFromGlobal(QPointF(global_position)), QPointF(global_position), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&tab_bar, &event);
    };
    auto start = tab_bar.mapToGlobal(tab_bar.elytra_sections().rect_of_tab(1).center());
    EXPECT(chrome.sidebar_covers(start));
    send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseMove, start + QPoint(0, QApplication::startDragDistance() + 4), Qt::NoButton, Qt::LeftButton);
    EXPECT_EQ(TabBar::dragged_tab(), &b);
    auto* drop_zone = window.findChild<QWidget*>("LadybirdElytraSplitDropZone");
    EXPECT(!drop_zone || !drop_zone->isVisible());
    EXPECT_EQ(window.current_tab(), &b);

    auto& page_area = *b.parentWidget();
    auto right = page_area.mapToGlobal(QPoint(page_area.width() - 20, 300));
    send(QEvent::MouseMove, right, Qt::NoButton, Qt::LeftButton);
    QTest::qWait(500);
    EXPECT(chrome.sidebar_is_held_out());
    EXPECT(tab_bar.isVisible());
    EXPECT_EQ(TabBar::dragged_tab(), &b);
    send(QEvent::MouseButtonRelease, right, Qt::LeftButton, Qt::NoButton);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT(!chrome.sidebar_is_held_out());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_tab_dropped_on_another_tab_splits_with_it)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto& tab_bar = *window.tab_widget().tab_bar();
    auto rect_of = [&](Tab& tab) { return tab_bar.elytra_sections().rect_of_tab(window.tab_index(&tab)); };
    auto send = [&](QEvent::Type type, QPoint position, Qt::MouseButton button, Qt::MouseButtons buttons) {
        auto global_position = tab_bar.mapToGlobal(position);
        QCursor::setPos(global_position);
        QMouseEvent event(type, QPointF(position), QPointF(global_position), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&tab_bar, &event);
    };
    auto drag = [&](Tab& tab, QPoint destination) {
        auto start = rect_of(tab).center();
        send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, start + QPoint(0, QApplication::startDragDistance() + 4), Qt::NoButton, Qt::LeftButton);
        EXPECT_EQ(TabBar::dragged_tab(), &tab);
        send(QEvent::MouseMove, destination, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, destination, Qt::LeftButton, Qt::NoButton);
        EXPECT(!TabBar::dragged_tab());
    };

    // Near the edge of a row, the tab still goes between the rows.
    drag(c, { rect_of(a).center().x(), rect_of(a).top() + 2 });
    EXPECT(!splits.has_splits());
    EXPECT_EQ(window.tab_at(0), &c);

    drag(c, rect_of(a).center());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &c }));
    EXPECT_EQ(window.current_tab(), &c);

    // A split's row takes the tab as a pane after the one it was dropped on.
    drag(b, rect_of(a).center());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b, &c }));
    EXPECT_EQ(window.tab_count(), 3);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_split_moves_to_another_space_whole)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& spaces = window.elytra_spaces();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto first_space = spaces.current_space_id();
    auto space_id = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Neutral));
    Application::the().sidebar_items_changed();

    splits.split(a, b);
    spaces.move_tab_to_space(b, space_id);
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(window.current_tab(), &c);
    EXPECT(c.isVisible() && !a.isVisible() && !b.isVisible());
    EXPECT_EQ(c.geometry(), c.parentWidget()->rect());
    EXPECT_EQ(spaces.space_of(a), space_id);
    QTest::qWait(20);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT(title_becomes(a, "/a hidden"));

    spaces.switch_to_space(space_id);
    EXPECT(QTest::qWaitFor([&] { return a.isVisible() && b.isVisible() && window.tab_index(&b) == window.tab_index(&a) + 1; }));
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT(title_becomes(b, "/b visible"));
    EXPECT(title_becomes(c, "/c hidden"));
    spaces.switch_to_space(first_space);
    EXPECT(QTest::qWaitFor([&] { return !a.isVisible() && !b.isVisible() && c.isVisible(); }));
    EXPECT_EQ(splits.panes_of(a).size(), 2u);

    close_window_and_wait(window);
    MUST(store.remove_space(space_id));
    Application::the().sidebar_items_changed();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_come_back_with_their_window)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    Vector<RestoredSessionTab> tabs;
    Optional<SessionWindowId> window_id;
    double portion = 0;
    {
        auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
        auto& a = *window.tab_at(0);
        auto& b = *window.tab_at(1);
        window.elytra_splits().split(b, a);
        drag_divider(*shown_divider(window), { 100, 0 });
        portion = static_cast<double>(b.width()) / b.parentWidget()->width();
        window.activate_tab(2);
        for (int i = 0; i < window.tab_count(); ++i)
            tabs.append({ *window.tab_at(i)->session_tab_id(), window.tab_at(i)->url(), false });
        window_id = window.session_window_id();
        close_window_and_wait(window);
    }

    auto* window = new BrowserWindow({}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, window_id);
    window->restore_tabs(tabs, 2);
    window->resize(1200, 800);
    window->show();
    auto& splits = window->elytra_splits();
    VERIFY(QTest::qWaitFor([&] { return splits.has_splits(); }));
    auto& b = *window->tab_at(0);
    auto& a = *window->tab_at(1);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &b, &a }));

    // The panes wait to load, like any restored tab, until their split is selected, which loads both.
    window->activate_tab(1);
    EXPECT(a.is_loaded() && b.is_loaded());
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT(title_becomes(b, "/b visible"));
    EXPECT(abs((static_cast<double>(b.width()) / b.parentWidget()->width()) - portion) < 0.01);

    close_window_and_wait(*window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

static void send_mouse_to_tab_bar(BrowserWindow& window, QEvent::Type type, QPoint position, Qt::MouseButton button, Qt::MouseButtons buttons)
{
    auto& tab_bar = *window.tab_widget().tab_bar();
    auto global_position = tab_bar.mapToGlobal(position);
    QCursor::setPos(global_position);
    QMouseEvent event(type, QPointF(position), QPointF(global_position), button, buttons, Qt::NoModifier);
    QApplication::sendEvent(&tab_bar, &event);
}

static void drag_in_sidebar(BrowserWindow& window, QPoint start, QPoint destination)
{
    send_mouse_to_tab_bar(window, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    send_mouse_to_tab_bar(window, QEvent::MouseMove, start + QPoint(0, QApplication::startDragDistance() + 4), Qt::NoButton, Qt::LeftButton);
    EXPECT(TabBar::dragged_tab());
    send_mouse_to_tab_bar(window, QEvent::MouseMove, destination, Qt::NoButton, Qt::LeftButton);
    send_mouse_to_tab_bar(window, QEvent::MouseButtonRelease, destination, Qt::LeftButton, Qt::NoButton);
    EXPECT(!TabBar::dragged_tab());
}

static void remove_all_sidebar_items()
{
    auto& store = Application::sidebar_store();
    for (auto item_id : store.tabs_in_sidebar_order())
        store.remove_item(item_id);
    Application::the().sidebar_items_changed();
}

TEST_CASE(elytra_pinned_tab_keeps_its_place_in_a_split)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv, "/d"sv });
    auto& splits = window.elytra_splits();
    auto& sidebar = window.elytra_sidebar();
    auto& sections = window.tab_widget().tab_bar()->elytra_sections();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto& d = *window.tab_at(3);
    auto rect_of = [&](Tab& tab) { return sections.rect_of_tab(window.tab_index(&tab)); };
    auto segment_of = [&](Tab& tab) { return sections.segment_rect_of_pinned_tab(window.tab_index(&tab)); };

    auto folder_id = MUST(store.add_folder(window.elytra_spaces().pinned_location(), {}, "Folder"_string));
    Application::the().sidebar_items_changed();
    window.pin_tab(a);
    sidebar.drop_tab_in_sidebar(b, { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = folder_id, .index = 0 });
    auto item_id = *b.sidebar_item_id();
    auto home_url = *store.item(item_id)->home_url;
    auto expect_item_is_intact = [&](Tab& tab) {
        EXPECT(tab.is_pinned());
        EXPECT_EQ(tab.sidebar_item_id(), item_id);
        VERIFY(store.contains(item_id));
        EXPECT_EQ(store.item(item_id)->parent_folder_id, folder_id);
        EXPECT_EQ(*store.item(item_id)->home_url, home_url);
        EXPECT_EQ(store.tabs_in_sidebar_order().size(), 2u);
    };
    auto place_of_row = rect_of(b);
    auto content_height = *sections.content_height();

    // The pinned tab shows beside the Today tab, in the order the split has them, and keeps its row.
    window.activate_tab(window.tab_index(&b));
    EXPECT(splits.can_add_pane_to(b));
    EXPECT(splits.split(b, d));
    EXPECT(b.isVisible() && d.isVisible());
    EXPECT(title_becomes(b, "/b visible"));
    EXPECT(title_becomes(d, "/d visible"));
    EXPECT(b.x() < d.x());
    expect_item_is_intact(b);
    EXPECT_EQ(rect_of(b), place_of_row);
    EXPECT_EQ(*sections.content_height(), content_height);
    VERIFY(segment_of(b).has_value());
    EXPECT_EQ(segment_of(b)->top(), rect_of(d).top());
    EXPECT(segment_of(b)->center().x() < rect_of(d).left());
    EXPECT(rect_of(d).top() > rect_of(c).top());
    EXPECT(!segment_of(a).has_value());

    // A click on its segment focuses it, as one on its row does.
    window.activate_tab(window.tab_index(&d));
    send_mouse_to_tab_bar(window, QEvent::MouseButtonPress, segment_of(b)->center(), Qt::LeftButton, Qt::LeftButton);
    send_mouse_to_tab_bar(window, QEvent::MouseButtonRelease, segment_of(b)->center(), Qt::LeftButton, Qt::NoButton);
    EXPECT_EQ(window.current_tab(), &b);
    window.activate_tab(window.tab_index(&c));
    EXPECT(!b.isVisible() && !d.isVisible());
    click_tab_in_sidebar(window, window.tab_index(&b));
    EXPECT(b.isVisible() && d.isVisible());

    // It is a pane in a closed folder, too.
    store.set_collapsed(folder_id, true);
    Application::the().sidebar_items_changed();
    EXPECT(rect_of(b).isEmpty());
    EXPECT(segment_of(b).has_value());
    window.tab_widget().tab_bar()->grab();
    drag_in_sidebar(window, segment_of(b)->center(), { rect_of(c).center().x(), rect_of(c).top() + 2 });
    EXPECT(QTest::qWaitFor([&] { return rect_of(d).top() < rect_of(c).top(); }));
    expect_item_is_intact(b);
    EXPECT_EQ(splits.panes_of(d), (Vector<Tab*> { &b, &d }));
    store.set_collapsed(folder_id, false);
    Application::the().sidebar_items_changed();

    // No tab lands between the panes, and new tabs still go below the pinned ones.
    auto& new_tab = window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::at_index(window.pinned_tab_count()));
    EXPECT(!new_tab.is_pinned());
    EXPECT_EQ(window.tab_index(&new_tab), window.pinned_tab_count());
    EXPECT(QTest::qWaitFor([&] { return new_tab.is_loaded() && !new_tab.view().is_loading(); }));
    window.close_tab_without_keeping_it(window.tab_index(&new_tab));

    // Separating the split leaves both tabs as they were.
    splits.separate(b);
    EXPECT(!segment_of(b).has_value());
    EXPECT_EQ(rect_of(b), place_of_row);
    EXPECT(b.is_loaded());
    expect_item_is_intact(b);

    // Closing the pane unloads the item, and leaves its row.
    splits.split(b, d);
    window.activate_tab(window.tab_index(&b));
    send_mouse_to_tab_bar(window, QEvent::MouseMove, segment_of(b)->center(), Qt::NoButton, Qt::NoButton);
    auto close_button = sections.close_button_rect_of_pinned_segment(window.tab_index(&b));
    VERIFY(!close_button.isEmpty());
    send_mouse_to_tab_bar(window, QEvent::MouseButtonPress, close_button.center(), Qt::LeftButton, Qt::LeftButton);
    send_mouse_to_tab_bar(window, QEvent::MouseButtonRelease, close_button.center(), Qt::LeftButton, Qt::NoButton);
    EXPECT(QTest::qWaitFor([&] { return !splits.has_splits(); }));
    EXPECT_EQ(window.current_tab(), &d);
    EXPECT(d.isVisible());
    EXPECT_EQ(window.tab_count(), 4);
    auto& unloaded = *window.tab_at(1 - window.tab_index(&a));
    EXPECT(!unloaded.is_loaded());
    expect_item_is_intact(unloaded);

    // An unloaded item loads as it becomes a pane, also with another pinned tab, whose split comes first below the divider.
    EXPECT(splits.split(a, unloaded));
    EXPECT(unloaded.is_loaded());
    EXPECT(title_becomes(unloaded, "/b visible"));
    EXPECT(title_becomes(a, "/a visible"));
    EXPECT_EQ(segment_of(a)->top(), segment_of(unloaded)->top());
    EXPECT(segment_of(a)->bottom() < min(rect_of(c).top(), rect_of(d).top()));
    expect_item_is_intact(unloaded);
    EXPECT_EQ(window.tab_index(&a), 1 - window.tab_index(&unloaded));

    // Clear takes that row away, and closes neither pane.
    sidebar.clear_today_tabs();
    EXPECT(QTest::qWaitFor([&] { return window.tab_count() == 2; }));
    EXPECT(!splits.has_splits());
    EXPECT(a.is_loaded() && unloaded.is_loaded());

    // Pinning and unpinning a pane keeps the split.
    auto& e = window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    EXPECT(splits.split(a, e));
    window.pin_tab(e);
    QTest::qWait(20);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &e }));
    window.unpin_tab(e);
    QTest::qWait(20);
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &e }));

    close_window_and_wait(window);
    store.remove_item(folder_id);
    remove_all_sidebar_items();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_pinned_tabs_are_dragged_into_splits)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv, "/d"sv });
    auto& splits = window.elytra_splits();
    auto& sections = window.tab_widget().tab_bar()->elytra_sections();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    auto& d = *window.tab_at(3);
    window.elytra_sidebar().set_tab_favorite(a, true);
    window.pin_tab(b);
    auto rect_of = [&](Tab& tab) { return sections.rect_of_tab(window.tab_index(&tab)); };

    // A Today tab goes beside a pinned one dropped on the middle of its row, and is pinned near its edge.
    drag_in_sidebar(window, rect_of(c).center(), rect_of(b).center());
    EXPECT_EQ(splits.panes_of(b), (Vector<Tab*> { &b, &c }));
    EXPECT(!c.is_pinned() && b.is_pinned());
    splits.separate(b);

    // The same goes for the middle of a Favorite's tile, and for its side.
    drag_in_sidebar(window, rect_of(c).center(), rect_of(a).center());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &c }));
    EXPECT(!c.is_pinned() && window.elytra_sidebar().tab_is_favorite(a));
    splits.separate(a);
    drag_in_sidebar(window, rect_of(c).center(), { rect_of(a).left() + 3, rect_of(a).center().y() });
    EXPECT(!splits.has_splits());
    EXPECT(window.elytra_sidebar().tab_is_favorite(c));
    window.unpin_tab(c);

    // A pinned tab goes beside a Today tab, and stays pinned.
    drag_in_sidebar(window, rect_of(b).center(), rect_of(d).center());
    EXPECT_EQ(splits.panes_of(d), (Vector<Tab*> { &d, &b }));
    EXPECT(b.is_pinned());
    splits.separate(b);

    // So does a Favorite dropped on the page.
    window.activate_tab(window.tab_index(&d));
    auto& page_area = *d.parentWidget();
    auto left_half = window.tab_widget().tab_bar()->mapFromGlobal(page_area.mapToGlobal(QPoint(20, 300)));
    drag_in_sidebar(window, rect_of(a).center(), left_half);
    EXPECT_EQ(splits.panes_of(d), (Vector<Tab*> { &a, &d }));
    EXPECT(window.elytra_sidebar().tab_is_favorite(a));
    EXPECT_EQ(store.tabs_in_sidebar_order().size(), 2u);

    // Its tile still moves among the Favorites, and it stays a pane.
    // NB: The sidebar's layout gives the tab bar its new height a moment after its rows change.
    VERIFY(QTest::qWaitFor([&] { return rect_of(b).top() > rect_of(a).bottom() + 1; }));
    drag_in_sidebar(window, rect_of(a).center(), { rect_of(b).center().x(), rect_of(b).top() + 2 });
    QTest::qWait(20);
    EXPECT(!window.elytra_sidebar().tab_is_favorite(a) && a.is_pinned());
    EXPECT_EQ(splits.panes_of(d), (Vector<Tab*> { &a, &d }));

    close_window_and_wait(window);
    remove_all_sidebar_items();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_are_made_from_a_pinned_tab_with_the_menus_and_the_command_bar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    window.pin_tab(a);
    auto action_of = [](Tab& tab, QString const& text) -> QAction* {
        emit tab.context_menu()->aboutToShow();
        for (auto* action : tab.context_menu()->actions()) {
            if (action->text().remove('&') == text)
                return action;
        }
        return nullptr;
    };
    EXPECT(action_of(a, "Add Split Pane…")->isEnabled());
    window.activate_tab(window.tab_index(&b));
    EXPECT(action_of(a, "Open in Split View")->isVisible() && action_of(a, "Open in Split View")->isEnabled());
    action_of(a, "Open in Split View")->trigger();
    EXPECT_EQ(splits.panes_of(b), (Vector<Tab*> { &b, &a }));
    action_of(a, "Separate Split")->trigger();
    EXPECT(!splits.has_splits());

    window.activate_tab(window.tab_index(&a));
    EXPECT(splits.can_open_link_beside(a.view().view_id()));
    splits.choose_new_pane();
    auto& bar = ElytraCommandBar::for_window(window);
    VERIFY(QTest::qWaitFor([&] { return bar.isVisible(); }));
    type_text(bar.field(), qstring_from_ak_string(server.url("127.0.0.1"sv, "/c"sv).serialize()));
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return splits.is_in_split(a); }));
    EXPECT_EQ(window.tab_count(), 3);
    EXPECT(title_becomes(*splits.panes_of(a)[1], "/c visible"));
    EXPECT(a.is_pinned());

    close_window_and_wait(window);
    remove_all_sidebar_items();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_with_pinned_tabs_follow_their_spaces)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv, "/d"sv });
    auto& splits = window.elytra_splits();
    auto& spaces = window.elytra_spaces();
    auto& favorite = *window.tab_at(0);
    auto& pinned = *window.tab_at(1);
    auto& today = *window.tab_at(2);
    auto& other = *window.tab_at(3);
    auto first_space = spaces.current_space_id();
    auto space_id = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Neutral));
    Application::the().sidebar_items_changed();
    window.elytra_sidebar().set_tab_favorite(favorite, true);
    window.pin_tab(pinned);
    auto item_id = *pinned.sidebar_item_id();

    // A Favorite is in its split only in the space of the other panes, and shows alone in another one.
    splits.split(favorite, pinned);
    splits.split(pinned, today);
    window.activate_tab(window.tab_index(&favorite));
    spaces.switch_to_space(space_id);
    EXPECT(QTest::qWaitFor([&] { return !splits.shows_split() && favorite.geometry() == favorite.parentWidget()->rect(); }));
    EXPECT_EQ(window.current_tab(), &favorite);
    EXPECT(favorite.isVisible() && !pinned.isVisible() && !today.isVisible());
    EXPECT(!splits.is_in_split(favorite));
    EXPECT(title_becomes(favorite, "/a visible"));
    EXPECT(title_becomes(today, "/c hidden"));
    spaces.switch_to_space(first_space);
    EXPECT(QTest::qWaitFor([&] { return splits.shows_split() && favorite.isVisible() && pinned.isVisible() && today.isVisible(); }));
    EXPECT_EQ(splits.panes_of(favorite), (Vector<Tab*> { &favorite, &pinned, &today }));
    EXPECT(title_becomes(today, "/c visible"));

    // As a Today pane moves to another space, the Favorite stays with it, and the pinned tab stays in its space.
    spaces.move_tab_to_space(today, space_id);
    EXPECT(QTest::qWaitFor([&] { return !splits.shows_split() && window.tab_index(&today) < 0; }));
    EXPECT_EQ(store.item(item_id)->space_id, first_space);
    EXPECT(window.tab_index(&pinned) >= 0 && !splits.is_in_split(pinned));
    spaces.switch_to_space(space_id);
    EXPECT(QTest::qWaitFor([&] { return splits.is_in_split(favorite); }));
    EXPECT_EQ(splits.panes_of(favorite), (Vector<Tab*> { &favorite, &today }));
    spaces.switch_to_space(first_space);

    // A split made with the Favorite in this space takes it out of the one it has in the other.
    EXPECT(QTest::qWaitFor([&] { return !splits.is_in_split(favorite); }));
    EXPECT(splits.split(favorite, other));
    EXPECT_EQ(splits.panes_of(favorite), (Vector<Tab*> { &favorite, &other }));
    EXPECT(!splits.is_in_split(today));

    // A pinned pane takes the Today panes along to another space.
    splits.split(pinned, other);
    spaces.move_tab_to_space(pinned, space_id);
    EXPECT_EQ(store.item(item_id)->space_id, space_id);
    EXPECT_EQ(spaces.space_of(other), space_id);
    spaces.switch_to_space(space_id);
    EXPECT(QTest::qWaitFor([&] { return splits.is_in_split(pinned); }));
    EXPECT_EQ(splits.panes_of(pinned), (Vector<Tab*> { &pinned, &other }));

    // A Favorite that is unpinned stays in the space the window shows, and in its split.
    splits.split(favorite, today);
    window.unpin_tab(favorite);
    QTest::qWait(20);
    EXPECT(window.tab_index(&favorite) >= 0);
    EXPECT_EQ(splits.panes_of(favorite), (Vector<Tab*> { &favorite, &today }));

    close_window_and_wait(window);
    MUST(store.remove_space(space_id));
    remove_all_sidebar_items();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_pinned_tab_is_in_a_split_of_one_window_only)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    auto& other_window = new_window_with_panes(server, { "/x"sv });
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    window.pin_tab(a);
    splits.split(a, b);
    VERIFY(other_window.tab_count() == 2);
    auto& tab_in_other_window = *other_window.tab_at(0);
    EXPECT_EQ(tab_in_other_window.sidebar_item_id(), a.sidebar_item_id());
    EXPECT(!tab_in_other_window.is_loaded());
    EXPECT(!other_window.elytra_splits().has_splits());
    EXPECT(!other_window.tab_widget().tab_bar()->elytra_sections().segment_rect_of_pinned_tab(0).has_value());

    // It is selected and split there on its own.
    EXPECT(other_window.elytra_splits().split(*other_window.tab_at(1), tab_in_other_window));
    EXPECT(title_becomes(tab_in_other_window, "/a visible"));
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT(a.isVisible() && b.isVisible());

    // Unpinned in one window, the item goes in both, and the loaded tabs stay in their splits.
    other_window.unpin_tab(tab_in_other_window);
    QTest::qWait(20);
    EXPECT(store.tabs_in_sidebar_order().is_empty());
    EXPECT(!a.is_pinned());
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT_EQ(other_window.elytra_splits().panes_of(tab_in_other_window).size(), 2u);

    close_window_and_wait(window);
    close_window_and_wait(other_window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_with_pinned_tabs_come_back_with_their_window)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& store = Application::sidebar_store();
    Vector<RestoredSessionTab> tabs;
    Optional<SessionWindowId> window_id;
    Vector<WebView::SidebarItemId> items;
    {
        auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv, "/d"sv, "/e"sv });
        Vector<Tab*> old_tabs;
        for (int i = 0; i < window.tab_count(); ++i)
            old_tabs.append(window.tab_at(i));
        window.elytra_sidebar().set_tab_favorite(*old_tabs[0], true);
        window.pin_tab(*old_tabs[1]);
        window.pin_tab(*old_tabs[2]);
        window.elytra_splits().split(*old_tabs[3], *old_tabs[1]);
        window.elytra_splits().split(*old_tabs[2], *old_tabs[0]);
        window.activate_tab(window.tab_index(old_tabs[4]));
        items = store.tabs_in_sidebar_order();
        for (int i = 0; i < window.tab_count(); ++i)
            tabs.append({ *window.tab_at(i)->session_tab_id(), window.tab_at(i)->url(), window.tab_at(i)->is_pinned() });
        window_id = window.session_window_id();
        close_window_and_wait(window);
    }

    auto* window = new BrowserWindow({}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, window_id);
    window->restore_tabs(tabs, 4);
    window->resize(1200, 800);
    window->show();
    auto& splits = window->elytra_splits();
    VERIFY(QTest::qWaitFor([&] { return splits.has_splits(); }));
    EXPECT_EQ(store.tabs_in_sidebar_order(), items);
    EXPECT_EQ(window->tab_count(), 5);
    auto& favorite = *window->tab_at(0);
    auto& b = *window->tab_at(1);
    auto& c = *window->tab_at(2);
    auto& d = *window->tab_at(3);
    EXPECT(!favorite.is_loaded() && !b.is_loaded() && !c.is_loaded() && !d.is_loaded());
    EXPECT_EQ(splits.panes_of(d), (Vector<Tab*> { &d, &b }));
    EXPECT_EQ(splits.panes_of(c), (Vector<Tab*> { &c, &favorite }));
    window->activate_tab(1);
    EXPECT(title_becomes(b, "/b visible"));
    EXPECT(title_becomes(d, "/d visible"));
    EXPECT(!favorite.is_loaded());
    EXPECT(b.is_pinned() && window->elytra_sidebar().tab_is_favorite(favorite));

    close_window_and_wait(*window);
    remove_all_sidebar_items();
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_of_a_private_window_are_not_stored)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv }, WebView::IsPrivate::Yes);
    auto& splits = window.elytra_splits();
    auto& sections = window.tab_widget().tab_bar()->elytra_sections();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    EXPECT(!sections.is_shown());
    splits.split(a, b);
    EXPECT(a.isVisible() && b.isVisible());
    EXPECT(!Application::sidebar_store().tab_split(*a.session_tab_id()).has_value());
    EXPECT(sections.is_shown());
    EXPECT_EQ(sections.rect_of_tab(0).top(), sections.rect_of_tab(1).top());
    EXPECT(sections.rect_of_tab(2).top() > sections.rect_of_tab(1).top());
    splits.separate(a);
    EXPECT(!sections.is_shown());
    EXPECT(sections.rect_of_tab(1).top() > sections.rect_of_tab(0).top());

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_splits_come_apart_in_another_layout_and_another_window)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv, "/c"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    auto& c = *window.tab_at(2);
    splits.split(a, b);
    splits.split(b, c);

    auto& other_window = window.detach_tab_to_new_window(window.tab_index(&c), { 100, 100 });
    EXPECT_EQ(other_window.current_tab(), &c);
    EXPECT(!other_window.elytra_splits().has_splits());
    EXPECT(QTest::qWaitFor([&] { return c.isVisible() && c.geometry() == c.parentWidget()->rect(); }));
    EXPECT_EQ(splits.panes_of(a), (Vector<Tab*> { &a, &b }));
    EXPECT(a.isVisible() && b.isVisible());
    EXPECT(title_becomes(c, "/c visible"));

    set_sidebar_layout(WebView::SidebarLayout::Classic);
    EXPECT(QTest::qWaitFor([&] { return !splits.has_splits(); }));
    auto* current = window.current_tab();
    EXPECT_EQ(current, &b);
    EXPECT(b.isVisible() && !a.isVisible());
    EXPECT_EQ(b.geometry(), b.parentWidget()->rect());
    EXPECT(!splits.split(a, b));
    EXPECT(title_becomes(a, "/a hidden"));
    EXPECT(title_becomes(b, "/b visible"));
    // NB: Qt's offscreen platform can hang if the window that a native view moved to goes away before the one it left.
    close_window_and_wait(window);
    close_window_and_wait(other_window);
}

TEST_CASE(elytra_page_in_a_pane_goes_full_screen_and_back)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/b"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& b = *window.tab_at(1);
    splits.split(a, b);

    window.fullscreen_mode().enter(&b);
    EXPECT(QTest::qWaitFor([&] { return b.geometry() == b.parentWidget()->rect(); }));
    EXPECT(!a.isVisible());
    window.fullscreen_mode().exit(FullscreenMode::ExitInitiatedBy::UI);
    EXPECT(QTest::qWaitFor([&] { return a.isVisible() && b.geometry().left() > a.geometry().right(); }));
    EXPECT_EQ(window.current_tab(), &b);
    EXPECT(title_becomes(a, "/a visible"));

    // With the sidebar hidden, the panes keep room around them.
    window.tab_widget().elytra_chrome().set_vertical_tabs_expanded(false);
    EXPECT(QTest::qWaitFor([&] { return a.x() == ElytraSplits::PANE_GAP && a.y() == ElytraSplits::PANE_GAP; }));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_peek_covers_only_the_pane_it_was_opened_from)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_panes_server();
    auto& window = new_window_with_panes(server, { "/a"sv, "/links"sv });
    auto& splits = window.elytra_splits();
    auto& a = *window.tab_at(0);
    auto& links = *window.tab_at(1);
    splits.split(a, links);

    auto& peek = shift_click_into_peek(window);
    auto* scrim = window.findChild<QWidget*>("LadybirdElytraPeekScrim");
    VERIFY(scrim);
    EXPECT_EQ(scrim->mapToGlobal(QPoint(0, 0)), links.mapToGlobal(QPoint(0, 0)));
    EXPECT_EQ(scrim->size(), links.size());
    EXPECT_EQ(window.front_tab(), &peek);

    // The other pane is free to use meanwhile, and the Peek is there again with its own pane.
    click_page(a);
    EXPECT_EQ(window.front_tab(), &a);
    EXPECT(title_becomes(a, "/a visible clicked"));
    splits.focus_neighboring_pane(1);
    EXPECT_EQ(window.front_tab(), &peek);
    EXPECT(scrim->isVisible());
    window.elytra_peek().request_close_shown();
    EXPECT(QTest::qWaitFor([&] { return window.front_tab() == &links; }));

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

static Vector<BrowserWindow*> mini_windows()
{
    Vector<BrowserWindow*> windows;
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = as_if<BrowserWindow>(widget); window && window->is_elytra_mini_window() && !window->is_window_close_approved())
            windows.append(window);
    }
    return windows;
}

static void wait_until_active(BrowserWindow& window)
{
    VERIFY(QTest::qWaitFor([&] {
        if (window.isActiveWindow() && Application::the().active_window_if_any() == &window)
            return true;
        window.activateWindow();
        return false;
    }));
}

static BrowserWindow& open_link_in_mini_window(URL::URL const& url, QString const& title)
{
    VERIFY(ElytraMiniWindow::open_external_link(url));
    auto& window = *Application::the().active_window_if_any();
    VERIFY(window.is_elytra_mini_window());
    wait_for_page(*window.current_tab(), title);
    wait_until_active(window);
    return window;
}

static void press_key_in_page(Tab& tab, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    tab.view().setFocus();
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QApplication::sendEvent(&tab.view(), &press);
}

static QPushButton& mini_window_button(BrowserWindow& window)
{
    auto* button = window.findChild<QPushButton*>("LadybirdElytraMiniWindowOpenButton");
    VERIFY(button);
    return *button;
}

TEST_CASE(elytra_link_from_another_app_opens_in_a_mini_window)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto& session = Application::session_store(WebView::IsPrivate::No);
    auto closed_units = session.recently_closed_units(100).size();

    auto url = server.url("127.0.0.1"sv, "/plain?mini"sv);
    auto& mini_window = open_link_in_mini_window(url, "Plain");
    auto& tab = *mini_window.current_tab();
    EXPECT_EQ(tab.url(), url);
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(mini_window.tab_count(), 1);

    // It has a header over the page, and neither a sidebar nor a tab strip nor a bookmarks bar.
    auto& toolbar = mini_window.toolbar();
    auto& button = mini_window_button(mini_window);
    EXPECT(toolbar.isVisible() && button.isVisible());
    EXPECT(toolbar.isAncestorOf(&button));
    EXPECT(tab.location_edit().isVisible());
    EXPECT_EQ(toolbar.mapTo(&mini_window, QPoint(0, 0)).y(), 0);
    EXPECT_EQ(tab.mapTo(&mini_window, QPoint(0, 0)).x(), 0);
    EXPECT_EQ(tab.width(), mini_window.width());
    EXPECT(tab.mapTo(&mini_window, QPoint(0, 0)).y() >= toolbar.height());
    EXPECT(!mini_window.tab_widget().tab_bar()->isVisible());
    EXPECT(!mini_window.bookmarks_bar().isVisible());
    EXPECT(!mini_window.elytra_sidebar().is_active());
    EXPECT(!mini_window.elytra_splits().is_available());
    EXPECT_EQ(button.text(), QString("Open in %1").arg(qstring_from_ak_string(Application::sidebar_store().space(window.elytra_spaces().current_space_id())->name)));

    // It stays centered on the screen, and the next one opens beside it.
    auto available_geometry = mini_window.screen()->availableGeometry();
    EXPECT((mini_window.geometry().center() - available_geometry.center()).manhattanLength() <= 2);
    auto& second_mini_window = open_link_in_mini_window(url, "Plain");
    EXPECT(&second_mini_window != &mini_window);
    EXPECT(second_mini_window.pos() != mini_window.pos());
    close_window_and_wait(second_mini_window);

    // It is in no session, but its visits are in the history.
    EXPECT(!mini_window.session_window_id().has_value());
    EXPECT(!tab.session_tab_id().has_value());
    EXPECT(QTest::qWaitFor([&] { return !Application::history_store().list_entries("mini"_string).is_empty(); }));

    // Nothing in it can be pinned, and its layout stays as it is in another one.
    mini_window.pin_tab(tab);
    EXPECT(!tab.is_pinned());
    EXPECT(Application::sidebar_store().is_empty());
    mini_window.toggle_sidebar();
    EXPECT(Application::settings().tab_settings().vertical_tabs_expanded);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    EXPECT(!mini_window.tab_widget().tab_bar()->isVisible());
    EXPECT_EQ(button.text(), "Open as Tab");
    set_sidebar_layout(WebView::SidebarLayout::Elytra);

    close_window_and_wait(mini_window);
    EXPECT_EQ(session.recently_closed_units(100).size(), closed_units);
    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_links_from_other_apps_open_as_tabs_when_turned_off)
{
    auto url = parse_url("https://example.invalid/"sv);
    EXPECT(!ElytraMiniWindow::open_external_link(url));

    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    EXPECT(!ElytraMiniWindow::open_external_link(parse_url("about:settings"sv)));
    auto& window = new_active_window({ URL::about_blank() });
    ElytraCommandBar::for_window(window).open(ElytraCommandBar::Purpose::NewTab);
    auto& bar = *ElytraCommandBar::existing_for_window(window);
    type_text(bar.field(), "> open links from other apps");
    VERIFY(!bar.results().is_empty());
    EXPECT_EQ(bar.results().first().command_id, "external-links-in-mini-window"sv);
    press_key(bar.field(), Qt::Key_Return);
    EXPECT(!Application::settings().tab_settings().elytra_mini_window.opens_external_links);
    EXPECT(!ElytraMiniWindow::open_external_link(url));
    EXPECT(mini_windows().is_empty());

    auto tab_settings = Application::settings().tab_settings();
    tab_settings.elytra_mini_window.opens_external_links = true;
    Application::settings().set_tab_settings(tab_settings);
    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_mini_window_moves_its_live_page_into_the_current_space)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    QPointer<BrowserWindow> mini_window = &open_link_in_mini_window(server.url("127.0.0.1"sv, "/plain"sv), "Plain");
    auto& tab = *mini_window->current_tab();
    click_page(tab, Qt::NoModifier, { 0.5, 0.25 });
    VERIFY(QTest::qWaitFor([&] { return tab.title() == "Clicked"; }));

    press_key_in_page(tab, Qt::Key_Return, Qt::ControlModifier);
    VERIFY(QTest::qWaitFor([&] { return !mini_window; }));
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(window.tab_at(1), &tab);
    EXPECT_EQ(window.current_tab(), &tab);
    EXPECT(!tab.is_pinned());
    EXPECT(tab.session_tab_id().has_value());
    EXPECT_EQ(window.elytra_spaces().space_of(tab), window.elytra_spaces().current_space_id());
    EXPECT_EQ(Application::the().active_window_if_any(), &window);

    // The page is still the one that was clicked, and it still works.
    EXPECT_EQ(tab.title(), "Clicked");
    EXPECT(QTest::qWaitFor([&] { return tab.view().isVisible() && tab.location_edit().isVisible(); }));
    click_page(tab, Qt::NoModifier, { 0.5, 0.75 });
    EXPECT(QTest::qWaitFor([&] { return tab.url() == server.url("127.0.0.1"sv, "/plain?next"sv); }));
    wait_for_page(tab, "Plain");

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_mini_window_moves_its_page_into_another_space)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    auto first_space = store.first_space_id();
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* first_tab = window.current_tab();
    QPointer<BrowserWindow> mini_window = &open_link_in_mini_window(server.url("127.0.0.1"sv, "/plain"sv), "Plain");
    auto* spaces_button = mini_window->findChild<QPushButton*>("LadybirdElytraMiniWindowSpacesButton");
    VERIFY(spaces_button);
    EXPECT(!spaces_button->isVisible());
    auto work = MUST(store.add_space("Work & Play"_string, {}, WebView::ColorTheme::Lagoon));
    Application::the().sidebar_items_changed();
    EXPECT(QTest::qWaitFor([&] { return spaces_button->isVisible(); }));

    // The button names the space that the window with tabs shows.
    window.elytra_spaces().switch_to_space(work);
    EXPECT_EQ(mini_window_button(*mini_window).text(), "Open in Work && Play");
    window.elytra_spaces().switch_to_space(first_space);

    // The menu beside it has the other spaces.
    auto* tab = mini_window->current_tab();
    QTimer::singleShot(0, spaces_button, [spaces_button] { spaces_button->click(); });
    QMenu* menu = nullptr;
    VERIFY(QTest::qWaitFor([&] {
        menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        return menu != nullptr;
    }));
    VERIFY(menu->actions().size() == 1);
    EXPECT_EQ(menu->actions().first()->text(), "Open in Work && Play");
    auto* action = menu->actions().first();
    menu->close();
    action->trigger();

    VERIFY(QTest::qWaitFor([&] { return !mini_window; }));
    EXPECT_EQ(window.elytra_spaces().current_space_id(), work);
    EXPECT_EQ(window.current_tab(), tab);
    EXPECT_EQ(window.elytra_spaces().space_of(*tab), work);
    EXPECT(window.elytra_spaces().tab_is_hidden(*first_tab));
    // NB: The space had a tab from when it was shown above.
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(tab->title(), "Plain");
    EXPECT(QTest::qWaitFor([&] { return tab->view().isVisible(); }));

    window.elytra_spaces().delete_space(work, ElytraSpaces::Confirm::No);
    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_mini_window_opens_a_window_for_its_page_if_there_is_none)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto& store = Application::sidebar_store();
    auto work = MUST(store.add_space("Work"_string, {}, WebView::ColorTheme::Lagoon));
    // NB: Windows of earlier tests may still be open.
    Vector<QPointer<BrowserWindow>> other_windows;
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* other_window = as_if<BrowserWindow>(widget))
            other_windows.append(other_window);
    }
    for (auto const& other_window : other_windows) {
        if (other_window)
            close_window_and_wait(*other_window);
    }
    auto server = page_of_links_server();
    QPointer<BrowserWindow> mini_window = &open_link_in_mini_window(server.url("127.0.0.1"sv, "/plain"sv), "Plain");
    VERIFY(!ElytraMiniWindow::window_with_tabs(mini_window));
    EXPECT(!Application::the().non_private_window_if_any());
    auto* tab = mini_window->current_tab();

    mini_window->elytra_mini_window()->open_in_space(work);
    auto* window = Application::the().active_window_if_any();
    VERIFY(window && window != mini_window);
    EXPECT(!window->is_elytra_mini_window());
    VERIFY(QTest::qWaitFor([&] { return !mini_window && window->isVisible() && window->elytra_sidebar().is_active(); }));
    QTest::qWait(50);
    EXPECT_EQ(window->tab_count(), 1);
    EXPECT_EQ(window->current_tab(), tab);
    EXPECT_EQ(window->elytra_spaces().current_space_id(), work);
    EXPECT_EQ(window->elytra_spaces().space_of(*tab), work);
    EXPECT(window->elytra_spaces().hidden_tabs().is_empty());
    EXPECT(tab->session_tab_id().has_value());

    window->elytra_spaces().delete_space(work, ElytraSpaces::Confirm::No);
    close_window_and_wait(*window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_tabs_from_a_mini_window_open_in_the_window_with_tabs)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto& mini_window = open_link_in_mini_window(server.url("127.0.0.1"sv, "/new-tab"sv), "Links");

    click_page(*mini_window.current_tab());
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 2; }));
    EXPECT_EQ(mini_window.tab_count(), 1);
    EXPECT_EQ(window.current_tab(), window.tab_at(1));
    wait_for_page(*window.current_tab(), "Plain");
    EXPECT(QTest::qWaitFor([&] { return window.isActiveWindow(); }));

    // A tab in the background leaves the mini window in front.
    wait_until_active(mini_window);
    click_page(*mini_window.current_tab(), Qt::ControlModifier);
    VERIFY(QTest::qWaitFor([&] { return window.tab_count() == 3; }));
    EXPECT_EQ(window.current_tab(), window.tab_at(1));
    EXPECT_EQ(Application::the().active_window_if_any(), &mini_window);

    // Ctrl/Cmd+T opens the Command Bar there.
    auto* action = action_with_shortcut(mini_window, QKeySequence(Qt::CTRL | Qt::Key_T));
    VERIFY(action);
    action->trigger();
    VERIFY(QTest::qWaitFor([&] {
        auto* bar = ElytraCommandBar::existing_for_window(window);
        return bar && bar->isVisible();
    }));
    EXPECT(!ElytraCommandBar::existing_for_window(mini_window));
    EXPECT_EQ(ElytraCommandBar::existing_for_window(window)->purpose(), ElytraCommandBar::Purpose::NewTab);
    ElytraCommandBar::existing_for_window(window)->close();

    // No tab moves into a mini window.
    window.move_tab_to_window(0, mini_window, 0);
    EXPECT_EQ(window.tab_count(), 3);
    EXPECT_EQ(mini_window.tab_count(), 1);

    // Without a window with tabs, one opens.
    close_window_and_wait(window);
    wait_until_active(mini_window);
    auto& tab = mini_window.new_tab_from_url(URL::about_blank(), Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    auto* new_window = as_if<BrowserWindow>(tab.window());
    VERIFY(new_window && new_window != &mini_window);
    EXPECT_EQ(Application::the().active_window_if_any(), &mini_window);
    EXPECT(new_window->isVisible());

    close_window_and_wait(mini_window);
    close_window_and_wait(*new_window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_mini_window_closes_with_escape_and_the_close_shortcut)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto url = server.url("127.0.0.1"sv, "/plain"sv);
    QPointer<BrowserWindow> mini_window = &open_link_in_mini_window(url, "Plain");
    auto& tab = *mini_window->current_tab();

    // The find bar comes first.
    Application::the().find_in_page_action()->trigger();
    auto* find_bar = tab.findChild<FindInPageWidget*>();
    VERIFY(find_bar && find_bar->isVisible());
    press_key_in_page(tab, Qt::Key_Escape);
    EXPECT(QTest::qWaitFor([&] { return !find_bar->isVisible(); }));
    QTest::qWait(50);
    VERIFY(mini_window);

    // In full screen, the page has the window for itself.
    mini_window->fullscreen_mode().enter(&tab);
    EXPECT(QTest::qWaitFor([&] { return !mini_window->toolbar().isVisible(); }));
    mini_window->fullscreen_mode().exit(FullscreenMode::ExitInitiatedBy::UI);
    EXPECT(QTest::qWaitFor([&] { return mini_window->toolbar().isVisible(); }));
    EXPECT(!mini_window->tab_widget().tab_bar()->isVisible());

    mini_window->resize(700, 500);
    press_key_in_page(tab, Qt::Key_Escape);
    VERIFY(QTest::qWaitFor([&] { return !mini_window; }));

    // The next one has the size that the last one had. The windows with tabs keep theirs.
    mini_window = &open_link_in_mini_window(url, "Plain");
    EXPECT_EQ(mini_window->size(), QSize(700, 500));
    EXPECT(Application::settings().window_settings().size.width() != 700);
    auto* close_action = action_with_shortcut(*mini_window, QKeySequence(Qt::CTRL | Qt::Key_W));
    VERIFY(close_action);
    close_action->trigger();
    VERIFY(QTest::qWaitFor([&] { return !mini_window; }));
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}

TEST_CASE(elytra_new_mini_window_starts_with_the_command_bar)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto* action = action_with_shortcut(window, QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_N));
    VERIFY(action);
    action->trigger();
    auto* mini_window = Application::the().active_window_if_any();
    VERIFY(mini_window && mini_window->is_elytra_mini_window());
    VERIFY(QTest::qWaitFor([&] {
        mini_window->activateWindow();
        auto* bar = ElytraCommandBar::existing_for_window(*mini_window);
        return bar && bar->isVisible();
    }));
    auto& bar = *ElytraCommandBar::existing_for_window(*mini_window);
    EXPECT_EQ(bar.purpose(), ElytraCommandBar::Purpose::EditLocation);
    EXPECT(bar.field().text().isEmpty());

    // What is typed loads in the mini window.
    auto url = server.url("127.0.0.1"sv, "/plain"sv);
    type_text(bar.field(), qstring_from_ak_string(url.serialize()));
    press_key(bar.field(), Qt::Key_Return);
    wait_for_page(*mini_window->current_tab(), "Plain");
    EXPECT_EQ(window.tab_count(), 1);

    // Ctrl/Cmd+L edits its address, with commands of its own.
    wait_until_active(*mini_window);
    auto* location_action = action_with_shortcut(*mini_window, QKeySequence(Qt::CTRL | Qt::Key_L));
    VERIFY(location_action);
    location_action->trigger();
    VERIFY(bar.isVisible());
    EXPECT_EQ(bar.field().text(), qstring_from_ak_string(url.serialize()));
    bar.field().clear();
    type_text(bar.field(), "> pin tab");
    EXPECT(!any_of(bar.results(), [](auto const& result) { return result.command_id == "pin-tab"sv; }));
    bar.field().clear();
    type_text(bar.field(), "> open in");
    VERIFY(!bar.results().is_empty());
    auto space_id = window.elytra_spaces().current_space_id();
    EXPECT_EQ(bar.results().first().command_id, MUST(String::formatted("open-in-space:{}", space_id)));
    press_key(bar.field(), Qt::Key_Return);
    VERIFY(QTest::qWaitFor([&] { return mini_windows().is_empty(); }));
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(window.current_tab()->url(), url);

    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
    for (auto* top_level_widget : QApplication::topLevelWidgets()) {
        if (auto* other_window = as_if<BrowserWindow>(top_level_widget))
            EXPECT(!action_with_shortcut(*other_window, QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_N)));
    }
}

TEST_CASE(elytra_mini_window_of_a_private_window_is_private)
{
    set_sidebar_layout(WebView::SidebarLayout::Elytra);
    auto server = page_of_links_server();
    auto& window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv));
    auto& private_window = new_window_with_page(server.url("127.0.0.1"sv, "/same-site"sv), WebView::IsPrivate::Yes);

    // A link from another app is never private.
    auto& mini_window = open_link_in_mini_window(server.url("127.0.0.1"sv, "/plain"sv), "Plain");
    EXPECT_EQ(mini_window.is_private(), WebView::IsPrivate::No);
    EXPECT_EQ(ElytraMiniWindow::window_with_tabs(&mini_window), &window);
    close_window_and_wait(mini_window);

    wait_until_active(private_window);
    QPointer<BrowserWindow> private_mini_window = &ElytraMiniWindow::open(server.url("127.0.0.1"sv, "/plain?private-mini"sv), private_window.is_private());
    auto* tab = private_mini_window->current_tab();
    wait_for_page(*tab, "Plain");
    EXPECT_EQ(mini_window_button(*private_mini_window).text(), "Open as Tab");
    private_mini_window->elytra_mini_window()->open_in_space();
    VERIFY(QTest::qWaitFor([&] { return !private_mini_window; }));
    EXPECT_EQ(private_window.current_tab(), tab);
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT(Application::history_store().list_entries("private-mini"_string).is_empty());

    close_window_and_wait(private_window);
    close_window_and_wait(window);
    set_sidebar_layout(WebView::SidebarLayout::Classic);
}
