/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/TemporaryChange.h>
#include <LibDatabase/Database.h>
#include <LibURL/Site.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraCommandBar.h>
#include <UI/Qt/Elytra/ElytraPeek.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QInputDialog>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

ElytraSidebar::ElytraSidebar(BrowserWindow& window)
    : QObject(&window)
    , m_window(window)
{
    auto& sections = window.m_tabs_container->tab_bar()->elytra_sections();
    sections.on_tab_dropped = [this](Tab& tab, SidebarDropTarget target) {
        drop_tab_in_sidebar(tab, target);
    };
    sections.on_folder_toggled = [this](WebView::SidebarItemId folder_id) {
        toggle_sidebar_folder(folder_id);
    };
    sections.on_folder_context_menu = [this](WebView::SidebarItemId folder_id, QPoint global_position) {
        show_sidebar_folder_context_menu(folder_id, global_position);
    };
    sections.on_divider_context_menu = [this](QPoint global_position) {
        show_sidebar_divider_context_menu(global_position);
    };
    sections.on_clear_today_tabs = [this] {
        clear_today_tabs();
    };
    sections.on_back_to_pinned_url = [this](Tab& tab) {
        go_back_to_pinned_url(tab);
    };
    sections.tab_is_away_from_pinned_site = [this](Tab const& tab) {
        return tab_is_away_from_pinned_site(tab);
    };
    sections.on_close_tab = [this](Tab& tab) {
        if (auto index = m_window.tab_index(&tab); index >= 0)
            m_window.request_to_close_tab(index);
    };
    // NB: The window gets its tabs after it's made, and then shows the sidebar's items among them.
    QTimer::singleShot(0, this, [this] {
        update_elytra_new_tab_button(m_window);
        sync_with_sidebar_store();
    });
}

bool ElytraSidebar::shows_sidebar_items() const
{
    // NB: A private window keeps nothing for later, and a popup has no sidebar of its own.
    return m_window.m_is_private == WebView::IsPrivate::No && m_window.m_is_popup_window == BrowserWindow::IsPopupWindow::No;
}

bool ElytraSidebar::is_active() const
{
    return shows_sidebar_items() && m_window.m_tabs_container->elytra_chrome().is_elytra_layout();
}

Optional<WebView::SidebarItem const&> ElytraSidebar::sidebar_item_of(Tab const& tab) const
{
    if (!shows_sidebar_items() || !tab.sidebar_item_id().has_value())
        return {};
    return Application::sidebar_store().item(*tab.sidebar_item_id());
}

bool ElytraSidebar::tab_is_pinned_item(Tab const& tab) const
{
    return is_active() && sidebar_item_of(tab).has_value();
}

bool ElytraSidebar::tab_is_favorite(Tab const& tab) const
{
    if (!is_active())
        return false;
    auto item = sidebar_item_of(tab);
    return item.has_value() && item->is_favorite();
}

bool ElytraSidebar::tab_is_away_from_pinned_url(Tab const& tab) const
{
    auto item = sidebar_item_of(tab);
    if (!item.has_value() || !item->home_url.has_value())
        return false;
    return !tab.url().equals(*item->home_url, URL::ExcludeFragment::Yes);
}

// A pinned tab is away from its site once it shows a page of another site than the one it was pinned at. A page without
// a site of its own, such as about:blank, is away from anything but itself.
bool ElytraSidebar::tab_is_away_from_pinned_site(Tab const& tab) const
{
    auto item = sidebar_item_of(tab);
    if (!item.has_value() || !item->home_url.has_value())
        return false;
    auto origin = tab.url().origin();
    auto home_origin = item->home_url->origin();
    if (origin.is_opaque() || home_origin.is_opaque())
        return tab_is_away_from_pinned_url(tab);
    return !(URL::Site::obtain(origin) == URL::Site::obtain(home_origin));
}

static Optional<ByteBuffer> favicon_png_of(QIcon const& icon)
{
    if (icon.isNull())
        return {};
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!icon.pixmap(QSize(2 * TAB_ICON_SIZE, 2 * TAB_ICON_SIZE)).save(&buffer, "PNG"))
        return {};
    auto png = ByteBuffer::copy(bytes.constData(), static_cast<size_t>(bytes.size()));
    if (png.is_error())
        return {};
    return png.release_value();
}

