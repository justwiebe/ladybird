/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/AllTabsPopover.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Elytra/ElytraTabBarMetrics.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WindowToolbar.h>
#if defined(AK_OS_MACOS)
#    include <UI/Qt/MacWindow.h>
#endif

#include <QApplication>
#include <QBoxLayout>
#include <QCursor>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <QVariantAnimation>

namespace Ladybird {

// The page is a card inset this far into the chrome around it, with corners as round as other cards.
static constexpr int PAGE_CARD_MARGIN = 8;
static constexpr qreal PAGE_CARD_RADIUS = 8;
// The hidden sidebar slides out when the pointer comes this close to the window's edge on its side.
static constexpr int SIDEBAR_EDGE_TRIGGER_WIDTH = 6;

static ElytraTabBarMetrics const& metrics()
{
    return elytra_tab_bar_metrics();
}

// The room in the sidebar's toggle around its icon, which the top row leaves out of its gaps.
static int toggle_icon_padding()
{
    return (metrics().toggle_button_size - 16) / 2;
}

// While the sidebar is hidden, the page fills the window, and its native view takes the pointer's events along the
// window's edge, so the pointer is followed through the events of the whole application.
class ElytraEdgeWatcher final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraEdgeWatcher(ElytraSidebarChrome& chrome)
        : QObject(&chrome)
        , m_chrome(chrome)
    {
    }

    virtual ~ElytraEdgeWatcher() override { set_watching(false); }

    void set_watching(bool watching)
    {
        if (m_watching == watching)
            return;
        m_watching = watching;
        if (watching)
            qApp->installEventFilter(this);
        else
            qApp->removeEventFilter(this);
    }

private:
    virtual bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::MouseMove)
            m_chrome.pointer_moved_while_sidebar_is_hidden(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
        return QObject::eventFilter(watched, event);
    }

    ElytraSidebarChrome& m_chrome;
    bool m_watching { false };
};

// The sidebar casts a shadow onto the page while it is out over it.
// NB: Elsewhere than on macOS, its edge toward the page has only its divider line.
class ElytraSidebarShadow final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSidebarShadow(QObject& parent)
        : QObject(&parent)
    {
    }

    void follow(QWidget* sidebar, [[maybe_unused]] QColor const& fill_color)
    {
#if defined(AK_OS_MACOS)
        if (!sidebar) {
            if (m_is_shown)
                m_shadow.hide();
            m_is_shown = false;
            return;
        }
        // NB: Core Animation's blur radius is a little over 40% of the CSS one of the design's popover level.
        m_shadow.follow(*sidebar, QMargins(0, 0, SIDEBAR_SHADOW_ROOM, 0), 0, 15, 0, QColor(0, 0, 0, Theme::is_dark() ? 115 : 41), fill_color);
        m_is_shown = true;
#else
        (void)sidebar;
#endif
    }

private:
#if defined(AK_OS_MACOS)
    static constexpr int SIDEBAR_SHADOW_ROOM = 36;
    AppKitViewShadow m_shadow;
    bool m_is_shown { false };
#endif
};

ElytraSidebarChrome::ElytraSidebarChrome(TabWidget& tab_widget)
    : QObject(&tab_widget)
    , m_tab_widget(tab_widget)
{
    m_edge_watcher = new ElytraEdgeWatcher(*this);
    m_shadow = new ElytraSidebarShadow(*this);
}

ElytraSidebarChrome::~ElytraSidebarChrome() = default;

void ElytraSidebarChrome::set_sidebar_layout(WebView::SidebarLayout layout)
{
    if (m_sidebar_layout == layout)
        return;
    m_sidebar_layout = layout;
    m_tab_widget.set_vertical_tabs_hover_expanded(false);
    m_tab_widget.rebuild_layout();
}

void ElytraSidebarChrome::set_mini_window()
{
    if (m_is_mini_window)
        return;
    m_is_mini_window = true;
    m_tab_widget.m_toolbar->set_vertical_tabs_enabled(false);
    m_tab_widget.rebuild_layout();
}

