/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/QuickSort.h>
#include <AK/TemporaryChange.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraMiniWindow.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarSections.h>
#include <UI/Qt/Elytra/ElytraSpaceSwitcher.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Elytra/ElytraTheme.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WheelInput.h>
#include <UI/Qt/WindowToolbar.h>

#include <QBoxLayout>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QShortcut>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

namespace Ladybird {

// How far two fingers travel across the sidebar before the next space slides in.
static constexpr qreal SWIPE_THRESHOLD = 60;
// The wheel events of one swipe of a device that doesn't report phases come no further apart than this.
static constexpr qint64 SWIPE_GAP_MS = 250;
static constexpr int SLIDE_DURATION_MS = 220;

static bool s_has_forgotten_stale_session_keys { false };

static QString display_name_of_color(WebView::ColorTheme color)
{
    switch (color) {
    case WebView::ColorTheme::Neutral:
        return "Neutral";
    case WebView::ColorTheme::Harbor:
        return "Harbor";
    case WebView::ColorTheme::Glacier:
        return "Glacier";
    case WebView::ColorTheme::Lagoon:
        return "Lagoon";
    case WebView::ColorTheme::Moss:
        return "Moss";
    case WebView::ColorTheme::Saffron:
        return "Saffron";
    case WebView::ColorTheme::Copper:
        return "Copper";
    case WebView::ColorTheme::Cherry:
        return "Cherry";
    case WebView::ColorTheme::Blossom:
        return "Blossom";
    case WebView::ColorTheme::Lavender:
        return "Lavender";
    }
    VERIFY_NOT_REACHED();
}

static constexpr Array ALL_COLORS {
    WebView::ColorTheme::Neutral,
    WebView::ColorTheme::Harbor,
    WebView::ColorTheme::Glacier,
    WebView::ColorTheme::Lagoon,
    WebView::ColorTheme::Moss,
    WebView::ColorTheme::Saffron,
    WebView::ColorTheme::Copper,
    WebView::ColorTheme::Cherry,
    WebView::ColorTheme::Blossom,
    WebView::ColorTheme::Lavender,
};

// While the sidebar goes to another space, a picture of the space it leaves slides out as one of the space it goes to
// slides in.
class ElytraSpaceSlide final : public QWidget {
public:
    ElytraSpaceSlide(QWidget& over, QPixmap from, QPixmap to, int direction)
        : QWidget(over.parentWidget())
        , m_from(AK::move(from))
        , m_to(AK::move(to))
        , m_direction(direction)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(over.geometry());
        auto* animation = new QVariantAnimation(this);
        animation->setStartValue(0.0);
        animation->setEndValue(1.0);
        animation->setDuration(SLIDE_DURATION_MS);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation, &QVariantAnimation::valueChanged, this, [this](QVariant const& value) {
            m_progress = value.toReal();
            update();
        });
        connect(animation, &QVariantAnimation::finished, this, &QObject::deleteLater);
        show();
        raise();
        animation->start(QAbstractAnimation::DeleteWhenStopped);
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setClipRect(rect());
        painter.fillRect(rect(), Theme::chrome(*this).sidebar);
        auto offset = qRound(width() * m_progress) * m_direction;
        painter.drawPixmap(-offset, 0, m_from);
        painter.drawPixmap((m_direction * width()) - offset, 0, m_to);
    }

    QPixmap m_from;
    QPixmap m_to;
    int m_direction { 1 };
    qreal m_progress { 0 };
};