// The store remembers the item for the tab's session key, as written at once as a pin is, so that launch restore brings
// the tab back showing it.
void ElytraSidebar::bind_tab_to_sidebar_item(Tab& tab, Optional<WebView::SidebarItemId> item_id)
{
    if (tab.sidebar_item_id() == item_id)
        return;
    tab.set_sidebar_item_id(item_id);
    if (auto session_tab_id = tab.session_tab_id(); session_tab_id.has_value())
        Application::sidebar_store().set_tab_item(*session_tab_id, item_id);
}

bool ElytraSidebar::restored_tab_has_item(RestoredSessionTab const& restored) const
{
    return shows_sidebar_items() && Application::sidebar_store().tab_item(restored.tab_id).has_value();
}

void ElytraSidebar::restore_item_of_tab(Tab& tab, RestoredSessionTab const& restored)
{
    if (!shows_sidebar_items())
        return;
    tab.set_sidebar_item_id(Application::sidebar_store().tab_item(restored.tab_id));
}

// Pinning creates the tab's item, or moves the item it has. The other windows then show the change too.
void ElytraSidebar::pin_tab_in_sidebar(Tab& tab, WebView::SidebarLocation location, Optional<size_t> index)
{
    auto& store = Application::sidebar_store();
    if (auto item = sidebar_item_of(tab); item.has_value()) {
        auto siblings = store.children_of(location);
        auto destination = min(index.value_or(siblings.size()), siblings.size());
        if (auto result = store.move_item(item->id, location, destination); result.is_error()) {
            dbgln("Unable to move the pinned tab: {}", result.error());
            return;
        }
    } else {
        auto item_id = store.add_tab(location, index, ak_string_from_qstring(tab.title()), tab.url(), favicon_png_of(tab.favicon()));
        if (item_id.is_error()) {
            dbgln("Unable to pin the tab: {}", item_id.error());
            return;
        }
        bind_tab_to_sidebar_item(tab, item_id.value());
    }

    if (!tab.is_pinned())
        m_window.pin_tab(tab);
    Application::the().sidebar_items_changed();
}

bool ElytraSidebar::pin_tab_as_item(Tab& tab)
{
    // NB: Nothing in a mini window is pinned, so this leaves the tab as it is.
    if (m_window.is_elytra_mini_window())
        return true;
    if (!is_active() || m_is_syncing_with_sidebar_store || tab.sidebar_item_id().has_value())
        return false;
    pin_tab_in_sidebar(tab, m_window.elytra_spaces().pinned_location(), {});
    return true;
}

ElytraSidebar::ItemRemoval::~ItemRemoval()
{
    if (m_removed)
        Application::the().sidebar_items_changed();
}

ElytraSidebar::ItemRemoval ElytraSidebar::will_unpin_tab(Tab& tab)
{
    if (m_is_syncing_with_sidebar_store || !sidebar_item_of(tab).has_value())
        return ItemRemoval { false };
    // NB: A Favorite belongs to no space, so it may have been opened in another one than the window shows.
    m_window.elytra_spaces().take_into_shown_space(tab);
    auto removed_item = *tab.sidebar_item_id();
    bind_tab_to_sidebar_item(tab, {});
    Application::sidebar_store().remove_item(removed_item);
    return ItemRemoval { true };
}

bool ElytraSidebar::close_tab_unloads_it(int index, SessionStore::KeepForReopening keep_for_reopening)
{
    auto* tab = m_window.m_tabs_container->tab(index);
    if (!tab || keep_for_reopening != SessionStore::KeepForReopening::Yes || !tab_is_pinned_item(*tab))
        return false;
    unload_pinned_tab(*tab);
    return true;
}

bool ElytraSidebar::tab_has_close_button(Tab const& tab) const
{
    if (!tab.is_pinned())
        return true;
    return tab.is_loaded() && tab_is_pinned_item(tab) && !tab_is_favorite(tab);
}