bool ElytraSidebarChrome::is_elytra_layout() const
{
    return m_sidebar_layout == WebView::SidebarLayout::Elytra && m_tab_widget.m_vertical_tabs_enabled && m_tab_widget.m_everything_in_sidebar;
}

bool ElytraSidebarChrome::sidebar_is_hidden() const
{
    return is_elytra_layout() && m_tab_widget.m_tab_bar_visible && m_sidebar_hidden;
}

void ElytraSidebarChrome::sync_state()
{
    auto is_elytra = is_elytra_layout();
    if (is_elytra == m_is_active)
        return;
    m_is_active = is_elytra;

    auto& tab_widget = m_tab_widget;
    if (tab_widget.m_vertical_tabs_toggle_animation)
        tab_widget.m_vertical_tabs_toggle_animation->stop();
    tab_widget.m_vertical_tabs_toggling = false;
    tab_widget.m_vertical_tabs_collapse_pending = false;
    tab_widget.m_vertical_tabs_hover_expand_timer->stop();
    tab_widget.m_vertical_tabs_hover_collapse_timer->stop();
    tab_widget.m_vertical_tabs_hover_expand_animation->stop();
    tab_widget.m_vertical_tabs_hover_expanded = false;
    tab_widget.m_vertical_tabs_hover_expand_progress = 0;

    if (is_elytra) {
        m_sidebar_hidden = !tab_widget.m_vertical_tabs_expanded;
        tab_widget.m_vertical_tabs_expanded = true;
    } else {
        if (m_sidebar_hidden)
            tab_widget.m_vertical_tabs_expanded = false;
        m_sidebar_hidden = false;
    }
}

bool ElytraSidebarChrome::set_vertical_tabs_expanded(bool expanded)
{
    if (!is_elytra_layout())
        return false;
    set_sidebar_hidden(!expanded);
    return true;
}

void ElytraSidebarChrome::set_sidebar_hidden(bool hidden)
{
    m_tab_widget.m_vertical_tabs_toggle_shows_expanded = !hidden;
    m_tab_widget.update_vertical_tabs_toggle_text();
    if (m_sidebar_hidden == hidden)
        return;
    m_sidebar_hidden = hidden;
    m_tab_widget.set_vertical_tabs_hover_expanded(false);
    m_tab_widget.rebuild_layout();
}

Optional<bool> ElytraSidebarChrome::can_expand_on_hover() const
{
    if (!is_elytra_layout())
        return {};
    return sidebar_is_hidden();
}

// The hidden sidebar slides out when the pointer reaches the window's edge on its side, anywhere along it.
QRect ElytraSidebarChrome::edge_trigger_rect() const
{
    return { 0, 0, SIDEBAR_EDGE_TRIGGER_WIDTH, m_tab_widget.height() };
}

bool ElytraSidebarChrome::pointer_is_at_hidden_sidebar_edge() const
{
    return sidebar_is_hidden() && edge_trigger_rect().contains(m_tab_widget.mapFromGlobal(QCursor::pos()));
}

void ElytraSidebarChrome::pointer_moved_while_sidebar_is_hidden(QPoint global_position)
{
    auto& tab_widget = m_tab_widget;
    if (!sidebar_is_hidden() || tab_widget.m_vertical_tabs_hover_expanded || tab_widget.m_vertical_tabs_hover_expand_timer->isActive())
        return;
    if (!tab_widget.window()->isActiveWindow() && !tab_widget.window()->underMouse())
        return;
    if (!edge_trigger_rect().contains(tab_widget.mapFromGlobal(global_position)))
        return;
    auto delay = Application::settings().config_variable_as_integer<int>(WebView::ConfigVariableID::VerticalTabsHoverExpandDelay);
    tab_widget.m_vertical_tabs_hover_expand_timer->start(delay);
}