ElytraSpaces::ElytraSpaces(BrowserWindow& window)
    : QObject(&window)
    , m_window(window)
{
    m_hidden_tab_holder = new QWidget(&window);
    m_hidden_tab_holder->hide();

    // A new window shows the space of the window it was opened from, until it learns of its own, if it has one.
    if (auto* active_window = ElytraMiniWindow::window_with_tabs(Application::the().active_window_if_any()); active_window && active_window != &window)
        m_current_space = active_window->elytra_spaces().current_space_id();
    if (!store().has_space(m_current_space))
        m_current_space = store().first_space_id();

    // NB: The settings page reaches the store through this, and tells the windows of what it changes.
    if (!WebView::SidebarStore::the())
        WebView::SidebarStore::set_the(&Application::sidebar_store());
    if (!store().on_spaces_changed_elsewhere) {
        store().on_spaces_changed_elsewhere = [] {
            QTimer::singleShot(0, [] { Application::the().sidebar_items_changed(); });
        };
    }

    auto& tab_widget = window.tab_widget();
    connect(&tab_widget, &TabWidget::tabs_changed, this, [this] { tabs_did_change(); });
    connect(&tab_widget, &TabWidget::current_tab_changed, this, [this] { current_tab_did_change(); });
    tab_widget.tab_bar()->installEventFilter(this);

    m_switcher = new ElytraSpaceSwitcher;
    m_switcher->hide();
    m_switcher->on_space_selected = [this](auto space_id) { switch_to_space(space_id); };
    m_switcher->on_new_space = [this] { create_space_with_dialog(); };
    m_switcher->on_context_menu = [this](auto space_id, auto position) { show_space_context_menu(space_id, position); };
    // Only a tab of this window that isn't a Favorite, and isn't in the space already, moves to it.
    m_switcher->can_accept_tab_drop = [this](auto space_id) {
        auto* tab = TabBar::dragged_tab();
        return tab && is_active() && m_window.tab_index(tab) >= 0 && !m_window.elytra_sidebar().tab_is_favorite(*tab) && space_of(*tab) != space_id;
    };
    m_switcher->on_tab_dropped = [this](auto space_id) {
        if (auto* tab = TabBar::dragged_tab(); tab && m_window.tab_index(tab) >= 0)
            move_tab_to_space(*tab, space_id);
    };
    // The row sits in the middle of the sidebar's footer, between its buttons.
    auto& footer = window.toolbar().sidebar_footer();
    auto* footer_layout = static_cast<QBoxLayout*>(footer.layout());
    for (int i = 0; i < footer_layout->count(); ++i) {
        if (auto* spacer = footer_layout->itemAt(i)->spacerItem(); spacer && spacer->expandingDirections() & Qt::Horizontal) {
            footer_layout->insertWidget(i + 1, m_switcher, 0, Qt::AlignCenter);
            footer_layout->insertStretch(i + 2, 1);
            break;
        }
    }

    // Arc's shortcuts for its spaces: Control and a number on macOS, where Command and a number selects a tab. Elsewhere,
    // Control and a number selects a tab, so Control and Shift and a number selects a space.
#if defined(AK_OS_MACOS)
    auto modifiers = Qt::MetaModifier;
#else
    auto modifiers = Qt::ControlModifier | Qt::ShiftModifier;
#endif
    for (int i = 0; i < 9; ++i) {
        auto* shortcut = new QShortcut(QKeySequence(modifiers | static_cast<Qt::Key>(Qt::Key_1 + i)), &window);
        connect(shortcut, &QShortcut::activated, this, [this, i] {
            if (is_active())
                switch_to_space_at(static_cast<size_t>(i));
        });
    }
}

ElytraSpaces::~ElytraSpaces() = default;

WebView::SidebarStore& ElytraSpaces::store() const
{
    return Application::sidebar_store();
}

bool ElytraSpaces::is_active() const
{
    return m_window.elytra_sidebar().is_active();
}

WebView::SidebarSpaceId ElytraSpaces::current_space_id() const
{
    return m_current_space;
}

WebView::SidebarLocation ElytraSpaces::pinned_location(Optional<WebView::SidebarItemId> parent_folder_id) const
{
    return WebView::SidebarLocation::pinned(parent_folder_id, m_current_space);
}

Optional<WebView::SidebarSpaceId> ElytraSpaces::space_of(Tab const& tab) const
{
    if (auto item_id = tab.sidebar_item_id(); item_id.has_value()) {
        if (auto item = store().item(*item_id); item.has_value())
            return item->space_id;
    }
    return m_tab_spaces.get(&tab).copy();
}

bool ElytraSpaces::tab_is_hidden(Tab const& tab) const
{
    return m_hidden_tabs.contains_slow(QPointer<Tab>(const_cast<Tab*>(&tab)));
}

Vector<Tab*> ElytraSpaces::hidden_tabs() const
{
    Vector<Tab*> tabs;
    for (auto const& tab : m_hidden_tabs) {
        if (tab)
            tabs.append(tab);
    }
    return tabs;
}

void ElytraSpaces::append_hidden_session_tabs(Vector<SessionTabId>& tab_order) const
{
    for (auto const& tab : m_hidden_tabs) {
        if (tab && tab->session_tab_id().has_value())
            tab_order.append(*tab->session_tab_id());
    }
}