Tab& ElytraSidebar::create_tab_for_sidebar_item(WebView::SidebarItem const& item, int index)
{
    auto const& home_url = *item.home_url;
    auto favicon = item.icon.has_value() ? favicon_from_png(item.icon->bytes(), TAB_ICON_SIZE) : m_window.favicon_for_unloaded_tab(home_url, m_window.history_entry_for_url(home_url));
    DeferredTab deferred_tab {
        .session_tab_id = {},
        .url = home_url,
        .title = item.title.is_empty() ? qstring_from_ak_string(home_url.serialize()) : qstring_from_ak_string(item.title),
        .favicon = AK::move(favicon),
        .history = {},
        .discarded_tab_state_id = {},
        .first_load = home_url,
    };
    auto* tab = new Tab(&m_window, AK::move(deferred_tab));
    tab->set_pinned(true);
    m_window.m_tabs_container->insert_tab(index, tab, tab->title());
    m_window.initialize_tab(tab);
    bind_tab_to_sidebar_item(*tab, item.id);
    m_window.pinned_state_changed(*tab);
    m_window.tab_title_changed(m_window.m_tabs_container->index_of(tab), tab->title());
    m_window.tab_favicon_changed(m_window.m_tabs_container->index_of(tab), tab->favicon());
    return *tab;
}

// Closing a pinned item keeps its row: its tab is unloaded, and loads the URL it was pinned at once it is selected again.
void ElytraSidebar::unload_pinned_tab(Tab& tab)
{
    auto item = sidebar_item_of(tab);
    if (!item.has_value() || m_window.tab_index(&tab) < 0)
        return;

    // The split it is a pane of goes on without it, and gives another pane the focus.
    m_window.elytra_splits().will_let_go_of(tab);
    auto index = m_window.tab_index(&tab);
    if (&tab == m_window.m_current_tab) {
        // The nearest loaded tab takes over, or else the nearest tab, or else a new one.
        Optional<int> nearest_loaded;
        Optional<int> nearest;
        for (int distance = 1; distance < m_window.tab_count() && !nearest_loaded.has_value(); ++distance) {
            for (auto candidate : { index + distance, index - distance }) {
                if (candidate < 0 || candidate >= m_window.tab_count())
                    continue;
                if (!nearest.has_value())
                    nearest = candidate;
                if (!nearest_loaded.has_value() && m_window.tab_at(candidate)->is_loaded())
                    nearest_loaded = candidate;
            }
        }
        if (auto other = nearest_loaded.has_value() ? nearest_loaded : nearest; other.has_value())
            m_window.activate_tab(*other);
        else
            m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        index = m_window.tab_index(&tab);
    }

    if (!tab.is_loaded())
        return;

    auto const& home_url = *item->home_url;
    DeferredTab deferred_tab {
        .session_tab_id = tab.session_tab_id(),
        .url = home_url,
        .title = item->title.is_empty() ? qstring_from_ak_string(home_url.serialize()) : qstring_from_ak_string(item->title),
        .favicon = item->icon.has_value() ? favicon_from_png(item->icon->bytes(), TAB_ICON_SIZE) : tab.favicon(),
        .history = {},
        .discarded_tab_state_id = {},
        .first_load = home_url,
    };
    auto* unloaded_tab = new Tab(&m_window, AK::move(deferred_tab));
    unloaded_tab->set_pinned(true);
    unloaded_tab->set_sidebar_item_id(item->id);
    for (auto& background_tab : m_window.m_background_tabs_from_current_tab) {
        if (background_tab == &tab)
            background_tab = unloaded_tab;
    }
    auto& tabs_container = *m_window.m_tabs_container;
    for (int i = 0; i < tabs_container.count(); ++i) {
        if (auto* other_tab = tabs_container.tab(i))
            other_tab->did_replace_tab(tab, *unloaded_tab);
    }

    // The session keeps the pinned URL for the tab, without the history it had, so it comes back as its row shows it.
    if (auto session_tab_id = tab.session_tab_id(); session_tab_id.has_value())
        m_window.session().update_tab_state({ .tab_id = *session_tab_id, .history = {}, .url = home_url });
    // NB: The view may still report its history until it's deleted.
    tab.clear_session_tab_id();

    m_window.uninitialize_tab(&tab);
    {
        auto batch = m_window.batch_reports_to_hub();
        tabs_container.replace_tab(index, unloaded_tab);
        m_window.report_window_to_hub();
    }
    m_window.initialize_tab(unloaded_tab);
    m_window.tab_title_changed(index, unloaded_tab->title());
    m_window.tab_favicon_changed(index, unloaded_tab->favicon());
    tabs_container.tab_bar()->elytra_sections().items_changed();
    tab.deleteLater();
}

