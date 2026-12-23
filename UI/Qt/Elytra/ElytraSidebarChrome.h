/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <LibWebView/Settings.h>

#include <QColor>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>

class QBoxLayout;
class QEvent;
class QWidget;

namespace Ladybird {

class ElytraEdgeWatcher;
class ElytraSidebarShadow;
class ElytraSplits;
class TabWidget;

// The Elytra layout's parts of the tab widget's chrome. The page is an inset card with rounded corners, and the
// sidebar is never a rail: it is open, docked beside the page, or hidden, and then it slides out over the page when the
// pointer reaches the window's edge on its side. Either way, it holds what the open sidebar does. Its toggle starts its
// top row, and its footer holds only the space switcher.
//
// NB: The tab widget owns this, and calls into it from its hooks (marked "Elytra:").
class ElytraSidebarChrome final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSidebarChrome(TabWidget&);
    virtual ~ElytraSidebarChrome() override;

    void set_sidebar_layout(WebView::SidebarLayout);
    // A mini window has neither a sidebar nor a tab strip, whatever the layout: its toolbar is its header, above the page.
    void set_mini_window();
    bool is_mini_window() const { return m_is_mini_window; }
    // As the toolbar's row is laid out anew.
    Function<void()> on_toolbar_laid_out;
    // The Elytra layout is a preset of everything in the sidebar, which the settings make sure of. Until they all reach
    // the tab widget, it is the layout that they make.
    bool is_elytra_layout() const;
    bool sidebar_is_hidden() const;
    // The window's splits show several pages in place of the page card.
    void set_splits(ElytraSplits&);
    // Brings the hidden sidebar out over the page, as for its address field to take the keyboard.
    void reveal_hidden_sidebar();

    // Hooks for the tab widget.
    // As the layout is rebuilt: the sidebar is kept open and hidden instead of collapsed, or, in another layout, taken
    // back as it was, collapsed where it was hidden.
    void sync_state();
    // Collapsing the sidebar hides it. Returns whether the Elytra layout took the change.
    bool set_vertical_tabs_expanded(bool expanded);
    Optional<bool> can_expand_on_hover() const;
    // The hidden sidebar starts to slide out from beyond the window's edge, so the edge that slides it out keeps it there
    // meanwhile.
    bool pointer_is_at_hidden_sidebar_edge() const;
    // The sidebar that slid out stays while something in it is in use: a menu or panel it opened, or its address field.
    bool sidebar_is_held_out() const;
    // Whether the hidden sidebar is out over the page there.
    bool sidebar_covers(QPoint global_position) const;
    Optional<int> hidden_sidebar_width() const;
    Optional<QRect> hidden_sidebar_rect(int width) const;
    Optional<int> hidden_sidebar_overlap() const;
    void update_edge_watcher_and_window_controls();
    void update_sidebar_shadow();
    void update_page_card();
    qreal page_corner_radius() const;
    void paint_page_card_margin(QObject* watched, QEvent*);
    QColor page_edge_divider(QColor divider) const;
    void update_toolbar();
    bool shows_all_tabs_button() const;
    // The room that the toggle takes in the sidebar's top row.
    int top_row_toggle_width() const;
    void place_toggle_in_top_row(QBoxLayout&, QWidget& toggle_button, int& ladybird_leading_room);
    void place_footer(QWidget& bookmarks_button);

private:
    friend class ElytraEdgeWatcher;

    bool toggle_starts_top_row() const;
    void set_sidebar_hidden(bool);
    QRect edge_trigger_rect() const;
    void pointer_moved_while_sidebar_is_hidden(QPoint global_position);

    TabWidget& m_tab_widget;
    QPointer<ElytraSplits> m_splits;
    // While the sidebar is hidden, the pointer at the window's edge slides it out over the page.
    ElytraEdgeWatcher* m_edge_watcher { nullptr };
    ElytraSidebarShadow* m_shadow { nullptr };

    WebView::SidebarLayout m_sidebar_layout { WebView::SidebarLayout::Classic };
    // The sidebar is open, and docked beside the page unless it is hidden. Then, it slides out over the page as the hover
    // expansion of the other layouts' rail.
    bool m_is_active { false };
    bool m_is_mini_window { false };
    bool m_sidebar_hidden { false };
    bool m_native_window_controls_hidden { false };
};

}
