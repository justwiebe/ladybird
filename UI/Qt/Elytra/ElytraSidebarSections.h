/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibWebView/SidebarStore.h>
#include <UI/Qt/PlainText.h>
#include <UI/Qt/TabBar.h>

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>

class QContextMenuEvent;
class QMouseEvent;
class QPainter;

namespace Ladybird {

class ElytraSplits;
class Tab;

// Where a tab dragged within the Elytra layout's sidebar lands: among the Favorites, among the pinned items at their
// top level or in a folder, or among the Today tabs below the divider. The index is the tab's place there, counting the
// dragged tab in its old place if it stays in the same location.
struct SidebarDropTarget {
    enum class Section : u8 {
        Favorites,
        Pinned,
        Today,
    };

    bool operator==(SidebarDropTarget const&) const = default;

    Section section { Section::Today };
    Optional<WebView::SidebarItemId> parent_folder_id;
    size_t index { 0 };
};

// The Elytra layout's sections of the tab bar. In the open sidebar, they show the Favorites as a grid of tiles, then the
// pinned items with their folders, then a divider with Today's tabs below it. The store gives the folders, and each tab
// names its item.
//
// NB: The tab bar owns this, and calls into it from its hooks (marked "Elytra:"), as the sections take the place of its
//     own layout of the pinned and unpinned tabs.
class ElytraSidebarSections final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSidebarSections(TabBar&);

    void set_store(WebView::SidebarStore const*);
    // The space whose pinned items the sidebar shows.
    void set_space_id(WebView::SidebarSpaceId);
    // The store or the tabs' items changed.
    void items_changed();
    bool is_shown() const;
    // Where the tab's tile, row, or segment of a split's row is in the tab bar.
    QRect rect_of_tab(int index) const { return m_tab_bar.visual_tab_rect(index); }
    // Where the segment that a pinned tab has in its split's row is.
    Optional<QRect> segment_rect_of_pinned_tab(int index) const;
    // The segment's close button, which shows while the segment is hovered.
    QRect close_button_rect_of_pinned_segment(int index) const;

    Function<void(Tab&, SidebarDropTarget)> on_tab_dropped;
    Function<void(WebView::SidebarItemId)> on_folder_toggled;
    Function<void(WebView::SidebarItemId, QPoint global_position)> on_folder_context_menu;
    Function<void(QPoint global_position)> on_divider_context_menu;
    Function<void()> on_clear_today_tabs;
    Function<void(Tab&)> on_back_to_pinned_url;
    Function<void(Tab&)> on_close_tab;
    // Whether a pinned tab has left the site it was pinned at, so that its row offers to go back.
    Function<bool(Tab const&)> tab_is_away_from_pinned_site;
    // The panes of each split of the window, in order, which share a row among Today's tabs. A pinned tab that is a pane
    // has a segment there besides its own tile or row.
    Function<Vector<Vector<Tab*>>()> splits_in_strip;
    // NB: A private window has no store, and shows its sections only while it has a split to show a row for.
    Function<bool()> window_has_splits;