void ElytraSidebar::sync_with_sidebar_store()
{
    auto& tabs_container = *m_window.m_tabs_container;
    // NB: A window without tabs is still being built. It syncs once it has them.
    if (!shows_sidebar_items() || m_is_syncing_with_sidebar_store || tabs_container.count() == 0)
        return;
    // The strip holds the shown space's tabs.
    m_window.elytra_spaces().will_sync_with_sidebar_store();

    auto& store = Application::sidebar_store();
    auto is_elytra = is_active();
    tabs_container.tab_bar()->elytra_sections().set_store(is_elytra ? &store : nullptr);
    if (!is_elytra) {
        for (int i = 0; i < tabs_container.count(); ++i)
            m_window.update_tab_close_button(*tabs_container.tab(i));
        return;
    }

    TemporaryChange syncing { m_is_syncing_with_sidebar_store, true };

    // A tab whose item is gone, as it was unpinned in another window, stays only if it has loaded, among Today's tabs.
    for (int i = tabs_container.count() - 1; i >= 0; --i) {
        auto* tab = tabs_container.tab(i);
        if (!tab->sidebar_item_id().has_value() || store.contains(*tab->sidebar_item_id()))
            continue;
        bind_tab_to_sidebar_item(*tab, {});
        if (!tab->is_loaded() && tab != m_window.m_current_tab && tabs_container.count() > 1)
            m_window.close_tab_without_keeping_it(i);
        else if (tab->is_pinned())
            m_window.unpin_tab(*tab);
    }

    // Each item shows in one tab. A tab of an item that another tab already shows, or one that isn't pinned, as after it
    // was unpinned in another layout, lets go of it.
    HashMap<WebView::SidebarItemId, Tab*> tab_of_item;
    for (int i = 0; i < tabs_container.count(); ++i) {
        auto* tab = tabs_container.tab(i);
        auto item_id = tab->sidebar_item_id();
        if (!item_id.has_value())
            continue;
        if (!tab->is_pinned() || tab_of_item.contains(*item_id)) {
            bind_tab_to_sidebar_item(*tab, {});
            if (tab->is_pinned())
                m_window.unpin_tab(*tab);
            continue;
        }
        tab_of_item.set(*item_id, tab);
    }

    // A pinned tab from before the Elytra layout becomes a Favorite, as it was a tile at the top of the sidebar. If one
    // of the items is pinned at its URL and has no tab here yet, the tab shows that one instead.
    for (int i = 0; i < tabs_container.count(); ++i) {
        auto* tab = tabs_container.tab(i);
        if (!tab->is_pinned() || tab->sidebar_item_id().has_value())
            continue;
        if (auto existing = store.find_tab_with_home_url(tab->url()); existing.has_value() && !tab_of_item.contains(*existing)) {
            bind_tab_to_sidebar_item(*tab, *existing);
            tab_of_item.set(*existing, tab);
            continue;
        }
        auto item_id = store.add_tab(WebView::SidebarLocation::favorites(), {}, ak_string_from_qstring(tab->title()), tab->url(), favicon_png_of(tab->favicon()));
        if (item_id.is_error())
            continue;
        bind_tab_to_sidebar_item(*tab, item_id.value());
        tab_of_item.set(item_id.value(), tab);
    }

    // Every item has a tab, unloaded until it's selected, and the pinned tabs are in the order the sidebar shows them.
    auto order = store.tabs_in_sidebar_order(m_window.elytra_spaces().current_space_id());
    for (auto item_id : order) {
        if (tab_of_item.contains(item_id))
            continue;
        auto const& item = *store.item(item_id);
        if (!item.home_url.has_value())
            continue;
        tab_of_item.set(item_id, &create_tab_for_sidebar_item(item, m_window.pinned_tab_count()));
    }

    int place = 0;
    for (auto item_id : order) {
        auto tab = tab_of_item.get(item_id);
        if (!tab.has_value())
            continue;
        if (auto index = m_window.tab_index(*tab); index >= 0 && index != place)
            tabs_container.tab_bar()->moveTab(index, place);
        ++place;
    }

    for (int i = 0; i < tabs_container.count(); ++i)
        m_window.update_tab_close_button(*tabs_container.tab(i));
    tabs_container.tab_bar()->elytra_sections().items_changed();
    tabs_container.update_tab_layout();
    m_window.elytra_peek().update_link_policies();
    m_window.elytra_splits().restore_from_sidebar_store();
}