bool ElytraSidebarChrome::sidebar_is_held_out() const
{
    auto& tab_widget = m_tab_widget;
    if (!sidebar_is_hidden() || !tab_widget.m_vertical_tabs_hover_expanded)
        return false;
    if (QApplication::activePopupWidget())
        return true;
    // NB: The tab bar takes the pointer's events while one of its tabs is dragged, so it stays until the drop.
    if (auto* dragged_tab = TabBar::dragged_tab(); dragged_tab && tab_widget.index_of(dragged_tab) >= 0)
        return true;
    if (tab_widget.m_all_tabs_popover && tab_widget.m_all_tabs_popover->isVisible())
        return true;
    if (tab_widget.m_toolbar->location_edit_has_focus())
        return true;
    auto* focus_widget = QApplication::focusWidget();
    return focus_widget && tab_widget.m_vertical_tab_bar_column->isAncestorOf(focus_widget);
}

bool ElytraSidebarChrome::sidebar_covers(QPoint global_position) const
{
    auto& column = *m_tab_widget.m_vertical_tab_bar_column;
    return sidebar_is_hidden() && m_tab_widget.m_vertical_tabs_hover_expanded && column.isVisible() && column.rect().contains(column.mapFromGlobal(global_position));
}

// A key that goes to the address field brings the hidden sidebar out at once.
void ElytraSidebarChrome::reveal_hidden_sidebar()
{
    if (!sidebar_is_hidden() || m_tab_widget.m_vertical_tabs_hover_expanded)
        return;
    m_tab_widget.set_vertical_tabs_hover_expanded(true);
}

// NB: The hidden sidebar slides out at its full width (see hidden_sidebar_rect()), so that its contents are laid out
//     once rather than on every step.
Optional<int> ElytraSidebarChrome::hidden_sidebar_width() const
{
    if (!sidebar_is_hidden())
        return {};
    return m_tab_widget.m_vertical_tabs_hover_expanded ? m_tab_widget.vertical_tabs_expanded_width() : 0;
}

// The hidden sidebar slides out from beyond the window's left edge.
Optional<QRect> ElytraSidebarChrome::hidden_sidebar_rect(int width) const
{
    if (!sidebar_is_hidden())
        return {};
    return QRect { -qRound(width * (1 - m_tab_widget.m_vertical_tabs_hover_expand_progress)), 0, width, m_tab_widget.height() };
}

Optional<int> ElytraSidebarChrome::hidden_sidebar_overlap() const
{
    if (!sidebar_is_hidden() || !m_tab_widget.m_vertical_tabs_hover_expanded)
        return {};
    return max(0, m_tab_widget.vertical_tabs_chrome_rect().right() + 1);
}

// NB: The page fills the window while the sidebar is hidden, and its native view takes the pointer's events there, so
//     the pointer is followed through the application's events rather than by a widget along the edge.
// On macOS, the traffic lights are in the sidebar's top row, so they are hidden with it, and come out with it once it is
// all the way out.
void ElytraSidebarChrome::update_edge_watcher_and_window_controls()
{
    m_edge_watcher->set_watching(sidebar_is_hidden());

#if defined(AK_OS_MACOS)
    auto hide = sidebar_is_hidden() && !(m_tab_widget.m_vertical_tabs_hover_expanded && m_tab_widget.m_vertical_tabs_hover_expand_progress >= 1);
    if (hide == m_native_window_controls_hidden)
        return;
    m_native_window_controls_hidden = hide;
    set_appkit_window_controls_hidden(*m_tab_widget.window(), hide);
#endif
}

// The sidebar that slid out over the page casts a shadow onto it.
void ElytraSidebarChrome::update_sidebar_shadow()
{
    auto& tab_widget = m_tab_widget;
    auto casts_shadow = sidebar_is_hidden() && tab_widget.m_vertical_tabs_hover_expanded && tab_widget.m_vertical_tab_bar_column->isVisible();
    m_shadow->follow(casts_shadow ? tab_widget.m_vertical_tab_bar_column : nullptr, Theme::chrome(tab_widget).sidebar);
}

// The page is a card with rounded corners, inset in the sidebar's color. With the sidebar hidden, and without chrome, as
// in full screen, the page fills the window.
void ElytraSidebarChrome::update_page_card()
{
    auto& tab_widget = m_tab_widget;
    auto margin = page_corner_radius() > 0 ? PAGE_CARD_MARGIN : 0;
    if (tab_widget.m_page_row)
        tab_widget.m_page_row->setContentsMargins(margin, margin, margin, margin);
#ifdef LADYBIRD_QT_USE_IOSURFACE_LAYER
    tab_widget.m_page_host->set_corner_radius(page_corner_radius());
#endif
    tab_widget.m_page_column->update();
    // NB: The window is still being built the first time.
    if (m_splits)
        m_splits->update_shown();
}

