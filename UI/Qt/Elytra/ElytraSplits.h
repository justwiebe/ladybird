/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/Types.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Forward.h>

#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QRect>

class QAction;
class QMenu;
class QPainter;
class QPixmap;

namespace Ladybird {

class BrowserWindow;
class ElytraSplitDivider;
class RemoteView;
class ElytraSplitDraggedCard;
class ElytraSplitDropZone;
class Tab;

// The lengths of the panes of a split that share a length, along with the gaps between them. No pane is shorter than the
// minimum, unless they all are as there is no room for it.
Vector<int> elytra_pane_lengths(int length, ReadonlySpan<i64> shares, int gap, int minimum);

// The splits of a window of the Elytra layout: two to four tabs whose pages show together, side by side or stacked.
//
// The panes of a split are ordinary tabs of the window's tab strip, next to each other there, and the window's current
// tab is the pane with the focus. So the toolbar, the commands, the session and the extensions, which all know one
// current tab, act on that pane and need to know nothing of splits. The panes stay in the window's stack of pages too,
// which this places them in while their split shows. Each pane has a page host of its own, as a Peek does.
//
// A Favorite or pinned tab that is a pane keeps its place among the pinned tabs, in the strip as in the sidebar, and
// its item knows nothing of the split. So only the panes that aren't pinned are next to each other in the strip. A
// Favorite shows in every space, but its split only does in the space of the other panes, if they have one.
class ElytraSplits final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    static constexpr size_t MAXIMUM_PANE_COUNT = 4;
    static constexpr int PANE_GAP = 8;
    static constexpr qreal PANE_RADIUS = 8;
    static constexpr int MINIMUM_PANE_WIDTH = 240;
    static constexpr int MINIMUM_PANE_HEIGHT = 160;

    explicit ElytraSplits(BrowserWindow&);
    virtual ~ElytraSplits() override;

    // Only the Elytra layout has splits, in private windows too.
    bool is_available() const;
    bool has_splits() const { return !m_splits.is_empty(); }
    // NB: A Favorite is in no split while the window shows another space than that of the split's other panes.
    bool is_in_split(Tab const&) const;
    bool are_in_same_split(Tab const&, Tab const&) const;
    // The panes of the tab's split, in order, or none if it is in no split.
    Vector<Tab*> panes_of(Tab const&) const;
    // The panes of each split whose panes are all in the tab strip. The sidebar has a row for each.
    Vector<Vector<Tab*>> splits_in_strip() const;
    bool is_stacked(Tab const&) const;
    // Whether the tab's page shows, as the current tab or as another pane of its split.
    bool shows_page_of(Tab const&) const;

    enum class Side : u8 {
        Before,
        After,
    };
    bool can_add_pane_to(Tab const&) const;
    bool can_split(Tab const& tab, Tab const& other) const;
    // Shows the other tab beside the tab, and gives it the focus. A tab that is in another split leaves it.
    bool split(Tab& tab, Tab& other, Side = Side::After);
    // The other tab goes to the start or the end of the tab's split.
    bool split_at_edge(Tab& tab, Tab& other, Side);
    // Every pane becomes a tab of its own again.
    void separate(Tab&);
    // The splits of only pinned tabs have a row among Today's tabs, which Clear takes away.
    bool has_split_of_only_pinned_tabs() const;
    void separate_splits_of_only_pinned_tabs();
    void set_stacked(Tab&, bool);
    void focus_neighboring_pane(int direction);
    // Opens the Command Bar to choose what shows in a new pane beside the current tab.
    void choose_new_pane();

    static QKeySequence new_pane_shortcut();
    static QKeySequence next_pane_shortcut();
    static QKeySequence previous_pane_shortcut();

    void add_to_tab_context_menu(Tab&, QMenu&, QAction* before);