void ElytraSidebar::set_tab_favorite(Tab& tab, bool favorite)
{
    if (!is_active())
        return;
    pin_tab_in_sidebar(tab, favorite ? WebView::SidebarLocation::favorites() : m_window.elytra_spaces().pinned_location(), {});
}

void ElytraSidebar::populate_move_to_folder_menu(Tab& tab, QMenu& menu)
{
    menu.clear();
    auto& store = Application::sidebar_store();
    auto& spaces = m_window.elytra_spaces();
    auto item = sidebar_item_of(tab);
    QPointer<Tab> target_tab = &tab;

    auto add_choice = [&](QString const& text, WebView::SidebarLocation location) {
        auto* action = menu.addAction(text);
        action->setEnabled(!item.has_value() || item->location() != location);
        QObject::connect(action, &QAction::triggered, this, [this, target_tab, location] {
            if (target_tab)
                pin_tab_in_sidebar(*target_tab, location, {});
        });
    };

    add_choice("&Pinned Tabs", spaces.pinned_location());
    for (auto const& row : store.rows(spaces.pinned_location())) {
        auto const& folder = *store.item(row.id);
        if (!folder.is_folder())
            continue;
        auto indent = QString(static_cast<qsizetype>(row.depth + 1) * 4, QLatin1Char(' '));
        add_choice(indent + qstring_from_ak_string(folder.title), spaces.pinned_location(folder.id));
    }
    menu.addSeparator();
    auto* new_folder = menu.addAction("&New Folder…");
    QObject::connect(new_folder, &QAction::triggered, this, [this, target_tab] {
        if (target_tab)
            create_sidebar_folder({}, target_tab);
    });
}

void ElytraSidebar::go_back_to_pinned_url(Tab& tab)
{
    auto item = sidebar_item_of(tab);
    if (!item.has_value() || !item->home_url.has_value())
        return;
    auto home_url = *item->home_url;
    m_window.activate_tab(m_window.tab_index(&tab));
    if (tab.is_loaded())
        tab.navigate(home_url);
}

void ElytraSidebar::set_pinned_url_to_current_page(Tab& tab)
{
    auto item = sidebar_item_of(tab);
    if (!item.has_value() || !tab.is_loaded())
        return;
    auto& store = Application::sidebar_store();
    auto item_id = item->id;
    store.set_home_url(item_id, tab.url());
    store.set_title(item_id, ak_string_from_qstring(tab.title()));
    store.set_icon(item_id, favicon_png_of(tab.favicon()));
    m_window.m_tabs_container->tab_bar()->elytra_sections().items_changed();
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = as_if<BrowserWindow>(widget))
            window->elytra_peek().update_link_policies();
    }
}

// The tab lands where it was dropped: among the Favorites or the pinned items, which pins it, or among Today's tabs,
// which unpins it.
void ElytraSidebar::drop_tab_in_sidebar(Tab& tab, SidebarDropTarget target)
{
    if (!is_active() || m_window.tab_index(&tab) < 0)
        return;

    if (target.section == SidebarDropTarget::Section::Today) {
        auto was_pinned = tab.is_pinned();
        auto old_today_index = m_window.tab_index(&tab) - m_window.pinned_tab_count();
        if (was_pinned)
            m_window.unpin_tab(tab);
        auto today_index = static_cast<int>(target.index);
        // NB: The index counts a tab that stays among Today's tabs in its old place.
        if (!was_pinned && today_index > old_today_index)
            --today_index;
        m_window.move_tab(m_window.tab_index(&tab), m_window.pinned_tab_count() + today_index);
        return;
    }

    auto location = target.section == SidebarDropTarget::Section::Favorites
        ? WebView::SidebarLocation::favorites()
        : m_window.elytra_spaces().pinned_location(target.parent_folder_id);
    auto index = target.index;
    // NB: The store counts the item's place among the others, without it.
    if (auto item = sidebar_item_of(tab); item.has_value() && item->location() == location) {
        auto siblings = Application::sidebar_store().children_of(location);
        if (auto current = siblings.find_first_index(item->id); current.has_value() && *current < index)
            --index;
    }
    pin_tab_in_sidebar(tab, location, index);
}