void ElytraSpaces::assign_space(Tab& tab, WebView::SidebarSpaceId space_id)
{
    if (!m_tab_spaces.contains(&tab)) {
        connect(&tab, &QObject::destroyed, this, [this, tab = &tab] {
            m_tab_spaces.remove(tab);
            m_hidden_tabs.remove_all_matching([](auto const& hidden) { return !hidden; });
            for (auto& entry : m_last_active_tabs) {
                if (entry.value == tab)
                    entry.value = nullptr;
            }
        });
    }
    m_tab_spaces.set(&tab, space_id);

    // NB: A new tab gets its session row once it is in the strip, after this.
    if (!m_tab_space_write_is_pending) {
        m_tab_space_write_is_pending = true;
        QTimer::singleShot(0, this, [this] { persist_tab_spaces(); });
    }
}

void ElytraSpaces::take_into_shown_space(Tab& tab)
{
    if (is_active() && m_window.tab_index(&tab) >= 0)
        assign_space(tab, m_current_space);
}

void ElytraSpaces::persist_tab_spaces()
{
    m_tab_space_write_is_pending = false;
    if (!is_active())
        return;
    for (auto const& [tab, space_id] : m_tab_spaces) {
        if (auto session_tab_id = tab->session_tab_id(); session_tab_id.has_value())
            store().set_tab_space(*session_tab_id, space_id);
    }
}

void ElytraSpaces::persist_window_space()
{
    if (auto window_id = m_window.session_window_id(); window_id.has_value() && is_active())
        store().set_window_space(*window_id, m_current_space);
}

// A tab that comes into the strip, new or from another window, belongs to the space the window shows.
void ElytraSpaces::tabs_did_change()
{
    if (m_is_moving_tabs || !m_initialized)
        return;
    for (int i = 0; i < m_window.tab_count(); ++i) {
        auto* tab = m_window.tab_at(i);
        if (tab && !m_tab_spaces.contains(tab))
            assign_space(*tab, m_current_space);
    }
}

void ElytraSpaces::current_tab_did_change()
{
    if (m_is_moving_tabs)
        return;
    auto* tab = m_window.current_tab();
    if (!tab || m_window.tab_index(tab) < 0)
        return;
    m_last_active_tabs.set(m_current_space, tab);
    m_recently_used_tabs.remove_all_matching([&](auto const& used) { return !used || used == tab; });
    m_recently_used_tabs.prepend(tab);
}

Vector<Tab*> ElytraSpaces::recently_used_tabs() const
{
    Vector<Tab*> tabs;
    for (auto const& tab : m_recently_used_tabs) {
        if (tab)
            tabs.append(tab);
    }
    return tabs;
}

// The window learns which space it shows, and which space each of its tabs belongs to, from the store, once its tabs are
// in. A restored window comes back on its space, and its tabs on theirs.
void ElytraSpaces::initialize()
{
    m_initialized = true;
    auto window_id = m_window.session_window_id();
    if (window_id.has_value()) {
        if (auto space_id = store().window_space(*window_id); space_id.has_value() && store().has_space(*space_id))
            m_current_space = *space_id;
    }

    for (int i = 0; i < m_window.tab_count(); ++i) {
        auto* tab = m_window.tab_at(i);
        if (!tab || m_tab_spaces.contains(tab))
            continue;
        Optional<WebView::SidebarSpaceId> space_id;
        if (auto session_tab_id = tab->session_tab_id(); session_tab_id.has_value())
            space_id = store().tab_space(*session_tab_id);
        if (!space_id.has_value() || !store().has_space(*space_id))
            space_id = m_current_space;
        assign_space(*tab, *space_id);
    }
    if (auto* tab = m_window.current_tab())
        m_last_active_tabs.set(space_of(*tab).value_or(m_current_space), tab);
    persist_window_space();

    // NB: The store forgets the windows and tabs of earlier sessions once the restored windows are all in.
    if (!s_has_forgotten_stale_session_keys && is_active()) {
        s_has_forgotten_stale_session_keys = true;
        QTimer::singleShot(0, this, [] {
            HashTable<WebView::SidebarSessionWindowKey> windows;
            HashTable<WebView::SidebarSessionTabKey> tabs;
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* window = as_if<BrowserWindow>(widget);
                if (!window)
                    continue;
                if (auto id = window->session_window_id(); id.has_value())
                    windows.set(*id);
                auto add_tab = [&](Tab* tab) {
                    if (tab && tab->session_tab_id().has_value())
                        tabs.set(*tab->session_tab_id());
                };
                for (int i = 0; i < window->tab_count(); ++i)
                    add_tab(window->tab_at(i));
                for (auto* tab : window->elytra_spaces().hidden_tabs())
                    add_tab(tab);
            }
            Application::sidebar_store().forget_session_keys_except(windows, tabs);
        });
    }
}