void ElytraSidebarChrome::set_splits(ElytraSplits& splits)
{
    m_splits = &splits;
}

// NB: Like the sidebar, the card's margin is hidden with it, and the page fills the window.
qreal ElytraSidebarChrome::page_corner_radius() const
{
    auto is_card = is_elytra_layout() && m_tab_widget.m_tab_bar_visible && !m_sidebar_hidden;
    return is_card ? PAGE_CARD_RADIUS : 0;
}

// The page card's margin is in the sidebar's color.
void ElytraSidebarChrome::paint_page_card_margin(QObject* watched, QEvent* event)
{
    auto& tab_widget = m_tab_widget;
    if (watched != tab_widget.m_page_column || event->type() != QEvent::Paint || !is_elytra_layout())
        return;
    auto shows_split = m_splits && m_splits->shows_split();
    if (!tab_widget.m_tab_bar_visible && !shows_split)
        return;
    QPainter painter(tab_widget.m_page_column);
    painter.fillRect(tab_widget.m_page_column->rect(), Theme::chrome(tab_widget).sidebar);
    if (shows_split)
        m_splits->paint_focus(painter, *tab_widget.m_page_column);
}

// NB: The page card's margin parts the sidebar from the page. Only the sidebar that slides out over the page has an
//     edge of its own there.
QColor ElytraSidebarChrome::page_edge_divider(QColor divider) const
{
    if (is_elytra_layout() && !m_tab_widget.m_vertical_tabs_hover_expanded)
        divider.setAlpha(0);
    return divider;
}

// The sidebar's footer holds only the space switcher, which leaves the feedback button to the Help menu. So does the
// header of a mini window.
void ElytraSidebarChrome::update_toolbar()
{
    m_tab_widget.m_toolbar->set_feedback_button_allowed(!is_elytra_layout() && !m_is_mini_window);
    if (on_toolbar_laid_out)
        on_toolbar_laid_out();
}

// The footer holds only the space switcher, so the all-tabs button is hidden. Its shortcut and menu item still show the
// list.
bool ElytraSidebarChrome::shows_all_tabs_button() const
{
    return m_tab_widget.m_show_all_tabs_button && !is_elytra_layout();
}

bool ElytraSidebarChrome::toggle_starts_top_row() const
{
    return is_elytra_layout() && m_tab_widget.m_show_sidebar_button;
}

int ElytraSidebarChrome::top_row_toggle_width() const
{
    if (!toggle_starts_top_row())
        return 0;
    return metrics().toggle_button_size - toggle_icon_padding() + metrics().all_tabs_button_leading_gap;
}

// The sidebar's toggle starts the top row, beside the traffic lights, as in Arc.
void ElytraSidebarChrome::place_toggle_in_top_row(QBoxLayout& top_row_layout, QWidget& toggle_button, int& ladybird_leading_room)
{
    if (!toggle_starts_top_row())
        return;
    auto focus_ring_room = metrics().ladybird_button_focus_ring_room;
    top_row_layout.addSpacing(max(0, ladybird_leading_room + focus_ring_room - toggle_icon_padding()));
    top_row_layout.addWidget(&toggle_button, 0, Qt::AlignVCenter);
    ladybird_leading_room = metrics().all_tabs_button_leading_gap - focus_ring_room;
}

// The footer keeps the same inset at both ends, so the space switcher is centered in it. Favorites take the bookmarks
// button's place.
void ElytraSidebarChrome::place_footer(QWidget& bookmarks_button)
{
    if (!is_elytra_layout())
        return;
    m_tab_widget.m_toolbar->set_sidebar_footer_leading_room(metrics().sidebar_content_inset - metrics().expanded_sidebar_side_margin);
    bookmarks_button.hide();
}

}