void ElytraSidebar::clear_today_tabs()
{
    // NB: Separating a split leaves its focused pane as the current tab.
    m_window.elytra_splits().separate_splits_of_only_pinned_tabs();
    auto pinned_count = m_window.pinned_tab_count();
    if (pinned_count == m_window.m_tabs_container->count())
        return;

    // The current tab goes over to a pinned tab first, a loaded one if there is one, or to a new tab that stays.
    QPointer<Tab> kept_tab;
    auto* current_tab = m_window.m_current_tab;
    if (current_tab && !current_tab->is_pinned()) {
        // NB: The pane beside it, if it is pinned, shows already.
        Optional<int> pinned_tab;
        for (auto* pane : m_window.elytra_splits().panes_of(*current_tab)) {
            if (pane->is_pinned() && !pinned_tab.has_value())
                pinned_tab = m_window.tab_index(pane);
        }
        auto is_beside_pinned_pane = pinned_tab.has_value();
        for (int i = 0; i < pinned_count && !is_beside_pinned_pane; ++i) {
            if (!pinned_tab.has_value() || m_window.tab_at(i)->is_loaded())
                pinned_tab = i;
            if (m_window.tab_at(i)->is_loaded())
                break;
        }
        if (pinned_tab.has_value())
            m_window.activate_tab(*pinned_tab);
        else
            kept_tab = &m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    }

    Vector<QPointer<Tab>> tabs_to_close;
    for (int i = m_window.pinned_tab_count(); i < m_window.m_tabs_container->count(); ++i) {
        if (auto* tab = m_window.tab_at(i); tab != kept_tab)
            tabs_to_close.append(tab);
    }
    for (auto& tab : tabs_to_close) {
        if (tab)
            m_window.request_to_close_tab(m_window.tab_index(tab));
    }
}

void ElytraSidebar::create_sidebar_folder(Optional<WebView::SidebarItemId> parent_folder_id, Tab* tab_to_move)
{
    QPointer<Tab> target_tab = tab_to_move;
    bool accepted = false;
    auto name = QInputDialog::getText(&m_window, "New Folder", "Name:", QLineEdit::Normal, "New Folder", &accepted).trimmed();
    if (!accepted)
        return;
    if (name.isEmpty())
        name = "New Folder";

    auto& store = Application::sidebar_store();
    auto& spaces = m_window.elytra_spaces();
    auto folder_id = store.add_folder(spaces.pinned_location(parent_folder_id), {}, ak_string_from_qstring(name));
    if (folder_id.is_error()) {
        dbgln("Unable to create the folder: {}", folder_id.error());
        return;
    }
    if (target_tab)
        pin_tab_in_sidebar(*target_tab, spaces.pinned_location(folder_id.value()), {});
    else
        Application::the().sidebar_items_changed();
}

void ElytraSidebar::rename_sidebar_folder(WebView::SidebarItemId folder_id)
{
    auto& store = Application::sidebar_store();
    auto folder = store.item(folder_id);
    if (!folder.has_value())
        return;
    bool accepted = false;
    auto name = QInputDialog::getText(&m_window, "Rename Folder", "Name:", QLineEdit::Normal, qstring_from_ak_string(folder->title), &accepted).trimmed();
    if (!accepted || name.isEmpty())
        return;
    store.set_title(folder_id, ak_string_from_qstring(name));
    Application::the().sidebar_items_changed();
}

// The folder goes with everything in it. Its tabs that have loaded stay, among Today's tabs.
void ElytraSidebar::delete_sidebar_folder(WebView::SidebarItemId folder_id)
{
    Application::sidebar_store().remove_item(folder_id);
    Application::the().sidebar_items_changed();
}