// The space a tab is shown in: a pinned item's own space, or the space the tab was opened in or moved to. A Favorite is
// shown in every space.
Optional<WebView::SidebarSpaceId> ElytraSpaces::desired_space_of(Tab& tab)
{
    if (auto item_id = tab.sidebar_item_id(); item_id.has_value()) {
        if (auto item = store().item(*item_id); item.has_value()) {
            if (item->is_favorite())
                return {};
            // NB: The tab follows its item into another space, and the session hears of it.
            if (m_tab_spaces.get(&tab) != item->space_id)
                assign_space(tab, *item->space_id);
            return item->space_id;
        }
    }
    if (auto space_id = m_tab_spaces.get(&tab); space_id.has_value())
        return *space_id;
    assign_space(tab, m_current_space);
    return m_current_space;
}

void ElytraSpaces::will_sync_with_sidebar_store()
{
    if (!is_active()) {
        show_every_tab();
        m_switcher->hide();
        update_chrome();
        return;
    }
    if (!m_initialized)
        initialize();

    // The window leaves a space that was deleted for its neighbor.
    if (!store().has_space(m_current_space)) {
        auto const& spaces = store().spaces();
        m_current_space = spaces[min(m_current_space_index, spaces.size() - 1)].id;
        persist_window_space();
    }
    m_current_space_index = store().index_of_space(m_current_space).value_or(0);
    m_window.tab_widget().tab_bar()->elytra_sections().set_space_id(m_current_space);

    show_current_space(!m_is_switching);
    close_tabs_of_removed_spaces();
    update_chrome();
}

// The shown space's tabs come into the strip, and those of the other spaces leave it. The current tab leaves last, once
// another tab took its place, so the strip never selects a tab of its own accord and loads it.
void ElytraSpaces::show_current_space(bool select_replacement)
{
    Vector<Tab*> to_hide;
    Vector<Tab*> to_show;
    for (int i = 0; i < m_window.tab_count(); ++i) {
        auto* tab = m_window.tab_at(i);
        auto space_id = desired_space_of(*tab);
        if (space_id.has_value() && *space_id != m_current_space && tab != m_window.current_tab())
            to_hide.append(tab);
    }
    for (auto const& tab : m_hidden_tabs) {
        if (!tab)
            continue;
        auto space_id = desired_space_of(*tab);
        if (!space_id.has_value() || *space_id == m_current_space)
            to_show.append(tab);
    }

    if (!to_hide.is_empty() || !to_show.is_empty()) {
        TemporaryChange moving { m_is_moving_tabs, true };
        auto batch = m_window.batch_reports_to_hub();
        for (auto* tab : to_show)
            show_hidden_tab(*tab);
        for (auto* tab : to_hide)
            hide_tab(*tab);
    }

    auto* current = m_window.current_tab();
    if (!select_replacement || !current)
        return;
    auto current_space = desired_space_of(*current);
    if (!current_space.has_value() || *current_space == m_current_space)
        return;

    if (auto* replacement = replacement_tab(); replacement && replacement != current)
        m_window.activate_tab(m_window.tab_index(replacement));
    else
        m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    if (m_window.current_tab() != current) {
        TemporaryChange moving { m_is_moving_tabs, true };
        hide_tab(*current);
    }
    current_tab_did_change();
}

// The tab that a space shows first: the one that was selected last in it, or else its first tab that isn't pinned.
Tab* ElytraSpaces::replacement_tab() const
{
    auto belongs_here = [&](Tab* tab) {
        if (!tab || m_window.tab_index(tab) < 0)
            return false;
        auto space_id = space_of(*tab);
        return !space_id.has_value() || *space_id == m_current_space;
    };
    if (auto last = m_last_active_tabs.get(m_current_space); last.has_value() && belongs_here(*last))
        return *last;
    for (int i = m_window.pinned_tab_count(); i < m_window.tab_count(); ++i) {
        if (auto* tab = m_window.tab_at(i); belongs_here(tab))
            return tab;
    }
    return nullptr;
}