    // Hooks for the window, its sidebar and its chrome.
    void did_take_up_layout();
    void restore_from_sidebar_store();
    // Whether the page host of the window shows the tab's page.
    bool window_shows_page_of(Tab*) const;
    // A tab that closes or leaves the window leaves its split, and another pane takes over from the current one.
    void will_let_go_of(Tab&);
    void did_replace_tab(Tab& old_tab, Tab& new_tab);
    // A new tab opens after the split it was opened from, rather than among its panes.
    int insertion_index_outside_splits(int index) const;
    // Puts the panes of each split next to each other again, once whatever moved them is done.
    void settle_soon();
    void update_shown();
    bool shows_split() const { return m_shows_split; }
    void paint_focus(QPainter&, QWidget const& page_column) const;

    // Open Link in Split View: the link opens as one in a new tab does, and the new tab's navigation is taken as it
    // arrives from the Hub. Returns whether it was.
    void open_link_beside(u64 source_view_id, URL::URL const&, Function<void()> const& open_link_in_new_tab);
    bool can_open_link_beside(u64 source_view_id) const;
    bool take_navigation(Optional<u64> source_view_id, Web::HTML::PreparedNavigationDescriptor&);

    // Dragging a tab from the sidebar over the page: its left and right halves take the tab as a pane.
    bool update_page_drag(Tab& dragged_tab, QPoint global_position, QPixmap const& card, QPoint card_hot_spot);
    bool drop_on_page(Tab& dragged_tab, QPoint global_position);
    void end_page_drag();

    // For the dividers.
    void begin_divider_drag();
    void drag_divider(size_t index, int offset);
    void end_divider_drag();
    void even_out_shown_panes();

private:
    struct Pane {
        QPointer<Tab> tab;
        i64 share { 0 };
    };
    struct Split {
        i64 id { 0 };
        Vector<Pane> panes;
        bool is_stacked { false };

        bool contains(Tab const&) const;
    };

    virtual bool eventFilter(QObject*, QEvent*) override;

    Split* split_of(Tab const&);
    Split const* split_of(Tab const& tab) const { return const_cast<ElytraSplits*>(this)->split_of(tab); }
    bool is_in_strip(Split const&) const;
    // The tab's split, unless the tab is in the strip without all of the other panes.
    Split const* whole_split_of(Tab const&) const;
    // The tab that the tab strip has selected, which is the window's current tab once the window has heard of it.
    Tab* selected_tab() const;
    Split* split_to_show();
    bool insert_pane(Tab& tab, Tab& other, Optional<size_t> index);
    void remove_pane(Tab&);
    void release_pane(Tab&);
    void dissolve(size_t index);
    void settle();
    void remove_panes_of_other_spaces(Split const&, Vector<Tab*>& leaving) const;
    void gather(Split&);
    void place_shown_panes();
    void give_page_host_of_its_own(Tab&);
    void persist(Split const&);
    void forget(Tab&);
    bool is_persistent() const;
    void focus_pane(Tab&);
    void focus_did_change(QWidget*);
    Tab* drop_partner_for(Tab& dragged_tab) const;
    Tab* tab_of_view(u64 view_id) const;
    Optional<Side> drop_side_at(QPoint global_position) const;

    BrowserWindow& m_window;
    Vector<Split> m_splits;
    i64 m_last_private_split_id { 0 };
    bool m_restored { false };
    bool m_settle_is_pending { false };
    bool m_is_gathering { false };
    bool m_is_updating { false };
    bool m_shows_split { false };
    bool m_released_pane { false };
    QPointer<Tab> m_last_moved_tab;
    Vector<ElytraSplitDivider*> m_dividers;
    Vector<int> m_lengths_before_drag;
    ElytraSplitDropZone* m_drop_zone { nullptr };
    ElytraSplitDraggedCard* m_dragged_card { nullptr };
    struct ExpectedLink {
        u64 source_view_id { 0 };
        URL::URL url;
    };
    Optional<ExpectedLink> m_expected_link;
};

void add_open_link_in_split_view_action(QMenu&, RemoteView const&, URL::URL const&, Function<void()> open_link_in_new_tab);

}