void ElytraSidebar::toggle_sidebar_folder(WebView::SidebarItemId folder_id)
{
    auto& store = Application::sidebar_store();
    auto folder = store.item(folder_id);
    if (!folder.has_value())
        return;
    store.set_collapsed(folder_id, !folder->collapsed);
    Application::the().sidebar_items_changed();
}

// NB: The sidebar's menus share one menu, which a native menu may still be showing as the next one is built.
QMenu* ElytraSidebar::reset_sidebar_menu()
{
    if (!m_sidebar_menu)
        m_sidebar_menu = new QMenu(&m_window);
    m_sidebar_menu->clear();
    return m_sidebar_menu;
}

void ElytraSidebar::show_sidebar_folder_context_menu(WebView::SidebarItemId folder_id, QPoint global_position)
{
    auto* menu = reset_sidebar_menu();
    QObject::connect(menu->addAction("&Rename Folder…"), &QAction::triggered, this, [this, folder_id] {
        rename_sidebar_folder(folder_id);
    });
    QObject::connect(menu->addAction("&New Folder Inside…"), &QAction::triggered, this, [this, folder_id] {
        create_sidebar_folder(folder_id, nullptr);
    });
    menu->addSeparator();
    QObject::connect(menu->addAction("&Delete Folder"), &QAction::triggered, this, [this, folder_id] {
        delete_sidebar_folder(folder_id);
    });
    execute_context_menu(*menu, global_position);
}

void ElytraSidebar::show_sidebar_divider_context_menu(QPoint global_position)
{
    auto* menu = reset_sidebar_menu();
    QObject::connect(menu->addAction("&New Folder…"), &QAction::triggered, this, [this] {
        create_sidebar_folder({}, nullptr);
    });
    auto* clear_action = menu->addAction("&Clear Today’s Tabs");
    clear_action->setEnabled(m_window.pinned_tab_count() < m_window.m_tabs_container->count() || m_window.elytra_splits().has_split_of_only_pinned_tabs());
    QObject::connect(clear_action, &QAction::triggered, this, [this] {
        clear_today_tabs();
    });
    execute_context_menu(*menu, global_position);
}

// A tab can also be a Favorite, live in a folder, and go back to the URL it was pinned at.
void ElytraSidebar::add_to_tab_context_menu(Tab& tab, QMenu& menu, QAction* pin_tab_action, QAction* move_to_new_window_action)
{
    QPointer<Tab> target_tab = &tab;

    auto* favorite_tab_action = new QAction("Add to &Favorites", &menu);
    QObject::connect(favorite_tab_action, &QAction::triggered, this, [this, target_tab]() {
        if (target_tab)
            set_tab_favorite(*target_tab, !tab_is_favorite(*target_tab));
    });

    auto* move_to_folder_menu = new QMenu("Move to F&older", &menu);
    QObject::connect(move_to_folder_menu, &QMenu::aboutToShow, this, [this, target_tab, move_to_folder_menu]() {
        if (target_tab)
            populate_move_to_folder_menu(*target_tab, *move_to_folder_menu);
    });

    auto* back_to_pinned_url_action = new QAction("&Back to Pinned URL", &menu);
    QObject::connect(back_to_pinned_url_action, &QAction::triggered, this, [this, target_tab]() {
        if (target_tab)
            go_back_to_pinned_url(*target_tab);
    });

    auto* set_pinned_url_action = new QAction("Make This Page the Pinned &URL", &menu);
    QObject::connect(set_pinned_url_action, &QAction::triggered, this, [this, target_tab]() {
        if (target_tab)
            set_pinned_url_to_current_page(*target_tab);
    });

    // NB: The entries follow Pin Tab, in this order.
    auto actions = menu.actions();
    auto pin_index = actions.indexOf(pin_tab_action);
    auto* before = pin_index >= 0 && pin_index + 1 < actions.size() ? actions[pin_index + 1] : nullptr;
    menu.insertAction(before, favorite_tab_action);
    menu.insertMenu(before, move_to_folder_menu);
    menu.insertAction(before, back_to_pinned_url_action);
    menu.insertAction(before, set_pinned_url_action);

    // The spaces' Move to Space follows Move to Folder.
    m_window.elytra_spaces().add_to_tab_context_menu(tab, menu, move_to_folder_menu->menuAction());
    m_window.elytra_splits().add_to_tab_context_menu(tab, menu, move_to_new_window_action);

    QObject::connect(&menu, &QMenu::aboutToShow, this, [this, target_tab, move_to_new_window_action, favorite_tab_action, move_to_folder_menu, back_to_pinned_url_action, set_pinned_url_action]() {
        if (!target_tab)
            return;
        auto& tab = *target_tab;
        // A pinned item lives in every window's sidebar, so it doesn't move to a window of its own.
        auto elytra_sidebar = is_active();
        auto has_item = elytra_sidebar && tab.sidebar_item_id().has_value();
        if (has_item)
            move_to_new_window_action->setEnabled(false);
        favorite_tab_action->setVisible(elytra_sidebar);
        favorite_tab_action->setText(tab_is_favorite(tab) ? "Remove from &Favorites" : "Add to &Favorites");
        move_to_folder_menu->menuAction()->setVisible(elytra_sidebar);
        back_to_pinned_url_action->setVisible(has_item);
        back_to_pinned_url_action->setEnabled(has_item && tab_is_away_from_pinned_url(tab));
        set_pinned_url_action->setVisible(has_item);
        set_pinned_url_action->setEnabled(has_item && tab.is_loaded() && tab_is_away_from_pinned_url(tab));
    });
}