void ElytraSpaces::hide_tab(Tab& tab)
{
    auto index = m_window.tab_index(&tab);
    if (index < 0 || m_window.tab_count() <= 1)
        return;

    // NB: As when a tab moves to another window, the window lets go of the tab's signals until the tab comes back.
    QObject::disconnect(&tab, nullptr, &m_window, nullptr);
    if (tab.is_loaded())
        QObject::disconnect(&tab.view(), nullptr, &m_window, nullptr);
    if (tab.is_loaded())
        tab.view().set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    tab.set_stays_shown(false);
    m_window.tab_widget().take_tab(index);
    tab.setParent(m_hidden_tab_holder);
    m_hidden_tabs.append(&tab);
}

void ElytraSpaces::show_hidden_tab(Tab& tab)
{
    m_hidden_tabs.remove_all_matching([&](auto const& hidden) { return hidden == &tab; });
    // A pinned tab joins the end of the pinned tabs, which the window then puts in the sidebar's order, and a Today tab
    // joins the end of Today's tabs.
    auto index = tab.is_pinned() ? m_window.pinned_tab_count() : m_window.tab_count();
    m_window.adopt_tab(tab, index, Web::HTML::ActivateTab::No);
    if (auto shown_index = m_window.tab_index(&tab); shown_index >= 0)
        m_window.tab_favicon_changed(shown_index, tab.favicon());
}

void ElytraSpaces::show_every_tab()
{
    if (m_hidden_tabs.is_empty())
        return;
    TemporaryChange moving { m_is_moving_tabs, true };
    auto batch = m_window.batch_reports_to_hub();
    for (auto* tab : hidden_tabs())
        show_hidden_tab(*tab);
}

// The tabs of a space that was deleted close, but for its pinned items' tabs that loaded, which the window keeps among
// Today's tabs, as when their folder is deleted.
void ElytraSpaces::close_tabs_of_removed_spaces()
{
    Vector<QPointer<Tab>> to_close;
    for (auto const& [tab, space_id] : m_tab_spaces) {
        if (!store().has_space(space_id))
            to_close.append(const_cast<Tab*>(tab));
    }
    if (to_close.is_empty())
        return;
    for (auto& tab : to_close) {
        if (!tab)
            continue;
        assign_space(*tab, m_current_space);
        if (tab_is_hidden(*tab)) {
            TemporaryChange moving { m_is_moving_tabs, true };
            show_hidden_tab(*tab);
        }
    }
    for (auto& tab : to_close) {
        if (tab && m_window.tab_index(tab) >= 0 && m_window.tab_count() > 1)
            m_window.request_to_close_tab(m_window.tab_index(tab));
    }
}

bool ElytraSpaces::keeps_window_open_without_tabs()
{
    if (m_window.tab_count() > 0 || m_hidden_tabs.is_empty() || !is_active())
        return false;
    m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    return true;
}

void ElytraSpaces::switch_to_space(WebView::SidebarSpaceId space_id, Transition transition)
{
    if (!is_active() || !store().has_space(space_id))
        return;
    // NB: The window's tabs belong to the space it showed before it goes to another.
    if (!m_initialized && m_window.tab_count() > 0)
        initialize();
    if (space_id == m_current_space)
        return;

    auto old_index = store().index_of_space(m_current_space).value_or(0);
    auto new_index = store().index_of_space(space_id).value_or(0);
    auto* tab_bar = m_window.tab_widget().tab_bar();
    auto slides = transition == Transition::Slide && !SystemAppearance::prefers_reduced_motion() && tab_bar->isVisible();
    QPixmap before = slides ? tab_bar->grab() : QPixmap {};

    {
        TemporaryChange switching { m_is_switching, true };
        m_current_space = space_id;
        persist_window_space();
        // NB: The window makes tabs for the new space's pinned items as it shows them, and this shows the space's tabs.
        m_window.elytra_sidebar().sync_with_sidebar_store();
    }
    show_current_space(true);
    update_chrome();

    if (slides) {
        tab_bar->repaint();
        new ElytraSpaceSlide(*tab_bar, AK::move(before), tab_bar->grab(), new_index > old_index ? 1 : -1);
    }
}

void ElytraSpaces::switch_to_space_at(size_t index, Transition transition)
{
    auto const& spaces = store().spaces();
    if (index < spaces.size())
        switch_to_space(spaces[index].id, transition);
}

void ElytraSpaces::switch_to_neighboring_space(int direction)
{
    auto index = static_cast<int>(store().index_of_space(m_current_space).value_or(0)) + direction;
    if (index >= 0)
        switch_to_space_at(static_cast<size_t>(index));
}