    // Hooks for the tab bar. Each does nothing, or answers nothing, unless the sections are shown.
    void invalidate();
    Optional<int> favorites_count() const;
    Optional<QRect> tab_rect(int index, TabBar::PinnedRegion const&) const;
    Optional<int> tab_index_at(QPoint, TabBar::PinnedRegion const&) const;
    // The height of everything below the Favorites' tiles.
    Optional<int> content_height() const;
    bool ensure_tab_visible(int index, TabBar::PinnedRegion const&);
    Optional<ToolTipContent> tooltip_at(int hovered_tab, QPoint) const;
    void paint(QPainter&, QRect const& clip);
    // The cards of the splits' rows, which lie under their segments.
    void paint_split_rows(QPainter&, QRect const& clip) const;
    // A segment of a split's row is narrow, so it only shows its close button while it is hovered.
    bool shows_close_button(int index) const;
    bool handle_context_menu(QContextMenuEvent const&);
    bool handle_press(QMouseEvent&);
    void update_hover(QPoint);
    bool handle_drop(QMouseEvent&);
    // A tab dragged over the page can open beside it (see ElytraSplits). Returns whether it is over the page.
    bool drag_tab_over_page(Tab&, QPoint);
    void end_page_drag();
    Optional<int> drop_slot_at(QPoint) const;
    bool update_drop_preview(QPoint);
    void hide_drop_marker();
    void forget_drop_target()
    {
        m_drop_target = {};
        m_split_target = {};
    }
    // A Favorite or pinned item lives in every window's sidebar, so a drag keeps it in this one.
    bool keeps_dragged_tab(Tab const&) const;
    // The segment that a pinned tab is dragged by, if it isn't dragged by its tile or row.
    Optional<QRect> dragged_segment_rect(int index) const;
    // A tab in a collapsed folder has no place, so neither do its buttons.
    void hide_buttons_of_tab_without_place(int index);

private:
    struct Row {
        enum class Kind : u8 {
            Tab,
            Folder,
        };
        Kind kind { Kind::Tab };
        int tab_index { -1 };
        WebView::SidebarItemId item_id { 0 };
        Optional<WebView::SidebarItemId> parent_folder_id;
        size_t depth { 0 };
        int top { 0 };
        bool is_collapsed { false };
    };
    // The Favorites' tiles, which the pinned region holds, then one row for each pinned tab and folder that shows, the
    // divider, and the Today tabs. The tops are where they are before scrolling.
    struct TodayRow {
        // The first of the row's Today tabs. A split of only pinned tabs has none, and comes before every Today tab.
        int first_tab { 0 };
        // The row's tab, or the panes of its split, in order.
        Vector<int> tabs;
    };
    struct Sections {
        int favorites_count { 0 };
        int pinned_end { 0 };
        Vector<Row> pinned_rows;
        int divider_top { 0 };
        int today_top { 0 };
        Vector<TodayRow> today_rows;
        int content_height { 0 };
    };

    Sections const& sections() const;
    Optional<Row const&> row_of_tab(int index) const;
    Optional<size_t> today_row_of_tab(int index) const;
    Optional<size_t> today_row_at(QPoint) const;
    // The tab whose row or segment below the divider is at the position.
    Optional<int> today_tab_at(QPoint) const;
    QRect today_row_rect(size_t row) const;
    QRect segment_rect(size_t row, size_t place) const;
    void move_in_strip(Tab const&, SidebarDropTarget const&);
    bool reorders_tabs_itself(Tab const&, SidebarDropTarget const&);
    QRect row_rect(Row const&) const;
    QRect divider_rect() const;
    QRect clear_button_rect() const;
    QRect back_button_rect(int index) const;
    Optional<Row const&> folder_at(QPoint) const;
    Optional<SidebarDropTarget> drop_target_at(QPoint, bool incoming) const;
    // The tab that the dragged tab would share a split with, dropped on the middle of its row.
    struct SplitTarget {
        bool operator==(SplitTarget const&) const = default;

        QPointer<Tab> tab;
        // The tile or row that takes the dragged tab.
        QRect rect;
        bool is_tile { false };
    };
    Optional<SplitTarget> split_target_at(QPoint) const;
    void paint_split_target(QPainter&) const;
    void paint_pinned_segments(QPainter&) const;
    void paint_split_marks(QPainter&) const;
    void paint_drop_marker(QPainter&);
    Tab* tab(int index) const;
    ElytraSplits* splits() const;

    TabBar& m_tab_bar;
    WebView::SidebarStore const* m_store { nullptr };
    WebView::SidebarSpaceId m_space_id { WebView::DEFAULT_SIDEBAR_SPACE_ID };
    mutable Optional<Sections> m_sections;
    Optional<SidebarDropTarget> m_drop_target;
    Optional<SplitTarget> m_split_target;
    // The pinned tabs whose segments the pointer is over, and was pressed on, and whose segment's close button it was.
    QPointer<Tab> m_hovered_segment;
    QPointer<Tab> m_pressed_segment;
    QPointer<Tab> m_pressed_close_button;
    Optional<WebView::SidebarItemId> m_hovered_folder;
    bool m_clear_button_hovered { false };
};

}