ErrorOr<Database::MigrationOutcome> migrate_elytra_sidebar_schema(Database::Database& database)
{
    return WebView::SidebarStore::migrate_schema(database);
}

OwnPtr<WebView::SidebarStore> create_elytra_sidebar_store(Database::Database& database, ErrorOr<Database::MigrationOutcome> const& migration)
{
    auto store = [&]() -> ErrorOr<NonnullOwnPtr<WebView::SidebarStore>> {
        if (migration.is_error())
            return Error::copy(migration.error());
        if (migration.value() != Database::MigrationOutcome::Success)
            return Error::from_string_literal("Sidebar items were saved by a newer Ladybird version");
        return WebView::SidebarStore::create(database);
    }();
    if (store.is_error()) {
        dbgln("The sidebar's pinned items will not be persisted this session: {}", store.error());
        return {};
    }
    return store.release_value();
}

// The windows show the sidebar store's changes.
void Application::sidebar_items_changed()
{
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = as_if<BrowserWindow>(widget))
            window->elytra_sidebar().sync_with_sidebar_store();
    }
}

// NB: The pin takes the shortcut that bookmarking has in the other layouts.
static QKeySequence toggle_pin_tab_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::Key_D);
}

static bool is_elytra_layout_setting()
{
    auto const& tab_settings = Application::settings().tab_settings();
    return tab_settings.vertical_tabs_enabled && tab_settings.sidebar_layout == WebView::SidebarLayout::Elytra;
}

QAction* create_elytra_toggle_pin_tab_action(QObject& parent)
{
    return create_action(parent, "&Pin Tab"sv, []() {
        auto* window = Application::the().active_window_if_any();
        auto* tab = window ? window->current_tab() : nullptr;
        if (!tab)
            return;
        if (tab->is_pinned())
            window->unpin_tab(*tab);
        else
            window->pin_tab(*tab);
    });
}

void update_elytra_toggle_pin_tab_action(QAction& action, BrowserWindow* window)
{
    auto is_elytra_layout = is_elytra_layout_setting();
    action.setVisible(is_elytra_layout);
    action.setShortcut(is_elytra_layout ? toggle_pin_tab_shortcut() : QKeySequence());
    auto* tab = window ? window->current_tab() : nullptr;
    action.setText(tab && tab->is_pinned() ? "Un&pin Tab" : "&Pin Tab");
}

void update_elytra_toggle_bookmark_shortcut(QAction& toggle_bookmark_action)
{
    toggle_bookmark_action.setShortcut(is_elytra_layout_setting() ? QKeySequence() : toggle_pin_tab_shortcut());
}

}