// A pinned item moves to the other space, with its tab in every window. A tab takes the Today tabs of its split along.
// The pinned items of the split stay in their space, and so leave the split.
void ElytraSpaces::move_tab_to_space(Tab& tab, WebView::SidebarSpaceId space_id)
{
    if (!is_active() || !store().has_space(space_id))
        return;
    if (!m_initialized)
        initialize();
    auto take_panes_along = [&] {
        for (auto* pane : m_window.elytra_splits().panes_of(tab)) {
            if (!pane->is_pinned())
                assign_space(*pane, space_id);
        }
    };
    if (auto item_id = tab.sidebar_item_id(); item_id.has_value() && store().contains(*item_id)) {
        auto const& item = *store().item(*item_id);
        if (item.is_favorite() || item.space_id == space_id)
            return;
        auto destination = WebView::SidebarLocation::pinned({}, space_id);
        if (auto result = store().move_item(*item_id, destination, store().children_of(destination).size()); result.is_error()) {
            dbgln("Unable to move the pinned tab to the space: {}", result.error());
            return;
        }
        assign_space(tab, space_id);
        take_panes_along();
        Application::the().sidebar_items_changed();
        return;
    }
    if (m_tab_spaces.get(&tab) == space_id)
        return;
    assign_space(tab, space_id);
    take_panes_along();
    show_current_space(true);
}

void ElytraSpaces::take_tab_of_window(BrowserWindow& source, Tab& tab, Optional<WebView::SidebarSpaceId> space_id)
{
    if (m_window.tab_count() == 0) {
        if (space_id.has_value() && store().has_space(*space_id))
            m_current_space = *space_id;
    } else if (is_active() && !m_initialized) {
        initialize();
    }

    auto shows_space = !is_active() || !space_id.has_value() || !store().has_space(*space_id) || *space_id == m_current_space;
    source.move_tab_to_window(source.tab_index(&tab), m_window, m_window.tab_count(), shows_space ? Web::HTML::ActivateTab::Yes : Web::HTML::ActivateTab::No);
    auto index = m_window.tab_index(&tab);
    if (index < 0)
        return;
    m_window.tab_favicon_changed(index, tab.favicon());
    if (shows_space)
        return;

    move_tab_to_space(tab, *space_id);
    m_last_active_tabs.set(*space_id, &tab);
    switch_to_space(*space_id);
}

void ElytraSpaces::update_chrome()
{
    ElytraMiniWindow::update_all();
    auto active = is_active();
    Optional<WebView::ColorTheme> tint;
    if (active) {
        if (auto space = store().space(m_current_space); space.has_value() && space->color != WebView::ColorTheme::Neutral)
            tint = space->color;
    }
    if (tint != m_tint) {
        m_tint = tint;
        Elytra::set_space_tint(m_window, tint);
        // NB: The chrome's widgets take their colors as the theme changes, as they do when the color theme changes.
        QEvent theme_change { QEvent::ThemeChange };
        QCoreApplication::sendEvent(&m_window, &theme_change);
        for (auto* widget : m_window.findChildren<QWidget*>()) {
            if (!qobject_cast<WebContentView*>(widget))
                QCoreApplication::sendEvent(widget, &theme_change);
        }
        m_window.update();
    }

    m_switcher->setVisible(active);
    if (!active)
        return;
    Vector<ElytraSpaceSwitcher::Entry> entries;
    for (auto const& space : store().spaces()) {
        entries.append({
            .id = space.id,
            .icon = qstring_from_ak_string(space.display_icon()),
            .name = qstring_from_ak_string(space.name),
            .color = Elytra::space_base_color(space.color),
        });
    }
    m_switcher->set_spaces(AK::move(entries), m_current_space);
}

bool ElytraSpaces::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel && is_active() && m_window.tab_widget().tab_bar()->elytra_sections().is_shown())
        return handle_wheel(*static_cast<QWheelEvent*>(event));
    return QObject::eventFilter(watched, event);
}

// A swipe that runs mostly across the sidebar goes to the next space, or the previous one, once per swipe. One that runs
// mostly along it scrolls the tabs, as it would otherwise.
bool ElytraSpaces::handle_wheel(QWheelEvent& event)
{
    auto delta = wheel_delta_from_qt_event(event).delta;
    if (event.phase() == Qt::ScrollBegin || event.phase() == Qt::NoScrollPhase) {
        auto now = QDateTime::currentMSecsSinceEpoch();
        if (event.phase() == Qt::ScrollBegin || now - m_last_swipe_event_time > SWIPE_GAP_MS) {
            m_swipe_distance = 0;
            m_swipe_switched = false;
        }
        m_last_swipe_event_time = now;
    }
    if (event.phase() == Qt::ScrollEnd || event.phase() == Qt::ScrollMomentum) {
        auto was_horizontal = m_swipe_distance != 0;
        if (event.phase() == Qt::ScrollEnd) {
            m_swipe_distance = 0;
            m_swipe_switched = false;
        }
        return was_horizontal || event.phase() == Qt::ScrollMomentum ? abs(delta.x()) > abs(delta.y()) : false;
    }

    if (abs(delta.x()) <= abs(delta.y()) * 1.5)
        return false;
    m_swipe_distance += delta.x();
    if (!m_swipe_switched && abs(m_swipe_distance) >= SWIPE_THRESHOLD) {
        m_swipe_switched = true;
        switch_to_neighboring_space(m_swipe_distance > 0 ? 1 : -1);
    }
    return true;
}

// The dialog for a new space, and for a space's name, icon and color.
static bool run_space_dialog(QWidget* parent, QString const& title, QString& name, QString& icon, WebView::ColorTheme& color)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto* layout = new QFormLayout(&dialog);
    auto* name_field = new QLineEdit(name, &dialog);
    name_field->selectAll();
    auto* icon_field = new QLineEdit(icon, &dialog);
    icon_field->setPlaceholderText("An emoji, or leave empty for the name's first letter");
    icon_field->setMaxLength(8);
    auto* color_field = new QComboBox(&dialog);
    for (auto candidate : ALL_COLORS) {
        color_field->addItem(display_name_of_color(candidate), to_underlying(candidate));
        if (candidate == color)
            color_field->setCurrentIndex(color_field->count() - 1);
    }
    layout->addRow("Name:", name_field);
    layout->addRow("Icon:", icon_field);
    layout->addRow("Color:", color_field);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    name = name_field->text().trimmed();
    icon = icon_field->text().trimmed();
    color = static_cast<WebView::ColorTheme>(color_field->currentData().toInt());
    return true;
}

void ElytraSpaces::create_space_with_dialog(Tab* tab_to_move)
{
    QPointer<Tab> target_tab = tab_to_move;
    QString name = "New Space";
    QString icon;
    auto color = ALL_COLORS[(store().spaces().size() % (ALL_COLORS.size() - 1)) + 1];
    if (!run_space_dialog(&m_window, "New Space", name, icon, color))
        return;
    if (name.isEmpty())
        name = "New Space";
    auto space_id = store().add_space(ak_string_from_qstring(name), ak_string_from_qstring(icon), color);
    if (space_id.is_error())
        return;
    Application::the().sidebar_items_changed();
    if (target_tab)
        move_tab_to_space(*target_tab, space_id.value());
    else
        switch_to_space(space_id.value());
}

void ElytraSpaces::edit_space_with_dialog(WebView::SidebarSpaceId space_id)
{
    auto space = store().space(space_id);
    if (!space.has_value())
        return;
    auto name = qstring_from_ak_string(space->name);
    auto icon = qstring_from_ak_string(space->icon);
    auto color = space->color;
    if (!run_space_dialog(&m_window, "Edit Space", name, icon, color))
        return;
    if (!name.isEmpty())
        store().set_space_name(space_id, ak_string_from_qstring(name));
    store().set_space_icon(space_id, ak_string_from_qstring(icon));
    store().set_space_color(space_id, color);
    Application::the().sidebar_items_changed();
}

void ElytraSpaces::set_space_color(WebView::SidebarSpaceId space_id, WebView::ColorTheme color)
{
    store().set_space_color(space_id, color);
    Application::the().sidebar_items_changed();
}

void ElytraSpaces::move_space(WebView::SidebarSpaceId space_id, int offset)
{
    auto index = store().index_of_space(space_id);
    if (!index.has_value())
        return;
    auto destination = static_cast<int>(*index) + offset;
    if (destination < 0 || destination >= static_cast<int>(store().spaces().size()))
        return;
    MUST(store().move_space(space_id, static_cast<size_t>(destination)));
    Application::the().sidebar_items_changed();
}

void ElytraSpaces::delete_space(WebView::SidebarSpaceId space_id, Confirm confirm)
{
    auto space = store().space(space_id);
    if (!space.has_value() || store().spaces().size() <= 1)
        return;

    if (confirm == Confirm::Yes) {
        size_t tab_count = 0;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = as_if<BrowserWindow>(widget);
            if (!window || !window->elytra_spaces().is_active())
                continue;
            auto& spaces = window->elytra_spaces();
            for (auto const& [tab, tab_space] : spaces.m_tab_spaces) {
                if (tab_space == space_id && (!tab->sidebar_item_id().has_value() || tab->is_loaded()))
                    ++tab_count;
            }
        }
        auto pinned_count = store().rows(WebView::SidebarLocation::pinned({}, space_id)).size();
        auto text = QString("Delete the space “%1”?").arg(qstring_from_ak_string(space->name));
        auto details = QString("Its pinned tabs and folders (%1) will be deleted, and its open tabs (%2) will close. Closed tabs can be reopened from History.").arg(pinned_count).arg(tab_count);
        QMessageBox box(QMessageBox::Warning, "Delete Space", text, QMessageBox::Cancel, &m_window);
        box.setInformativeText(details);
        auto* delete_button = box.addButton("Delete Space", QMessageBox::DestructiveRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != delete_button)
            return;
    }

    if (store().remove_space(space_id).is_error())
        return;
    Application::the().sidebar_items_changed();
}

void ElytraSpaces::show_space_context_menu(Optional<WebView::SidebarSpaceId> space_id, QPoint global_position)
{
    auto* menu = new QMenu(&m_window);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    connect(menu->addAction("&New Space…"), &QAction::triggered, this, [this] { create_space_with_dialog(); });

    if (space_id.has_value() && store().has_space(*space_id)) {
        auto id = *space_id;
        auto const& space = *store().space(id);
        menu->addSeparator();
        connect(menu->addAction("&Edit Space…"), &QAction::triggered, this, [this, id] { edit_space_with_dialog(id); });

        auto* colors = menu->addMenu("&Color");
        for (auto color : ALL_COLORS) {
            auto* action = colors->addAction(display_name_of_color(color));
            action->setCheckable(true);
            action->setChecked(space.color == color);
            connect(action, &QAction::triggered, this, [this, id, color] { set_space_color(id, color); });
        }

        auto index = store().index_of_space(id).value_or(0);
        auto* move_left = menu->addAction("Move &Left");
        move_left->setEnabled(index > 0);
        connect(move_left, &QAction::triggered, this, [this, id] { move_space(id, -1); });
        auto* move_right = menu->addAction("Move &Right");
        move_right->setEnabled(index + 1 < store().spaces().size());
        connect(move_right, &QAction::triggered, this, [this, id] { move_space(id, 1); });

        menu->addSeparator();
        auto* delete_action = menu->addAction("&Delete Space…");
        delete_action->setEnabled(store().spaces().size() > 1);
        connect(delete_action, &QAction::triggered, this, [this, id] { delete_space(id); });
    }
    menu->popup(global_position);
}

void ElytraSpaces::add_to_tab_context_menu(Tab& tab, QMenu& menu, QAction* after)
{
    auto* move_menu = new QMenu("Move to Spa&ce", &menu);
    auto actions = menu.actions();
    auto position = actions.indexOf(after);
    menu.insertMenu(position >= 0 && position + 1 < actions.size() ? actions[position + 1] : nullptr, move_menu);

    QPointer<Tab> target_tab = &tab;
    connect(&menu, &QMenu::aboutToShow, move_menu, [this, target_tab, move_menu] {
        // A Favorite belongs to every space, so it doesn't move to one.
        auto shows = target_tab && is_active() && !m_window.elytra_sidebar().tab_is_favorite(*target_tab) && !tab_is_hidden(*target_tab);
        move_menu->menuAction()->setVisible(shows);
    });
    connect(move_menu, &QMenu::aboutToShow, this, [this, target_tab, move_menu] {
        move_menu->clear();
        if (!target_tab)
            return;
        auto tab_space = space_of(*target_tab);
        for (auto const& space : store().spaces()) {
            auto* action = move_menu->addAction(QString("%1  %2").arg(qstring_from_ak_string(space.display_icon()), qstring_from_ak_string(space.name)));
            action->setEnabled(tab_space != space.id);
            connect(action, &QAction::triggered, this, [this, target_tab, id = space.id] {
                if (target_tab)
                    move_tab_to_space(*target_tab, id);
            });
        }
        move_menu->addSeparator();
        connect(move_menu->addAction("&New Space…"), &QAction::triggered, this, [this, target_tab] {
            if (target_tab)
                create_space_with_dialog(target_tab);
        });
    });
}

}
