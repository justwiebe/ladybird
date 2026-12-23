/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/AnyOf.h>
#include <AK/HashMap.h>
#include <AK/QuickSort.h>
#include <AK/ScopeGuard.h>
#include <AK/TemporaryChange.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BackgroundTabLoader.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Elytra/ElytraCommandBar.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSidebarSections.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/HiddenPageSizing.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/PageHost.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WheelInput.h>

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QWheelEvent>

#if defined(AK_OS_MACOS)
#    include <UI/Qt/MacWindow.h>
#endif

namespace Ladybird {

// The shares of a split's panes add up to this.
static constexpr i64 TOTAL_SHARE = 10000;
static constexpr qreal FOCUS_OUTLINE_WIDTH = 2;
static constexpr qreal FOCUS_OUTLINE_OPACITY = 0.7;

Vector<int> elytra_pane_lengths(int length, ReadonlySpan<i64> shares, int gap, int minimum)
{
    Vector<int> lengths;
    if (shares.is_empty())
        return lengths;
    auto count = static_cast<int>(shares.size());
    auto available = max(0, length - (gap * (count - 1)));
    minimum = min(minimum, available / count);

    // The panes that would be too short take the minimum, and the others share the rest.
    lengths.resize(shares.size());
    Vector<bool> has_minimum;
    has_minimum.resize(shares.size());
    for (;;) {
        i64 shared_length = available;
        i64 total_share = 0;
        for (size_t i = 0; i < shares.size(); ++i) {
            if (has_minimum[i])
                shared_length -= minimum;
            else
                total_share += max<i64>(shares[i], 1);
        }
        auto found_short_pane = false;
        auto rest = shared_length;
        Optional<size_t> last;
        for (size_t i = 0; i < shares.size(); ++i) {
            if (has_minimum[i]) {
                lengths[i] = minimum;
                continue;
            }
            lengths[i] = static_cast<int>(shared_length * max<i64>(shares[i], 1) / total_share);
            if (lengths[i] < minimum) {
                has_minimum[i] = true;
                found_short_pane = true;
                break;
            }
            rest -= lengths[i];
            last = i;
        }
        if (found_short_pane)
            continue;
        // What rounding leaves goes to the last pane that has no fixed length.
        if (last.has_value())
            lengths[*last] += static_cast<int>(rest);
        return lengths;
    }
}

// The gap between two panes, which resizes them as it's dragged. A double click makes all of them equally large.
class ElytraSplitDivider final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    ElytraSplitDivider(QWidget& parent, ElytraSplits& splits, size_t index)
        : QWidget(&parent)
        , m_splits(splits)
        , m_index(index)
    {
        setObjectName("LadybirdElytraSplitDivider");
        setAccessibleName("Split Divider");
        hide();
    }

    void set_stacked(bool is_stacked)
    {
        m_is_stacked = is_stacked;
        setCursor(is_stacked ? Qt::SplitVCursor : Qt::SplitHCursor);
    }

private:
    int position_of(QMouseEvent const& event) const
    {
        auto position = event.globalPosition().toPoint();
        return m_is_stacked ? position.y() : position.x();
    }

    virtual void mousePressEvent(QMouseEvent* event) override
    {
        event->accept();
        if (event->button() != Qt::LeftButton)
            return;
        m_drag_start = position_of(*event);
        m_splits.begin_divider_drag();
    }

    virtual void mouseMoveEvent(QMouseEvent* event) override
    {
        event->accept();
        if (m_drag_start.has_value())
            m_splits.drag_divider(m_index, position_of(*event) - *m_drag_start);
    }

    virtual void mouseReleaseEvent(QMouseEvent* event) override
    {
        event->accept();
        if (event->button() == Qt::LeftButton && exchange(m_drag_start, {}).has_value())
            m_splits.end_divider_drag();
    }

    virtual void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        event->accept();
        if (event->button() == Qt::LeftButton)
            m_splits.even_out_shown_panes();
    }

    ElytraSplits& m_splits;
    size_t m_index { 0 };
    bool m_is_stacked { false };
    Optional<int> m_drag_start;
};

bool ElytraSplits::Split::contains(Tab const& tab) const
{
    return any_of(panes, [&](auto const& pane) { return pane.tab == &tab; });
}

ElytraSplits::ElytraSplits(BrowserWindow& window)
    : QObject(&window)
    , m_window(window)
{
    auto& tab_widget = window.tab_widget();
    tab_widget.elytra_chrome().set_splits(*this);
    connect(&tab_widget, &TabWidget::current_tab_changed, this, [this] { update_shown(); });
    connect(&tab_widget, &TabWidget::tabs_changed, this, [this] { settle_soon(); });
    // NB: The tab widget moved the tab before this, as it connected first.
    connect(tab_widget.tab_bar(), &QTabBar::tabMoved, this, [this](int, int to) {
        if (m_is_gathering)
            return;
        m_last_moved_tab = m_window.tab_at(to);
        settle_soon();
    });
    tab_widget.m_stacked_widget->installEventFilter(this);
    auto& sections = tab_widget.tab_bar()->elytra_sections();
    sections.splits_in_strip = [this] { return splits_in_strip(); };
    sections.window_has_splits = [this] { return is_available() && has_splits(); };
    connect(&window.fullscreen_mode(), &FullscreenMode::on_exit_fullscreen, this, [this] { update_shown(); });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { focus_did_change(now); });

    auto add_shortcut = [&](QKeySequence const& sequence, Function<void()> run) {
        auto* shortcut = new QShortcut(sequence, &window);
        connect(shortcut, &QShortcut::activated, this, [this, run = AK::move(run)] {
            if (is_available())
                run();
        });
    };
    add_shortcut(new_pane_shortcut(), [this] { choose_new_pane(); });
    add_shortcut(next_pane_shortcut(), [this] { focus_neighboring_pane(1); });
    add_shortcut(previous_pane_shortcut(), [this] { focus_neighboring_pane(-1); });
}

ElytraSplits::~ElytraSplits() = default;

// NB: Arc's shortcut for a new split, Command+Shift+=, is that of Zoom In on many keyboards.
QKeySequence ElytraSplits::new_pane_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backslash);
}

QKeySequence ElytraSplits::next_pane_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Backslash);
}

QKeySequence ElytraSplits::previous_pane_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Backslash);
}

// NB: A popup has no tab strip to hold the panes.
bool ElytraSplits::is_available() const
{
    return m_window.m_is_popup_window == BrowserWindow::IsPopupWindow::No && m_window.tab_widget().elytra_chrome().is_elytra_layout();
}

// NB: A private window's session is apart from the one that the sidebar store keeps the keys of.
bool ElytraSplits::is_persistent() const
{
    return m_window.elytra_sidebar().is_active();
}

ElytraSplits::Split* ElytraSplits::split_of(Tab const& tab)
{
    for (auto& split : m_splits) {
        if (split.contains(tab))
            return &split;
    }
    return nullptr;
}

bool ElytraSplits::is_in_strip(Split const& split) const
{
    return split.panes.size() >= 2 && all_of(split.panes, [&](auto const& pane) { return pane.tab && m_window.tab_index(pane.tab) >= 0; });
}

ElytraSplits::Split const* ElytraSplits::whole_split_of(Tab const& tab) const
{
    auto const* split = split_of(tab);
    if (split && m_window.tab_index(const_cast<Tab*>(&tab)) >= 0 && !is_in_strip(*split))
        return nullptr;
    return split;
}

Tab* ElytraSplits::selected_tab() const
{
    auto& tab_widget = m_window.tab_widget();
    auto index = tab_widget.current_index();
    return index >= 0 && index < tab_widget.count() ? tab_widget.tab(index) : nullptr;
}

// NB: A page in full screen has the window to itself.
ElytraSplits::Split* ElytraSplits::split_to_show()
{
    auto* tab = selected_tab();
    if (!tab || !is_available() || m_window.fullscreen_mode().is_api_fullscreen())
        return nullptr;
    auto* split = split_of(*tab);
    // NB: The panes of a split are out of the strip for a moment as the window goes to another space.
    return split && is_in_strip(*split) ? split : nullptr;
}

bool ElytraSplits::is_in_split(Tab const& tab) const
{
    return whole_split_of(tab);
}

bool ElytraSplits::are_in_same_split(Tab const& tab, Tab const& other) const
{
    auto const* split = whole_split_of(tab);
    return split && split->contains(other);
}

Vector<Vector<Tab*>> ElytraSplits::splits_in_strip() const
{
    Vector<Vector<Tab*>> splits;
    for (auto const& split : m_splits) {
        if (is_in_strip(split))
            splits.append(panes_of(*split.panes.first().tab));
    }
    return splits;
}

Vector<Tab*> ElytraSplits::panes_of(Tab const& tab) const
{
    Vector<Tab*> tabs;
    if (auto const* split = whole_split_of(tab)) {
        for (auto const& pane : split->panes) {
            if (pane.tab)
                tabs.append(pane.tab);
        }
    }
    return tabs;
}

bool ElytraSplits::is_stacked(Tab const& tab) const
{
    auto const* split = whole_split_of(tab);
    return split && split->is_stacked;
}

bool ElytraSplits::shows_page_of(Tab const& tab) const
{
    auto const* selected = selected_tab();
    return selected == &tab || (selected && !m_window.fullscreen_mode().is_api_fullscreen() && are_in_same_split(*selected, tab));
}

bool ElytraSplits::can_add_pane_to(Tab const& tab) const
{
    if (!is_available() || m_window.tab_index(const_cast<Tab*>(&tab)) < 0)
        return false;
    auto const* split = whole_split_of(tab);
    return !split || split->panes.size() < MAXIMUM_PANE_COUNT;
}

bool ElytraSplits::can_split(Tab const& tab, Tab const& other) const
{
    return &tab != &other && can_add_pane_to(tab) && m_window.tab_index(const_cast<Tab*>(&other)) >= 0 && !are_in_same_split(tab, other);
}

bool ElytraSplits::split(Tab& tab, Tab& other, Side side)
{
    size_t index = side == Side::After ? 1 : 0;
    if (auto const* split = split_of(tab))
        index += *split->panes.find_first_index_if([&](auto const& pane) { return pane.tab == &tab; });
    return insert_pane(tab, other, index);
}

bool ElytraSplits::split_at_edge(Tab& tab, Tab& other, Side side)
{
    return insert_pane(tab, other, side == Side::Before ? Optional<size_t> { 0 } : Optional<size_t> {});
}

bool ElytraSplits::insert_pane(Tab& tab, Tab& other, Optional<size_t> index)
{
    if (!can_split(tab, other))
        return false;
    remove_pane(other);
    // NB: A Favorite leaves the split it has in another space.
    if (!whole_split_of(tab))
        remove_pane(tab);

    auto* split = split_of(tab);
    if (!split) {
        auto id = is_persistent() ? Application::sidebar_store().new_split_id() : ++m_last_private_split_id;
        m_splits.append({ .id = id, .panes = { { .tab = &tab, .share = TOTAL_SHARE } }, .is_stacked = false });
        split = &m_splits.last();
    }
    // The new pane gets the size that the others have on average, which make room for it.
    auto count = static_cast<i64>(split->panes.size());
    for (auto& pane : split->panes)
        pane.share = pane.share * count / (count + 1);
    split->panes.insert(min(index.value_or(split->panes.size()), split->panes.size()), Pane { .tab = &other, .share = TOTAL_SHARE / (count + 1) });

    m_last_moved_tab = &tab;
    settle();
    m_window.activate_tab(m_window.tab_index(&other));
    update_shown();
    return true;
}

void ElytraSplits::remove_pane(Tab& tab)
{
    auto index = m_splits.find_first_index_if([&](auto const& split) { return split.contains(tab); });
    if (!index.has_value())
        return;
    auto& split = m_splits[*index];
    split.panes.remove_all_matching([&](auto const& pane) { return pane.tab == &tab; });
    release_pane(tab);
    if (split.panes.size() < 2)
        dissolve(*index);
    else
        persist(split);
    settle_soon();
}

void ElytraSplits::dissolve(size_t index)
{
    auto split = m_splits.take(index);
    for (auto& pane : split.panes) {
        if (pane.tab)
            release_pane(*pane.tab);
    }
}

// The page host of the window shows the tab's page again, as it does that of any tab.
void ElytraSplits::release_pane(Tab& tab)
{
    forget(tab);
    tab.set_stays_shown(false);
    tab.removeEventFilter(this);
    if (!tab.is_loaded())
        return;
    auto& view = tab.view();
    view.removeEventFilter(this);
    auto& tab_widget = m_window.tab_widget();
    // NB: The view keeps its pages as it moves. It joins the page host of the window, and leaves its own.
    tab_widget.m_page_host->add_view(view);
    view.leave_page_host_of_its_own();
    m_released_pane = true;
}

void ElytraSplits::separate(Tab& tab)
{
    auto index = m_splits.find_first_index_if([&](auto const& split) { return split.contains(tab); });
    if (!index.has_value())
        return;
    dissolve(*index);
    settle();
}

static bool has_only_pinned_tabs(Vector<Tab*> const& panes)
{
    return all_of(panes, [](auto const* tab) { return tab->is_pinned(); });
}

bool ElytraSplits::has_split_of_only_pinned_tabs() const
{
    return any_of(splits_in_strip(), has_only_pinned_tabs);
}

void ElytraSplits::separate_splits_of_only_pinned_tabs()
{
    for (auto const& panes : splits_in_strip()) {
        if (has_only_pinned_tabs(panes))
            separate(*panes.first());
    }
}

void ElytraSplits::set_stacked(Tab& tab, bool is_stacked)
{
    auto* split = split_of(tab);
    if (!split || split->is_stacked == is_stacked)
        return;
    split->is_stacked = is_stacked;
    persist(*split);
    update_shown();
}

void ElytraSplits::focus_neighboring_pane(int direction)
{
    auto* tab = m_window.current_tab();
    if (!tab)
        return;
    auto panes = panes_of(*tab);
    auto index = panes.find_first_index(tab);
    if (!index.has_value())
        return;
    auto count = static_cast<int>(panes.size());
    focus_pane(*panes[static_cast<size_t>((static_cast<int>(*index) + direction + count) % count)]);
}

void ElytraSplits::choose_new_pane()
{
    if (auto* tab = m_window.current_tab(); tab && can_add_pane_to(*tab))
        ElytraCommandBar::for_window(m_window).open(ElytraCommandBar::Purpose::NewPane);
}

void ElytraSplits::add_to_tab_context_menu(Tab& tab, QMenu& menu, QAction* before)
{
    QPointer<Tab> target_tab = &tab;
    auto* open_in_split_action = new QAction("Open in Split &View", &menu);
    connect(open_in_split_action, &QAction::triggered, this, [this, target_tab] {
        if (auto* current = m_window.current_tab(); target_tab && current)
            split(*current, *target_tab);
    });
    auto* separate_action = new QAction("&Separate Split", &menu);
    connect(separate_action, &QAction::triggered, this, [this, target_tab] {
        if (target_tab)
            separate(*target_tab);
    });
    auto* add_pane_action = new QAction("Add Split &Pane…", &menu);
    connect(add_pane_action, &QAction::triggered, this, [this] {
        // NB: The bar would close again as the menu gives the focus back.
        QTimer::singleShot(0, this, [this] { choose_new_pane(); });
    });
    menu.insertAction(before, open_in_split_action);
    menu.insertAction(before, add_pane_action);
    menu.insertAction(before, separate_action);

    connect(&menu, &QMenu::aboutToShow, this, [this, target_tab, open_in_split_action, add_pane_action, separate_action] {
        if (!target_tab)
            return;
        auto* current = m_window.current_tab();
        auto shares_split_with_current = current && are_in_same_split(*current, *target_tab);
        open_in_split_action->setVisible(is_available() && target_tab != current && !shares_split_with_current);
        open_in_split_action->setEnabled(current && can_split(*current, *target_tab));
        add_pane_action->setVisible(is_available() && target_tab == current);
        add_pane_action->setEnabled(current && can_add_pane_to(*current));
        separate_action->setVisible(is_available() && is_in_split(*target_tab));
    });
}

Tab* ElytraSplits::tab_of_view(u64 view_id) const
{
    for (int i = 0; i < m_window.tab_count(); ++i) {
        if (auto* tab = m_window.tab_at(i); tab && tab->is_loaded() && tab->view().view_id() == view_id)
            return tab;
    }
    return nullptr;
}

bool ElytraSplits::can_open_link_beside(u64 source_view_id) const
{
    auto* tab = tab_of_view(source_view_id);
    return tab && can_add_pane_to(*tab);
}

void ElytraSplits::open_link_beside(u64 source_view_id, URL::URL const& url, Function<void()> const& open_link_in_new_tab)
{
    m_expected_link = ExpectedLink { source_view_id, url };
    open_link_in_new_tab();
}

bool ElytraSplits::take_navigation(Optional<u64> source_view_id, Web::HTML::PreparedNavigationDescriptor& navigation)
{
    if (!m_expected_link.has_value() || source_view_id != m_expected_link->source_view_id || navigation.url != m_expected_link->url)
        return false;
    m_expected_link.clear();
    auto* source = tab_of_view(*source_view_id);
    if (!source || !can_add_pane_to(*source))
        return false;
    auto& tab = m_window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    split(*source, tab);
    tab.view().load(AK::move(navigation));
    return true;
}

void add_open_link_in_split_view_action(QMenu& menu, RemoteView const& view, URL::URL const& url, Function<void()> open_link_in_new_tab)
{
    auto view_id = view.view_id();
    // NB: The menu is a child of the view.
    QPointer<BrowserWindow> window = as_if<BrowserWindow>(menu.parentWidget()->window());
    if (!window || !WebView::is_url_handled_internally(url) || !window->elytra_splits().can_open_link_beside(view_id))
        return;
    add_menu_action(menu, "Open Link in Split View"sv, [window, view_id, url, open_link_in_new_tab = AK::move(open_link_in_new_tab)] {
        if (window)
            window->elytra_splits().open_link_beside(view_id, url, open_link_in_new_tab);
    });
}

// The splits of a window that leaves the Elytra layout come apart, for good.
void ElytraSplits::did_take_up_layout()
{
    if (!is_available()) {
        while (!m_splits.is_empty())
            dissolve(m_splits.size() - 1);
    }
    update_shown();
}

void ElytraSplits::restore_from_sidebar_store()
{
    if (m_restored || !is_persistent())
        return;
    m_restored = true;

    struct StoredPane {
        Tab* tab { nullptr };
        WebView::SidebarTabSplit split;
    };
    Vector<StoredPane> stored_panes;
    auto add_tab = [&](Tab* tab) {
        if (!tab || split_of(*tab) || !tab->session_tab_id().has_value())
            return;
        if (auto split = Application::sidebar_store().tab_split(*tab->session_tab_id()); split.has_value())
            stored_panes.append({ tab, *split });
    };
    for (int i = 0; i < m_window.tab_count(); ++i)
        add_tab(m_window.tab_at(i));
    for (auto* tab : m_window.elytra_spaces().hidden_tabs())
        add_tab(tab);
    quick_sort(stored_panes, [](auto const& a, auto const& b) {
        if (a.split.split_id != b.split.split_id)
            return a.split.split_id < b.split.split_id;
        return a.split.place < b.split.place;
    });

    for (auto const& stored : stored_panes) {
        if (m_splits.is_empty() || m_splits.last().id != stored.split.split_id || m_splits.last().panes.size() == MAXIMUM_PANE_COUNT)
            m_splits.append({ .id = stored.split.split_id, .panes = {}, .is_stacked = stored.split.is_stacked });
        m_splits.last().panes.append({ .tab = stored.tab, .share = max<i64>(stored.split.share, 1) });
    }
    settle();
}

bool ElytraSplits::window_shows_page_of(Tab* tab) const
{
    return !tab || !tab->is_loaded() || !split_of(*tab) || tab->view().page_host() == m_window.tab_widget().m_page_host.ptr();
}

void ElytraSplits::will_let_go_of(Tab& tab)
{
    if (!split_of(tab))
        return;
    // NB: The tab strip would select whichever tab follows.
    if (auto panes = panes_of(tab); !panes.is_empty() && &tab == selected_tab()) {
        auto index = *panes.find_first_index(&tab);
        focus_pane(*panes[index + 1 < panes.size() ? index + 1 : index - 1]);
    }
    remove_pane(tab);
    update_shown();
}

void ElytraSplits::did_replace_tab(Tab& old_tab, Tab& new_tab)
{
    auto* split = split_of(old_tab);
    if (!split)
        return;
    old_tab.set_stays_shown(false);
    old_tab.removeEventFilter(this);
    for (auto& pane : split->panes) {
        if (pane.tab == &old_tab)
            pane.tab = &new_tab;
    }
    settle_soon();
}

int ElytraSplits::insertion_index_outside_splits(int index) const
{
    // NB: The pinned panes aren't next to the others.
    while (index > m_window.pinned_tab_count() && index < m_window.tab_count() && are_in_same_split(*m_window.tab_at(index - 1), *m_window.tab_at(index)))
        ++index;
    return index;
}

void ElytraSplits::settle_soon()
{
    // NB: The sidebar hears of the split that a pane left last from here, too.
    if ((m_splits.is_empty() && !m_released_pane) || m_settle_is_pending)
        return;
    m_settle_is_pending = true;
    QTimer::singleShot(0, this, [this] { settle(); });
}

// A pinned tab stays in its space as the other panes move to another one, and so do they as it moves. So it leaves the
// split then. A Favorite belongs to every space.
void ElytraSplits::remove_panes_of_other_spaces(Split const& split, Vector<Tab*>& leaving) const
{
    if (!is_persistent())
        return;
    auto& spaces = m_window.elytra_spaces();
    Optional<WebView::SidebarSpaceId> space_of_split;
    for (auto takes_pinned_panes : { false, true }) {
        for (auto const& pane : split.panes) {
            if (pane.tab && pane.tab->is_pinned() == takes_pinned_panes && !space_of_split.has_value())
                space_of_split = spaces.space_of(*pane.tab);
        }
    }
    for (auto const& pane : split.panes) {
        if (!pane.tab || !pane.tab->is_pinned())
            continue;
        if (auto space_id = spaces.space_of(*pane.tab); space_id.has_value() && space_id != space_of_split)
            leaving.append(pane.tab);
    }
}

void ElytraSplits::settle()
{
    m_settle_is_pending = false;
    auto& spaces = m_window.elytra_spaces();
    for (auto& split : m_splits) {
        Vector<Tab*> leaving;
        for (auto const& pane : split.panes) {
            if (pane.tab && m_window.tab_index(pane.tab) < 0 && !spaces.tab_is_hidden(*pane.tab))
                leaving.append(pane.tab);
        }
        remove_panes_of_other_spaces(split, leaving);
        split.panes.remove_all_matching([&](auto const& pane) { return !pane.tab || leaving.contains_slow(pane.tab.data()); });
        for (auto* tab : leaving)
            release_pane(*tab);
    }
    for (size_t i = m_splits.size(); i > 0; --i) {
        if (m_splits[i - 1].panes.size() < 2)
            dissolve(i - 1);
    }
    for (auto& split : m_splits) {
        gather(split);
        persist(split);
    }
    m_last_moved_tab = nullptr;
    m_window.tab_widget().tab_bar()->elytra_sections().items_changed();
    update_shown();
}

// The panes that aren't pinned line up around the one that was moved, or else around the current tab, which stays where
// it is. The pinned ones stay in their places, before every other tab.
void ElytraSplits::gather(Split& split)
{
    // NB: The panes of a split in another space are out of the strip.
    if (!is_in_strip(split))
        return;
    Vector<Tab*> panes;
    for (auto const& pane : split.panes) {
        if (!pane.tab->is_pinned())
            panes.append(pane.tab);
    }
    auto index_of_pane = [&](Tab* tab) { return panes.find_first_index(tab); };
    auto anchor = index_of_pane(m_last_moved_tab);
    if (!anchor.has_value())
        anchor = index_of_pane(m_window.current_tab());

    TemporaryChange gathering { m_is_gathering, true };
    auto place_beside = [&](size_t pane, size_t neighbor, bool after) {
        auto from = m_window.tab_index(panes[pane]);
        auto beside = m_window.tab_index(panes[neighbor]);
        auto to = beside + (after ? 1 : -1);
        if (from < beside && after)
            --to;
        else if (from > beside && !after)
            ++to;
        if (from != to)
            m_window.move_tab(from, to);
    };
    for (auto pane = anchor.value_or(0); pane > 0; --pane)
        place_beside(pane - 1, pane, false);
    for (auto pane = anchor.value_or(0) + 1; pane < panes.size(); ++pane)
        place_beside(pane, pane - 1, true);
}

void ElytraSplits::persist(Split const& split)
{
    if (!is_persistent())
        return;
    auto& store = Application::sidebar_store();
    for (size_t place = 0; place < split.panes.size(); ++place) {
        auto const& pane = split.panes[place];
        if (!pane.tab || !pane.tab->session_tab_id().has_value())
            continue;
        store.set_tab_split(*pane.tab->session_tab_id(), WebView::SidebarTabSplit { .split_id = split.id, .place = static_cast<i64>(place), .share = pane.share, .is_stacked = split.is_stacked });
    }
}

// NB: Tabs that go away with their window aren't forgotten, so the store has its splits for when the window is restored.
void ElytraSplits::forget(Tab& tab)
{
    if (tab.session_tab_id().has_value() && m_window.m_is_private == WebView::IsPrivate::No)
        Application::sidebar_store().set_tab_split(*tab.session_tab_id(), {});
}

void ElytraSplits::give_page_host_of_its_own(Tab& tab)
{
    auto& view = tab.view();
    if (auto* page_host = view.page_host(); !page_host || page_host == m_window.tab_widget().m_page_host.ptr())
        view.show_in_page_host_of_its_own();
    tab.installEventFilter(this);
    view.installEventFilter(this);
}

// Shows the pages of the current tab's split, each in its place, or hands the stack of pages back to its own layout,
// which shows the current tab alone.
void ElytraSplits::update_shown()
{
    if (m_is_updating)
        return;
    auto* split = split_to_show();
    if (!split && !m_shows_split && m_splits.is_empty() && !exchange(m_released_pane, false))
        return;
    TemporaryChange updating { m_is_updating, true };

    auto& tab_widget = m_window.tab_widget();
    auto& stack = *tab_widget.m_stacked_widget;
    auto* selected = selected_tab();
    for (int i = 0; i < tab_widget.count(); ++i) {
        auto* tab = tab_widget.tab(i);
        auto is_shown = split && split->contains(*tab);
        tab->set_stays_shown(is_shown);
        if (!is_shown && tab != selected && !tab->isHidden())
            tab->hide();
    }

    m_shows_split = split != nullptr;
    stack.layout()->setEnabled(!m_shows_split);
#ifdef LADYBIRD_QT_USE_IOSURFACE_LAYER
    tab_widget.m_page_host->set_page_layer_hidden(m_shows_split || !window_shows_page_of(selected));
#endif

    if (split) {
        // A split shows whole, so the panes that wait to load do so too.
        Vector<QPointer<Tab>> tabs;
        for (auto const& pane : split->panes)
            tabs.append(pane.tab);
        for (auto& tab : tabs) {
            if (!tab->is_loaded()) {
                tab->ensure_loaded();
                Application::background_tab_loader().did_select_tab(*tab);
                // NB: A pinned tab has a close button once it has loaded.
                m_window.update_tab_close_button(*tab);
            }
            tab->clear_attention();
            give_page_host_of_its_own(*tab);
        }
        place_shown_panes();
        for (auto& tab : tabs) {
            if (tab->isHidden())
                tab->show();
        }
    } else {
        for (auto* divider : m_dividers)
            divider->hide();
        stack.layout()->setGeometry(stack.rect());
        if (selected && selected->is_loaded()) {
#ifdef LADYBIRD_QT_USE_IOSURFACE_LAYER
            if (split_of(*selected) && selected->view().page_host())
                selected->view().page_host()->set_corner_radius(tab_widget.elytra_chrome().page_corner_radius());
#endif
            tab_widget.show_page_of(window_shows_page_of(selected) ? selected : nullptr);
        }
    }
    tab_widget.page_column().update();
    m_window.reposition_page_cards();
}

void ElytraSplits::place_shown_panes()
{
    auto* split = split_to_show();
    if (!split || !m_shows_split)
        return;
    auto& tab_widget = m_window.tab_widget();
    auto& stack = *tab_widget.m_stacked_widget;
    // The panes are cards with room around them even where a page alone would fill the window.
    auto inset = tab_widget.elytra_chrome().page_corner_radius() > 0 ? 0 : PANE_GAP;
    auto area = stack.rect().adjusted(inset, inset, -inset, -inset);

    Vector<i64> shares;
    for (auto const& pane : split->panes)
        shares.append(pane.share);
    auto is_stacked = split->is_stacked;
    auto lengths = elytra_pane_lengths(is_stacked ? area.height() : area.width(), shares, PANE_GAP, is_stacked ? MINIMUM_PANE_HEIGHT : MINIMUM_PANE_WIDTH);
    auto rect_at = [&](int offset, int length) {
        return is_stacked ? QRect(area.left(), area.top() + offset, area.width(), length) : QRect(area.left() + offset, area.top(), length, area.height());
    };

    while (m_dividers.size() + 1 < split->panes.size())
        m_dividers.append(new ElytraSplitDivider(stack, *this, m_dividers.size()));
    auto offset = 0;
    for (size_t i = 0; i < split->panes.size(); ++i) {
        auto& tab = *split->panes[i].tab;
        tab.setGeometry(rect_at(offset, lengths[i]));
        // NB: A hidden page lays out only once it's shown, and leaves its native view behind, which would undo this.
        if (tab.isHidden())
            size_hidden_page_like(tab, tab);
#ifdef LADYBIRD_QT_USE_IOSURFACE_LAYER
        tab.view().page_host()->set_corner_radius(PANE_RADIUS);
#endif
        offset += lengths[i];
        if (i + 1 < split->panes.size()) {
            m_dividers[i]->set_stacked(is_stacked);
            m_dividers[i]->setGeometry(rect_at(offset, PANE_GAP));
            m_dividers[i]->show();
            m_dividers[i]->raise();
        }
        offset += PANE_GAP;
    }
    for (size_t i = split->panes.size() - 1; i < m_dividers.size(); ++i)
        m_dividers[i]->hide();
    tab_widget.page_column().update();
}

// The pane with the focus has an outline, in the gap around it.
void ElytraSplits::paint_focus(QPainter& painter, QWidget const& page_column) const
{
    auto const* tab = selected_tab();
    if (!m_shows_split || !tab)
        return;
    auto rect = QRectF(QRect(tab->mapTo(&page_column, QPoint(0, 0)), tab->size()));
    auto reach = FOCUS_OUTLINE_WIDTH / 2;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(Theme::accent(), FOCUS_OUTLINE_WIDTH));
    painter.setOpacity(FOCUS_OUTLINE_OPACITY);
#if defined(AK_OS_MACOS)
    painter.drawRoundedRect(rect.adjusted(-reach, -reach, reach, reach), PANE_RADIUS + reach, PANE_RADIUS + reach);
#else
    // NB: Only macOS rounds the page's corners.
    painter.drawRect(rect.adjusted(-reach, -reach, reach, reach));
#endif
    painter.restore();
}

void ElytraSplits::focus_pane(Tab& tab)
{
    if (auto index = m_window.tab_index(&tab); index >= 0)
        m_window.activate_tab(index);
}

// The focus can also go to another pane without a click on its page, as with the Tab key.
// NB: It goes through other panes for a moment as the current tab changes, so this looks again once that is over.
void ElytraSplits::focus_did_change(QWidget* now)
{
    if (!m_shows_split || !now)
        return;
    QTimer::singleShot(0, this, [this, now = QPointer(now)] {
        auto* selected = selected_tab();
        if (!m_shows_split || !now || now != QApplication::focusWidget() || !selected)
            return;
        for (auto* tab : panes_of(*selected)) {
            if (tab != selected && tab->isAncestorOf(now)) {
                focus_pane(*tab);
                if (now)
                    now->setFocus();
                return;
            }
        }
    });
}

bool ElytraSplits::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window.tab_widget().m_stacked_widget) {
        if (event->type() == QEvent::Resize)
            place_shown_panes();
        return QObject::eventFilter(watched, event);
    }

    auto pane_of = [&]() -> Tab* {
        auto* selected = selected_tab();
        if (!m_shows_split || !selected)
            return nullptr;
        for (auto* tab : panes_of(*selected)) {
            if (tab != selected && tab->is_loaded() && (watched == tab || watched == &tab->view()))
                return tab;
        }
        return nullptr;
    };
    switch (event->type()) {
    // The pane gets the focus before the press or the drop goes on to its page.
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Drop:
        if (auto* tab = pane_of()) {
            QPointer<QObject> pointer = watched;
            focus_pane(*tab);
            if (!pointer)
                return true;
            if (watched == &tab->view())
                tab->view().setFocus();
        }
        break;
    // The window zooms the current tab's page for a wheel turn that a page leaves alone.
    case QEvent::Wheel: {
        auto const& wheel_event = static_cast<QWheelEvent&>(*event);
        if (!wheel_event.modifiers().testFlag(Qt::ControlModifier) || wheel_event_scrolls_continuously(wheel_event))
            break;
        if (auto* tab = pane_of(); tab && watched == tab) {
            if (wheel_event.angleDelta().y() > 0)
                tab->view().zoom_in();
            else if (wheel_event.angleDelta().y() < 0)
                tab->view().zoom_out();
            event->accept();
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void ElytraSplits::begin_divider_drag()
{
    m_lengths_before_drag.clear();
    if (auto const* split = split_to_show()) {
        for (auto const& pane : split->panes)
            m_lengths_before_drag.append(split->is_stacked ? pane.tab->height() : pane.tab->width());
    }
}

void ElytraSplits::drag_divider(size_t index, int offset)
{
    auto* split = split_to_show();
    if (!split || m_lengths_before_drag.size() != split->panes.size() || index + 1 >= split->panes.size())
        return;
    auto lengths = m_lengths_before_drag;
    auto both = lengths[index] + lengths[index + 1];
    auto minimum = min(split->is_stacked ? MINIMUM_PANE_HEIGHT : MINIMUM_PANE_WIDTH, both / 2);
    lengths[index] = clamp(lengths[index] + offset, minimum, both - minimum);
    lengths[index + 1] = both - lengths[index];

    i64 total = 0;
    for (auto length : lengths)
        total += length;
    for (size_t i = 0; i < lengths.size(); ++i)
        split->panes[i].share = max<i64>(1, lengths[i] * TOTAL_SHARE / max<i64>(total, 1));
    place_shown_panes();
}

void ElytraSplits::end_divider_drag()
{
    m_lengths_before_drag.clear();
    if (auto const* split = split_to_show())
        persist(*split);
}

void ElytraSplits::even_out_shown_panes()
{
    auto* split = split_to_show();
    if (!split)
        return;
    for (auto& pane : split->panes)
        pane.share = TOTAL_SHARE / static_cast<i64>(split->panes.size());
    persist(*split);
    place_shown_panes();
}

// Marks the edge of the page that a dragged tab lands at. On macOS, it is a native child of the window, as the page lies
// over what the window paints.
class ElytraSplitDropZone final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraSplitDropZone(QWidget& parent)
        : QWidget(&parent)
    {
        setObjectName("LadybirdElytraSplitDropZone");
#if defined(AK_OS_MACOS)
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
#endif
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        hide();
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
#if defined(AK_OS_MACOS)
        // NB: Nothing else clears what was painted here before (see ElytraPeekScrim).
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
#endif
        auto fill = Theme::accent();
        fill.setAlpha(64);
        painter.setBrush(fill);
        painter.setPen(QPen(Theme::accent(), 2));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), ElytraSplits::PANE_RADIUS - 1, ElytraSplits::PANE_RADIUS - 1);
    }
};

// The dragged tab's card, which the tab bar's own would be under the page.
class ElytraSplitDraggedCard final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    ElytraSplitDraggedCard(QWidget& parent, QPixmap const& pixmap)
        : QWidget(&parent)
        , m_pixmap(pixmap)
    {
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        resize(pixmap.deviceIndependentSize().toSize());
        hide();
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        // NB: Nothing else clears what was painted here before (see ElytraPeekScrim).
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawPixmap(0, 0, m_pixmap);
    }

    QPixmap m_pixmap;
};

// A press on a tab selects it, so the page that a dragged tab goes beside is that of the tab selected before it.
// NB: A pane that is dragged out of its split gets a window of its own.
Tab* ElytraSplits::drop_partner_for(Tab& dragged_tab) const
{
    if (!is_available() || is_in_split(dragged_tab))
        return nullptr;
    if (auto* selected = selected_tab(); selected && can_split(*selected, dragged_tab))
        return selected;
    for (auto* tab : m_window.elytra_spaces().recently_used_tabs()) {
        if (can_split(*tab, dragged_tab))
            return tab;
    }
    return nullptr;
}

Optional<ElytraSplits::Side> ElytraSplits::drop_side_at(QPoint global_position) const
{
    auto& stack = *m_window.tab_widget().m_stacked_widget;
    auto position = stack.mapFromGlobal(global_position);
    if (!stack.rect().contains(position))
        return {};
    // The hidden sidebar lies over the page while it is out, and takes the drops on it itself.
    if (m_window.tab_widget().elytra_chrome().sidebar_covers(global_position))
        return {};
    return position.x() < stack.width() / 2 ? Side::Before : Side::After;
}

bool ElytraSplits::update_page_drag(Tab& dragged_tab, QPoint global_position, [[maybe_unused]] QPixmap const& card, [[maybe_unused]] QPoint card_hot_spot)
{
    auto& stack = *m_window.tab_widget().m_stacked_widget;
    auto* partner = drop_partner_for(dragged_tab);
    auto side = drop_side_at(global_position);
    if (!partner || !side.has_value()) {
        end_page_drag();
        return false;
    }
    focus_pane(*partner);

#if defined(AK_OS_MACOS)
    if (!m_dragged_card && !card.isNull())
        m_dragged_card = new ElytraSplitDraggedCard(m_window, card);
    if (m_dragged_card) {
        m_dragged_card->move(m_window.mapFromGlobal(global_position) - card_hot_spot);
        m_dragged_card->show();
    }
#endif

    if (!m_drop_zone)
        m_drop_zone = new ElytraSplitDropZone(m_window.tab_widget());
    QRect zone { stack.mapTo(&m_window.tab_widget(), QPoint(0, 0)), QSize(stack.width() / 2, stack.height()) };
    if (*side == Side::After)
        zone.translate(stack.width() - zone.width(), 0);
    // NB: The sidebar that is out over the page stays above the zone.
    if (auto covered_width = m_window.tab_widget().elytra_chrome().hidden_sidebar_width().value_or(0); covered_width > 0)
        zone.setLeft(max(zone.left(), covered_width));
    m_drop_zone->setGeometry(zone.adjusted(PANE_GAP, PANE_GAP, -PANE_GAP, -PANE_GAP));
    m_drop_zone->show();
    m_drop_zone->raise();
    if (m_dragged_card)
        m_dragged_card->raise();
    return true;
}

bool ElytraSplits::drop_on_page(Tab& dragged_tab, QPoint global_position)
{
    end_page_drag();
    auto side = drop_side_at(global_position);
    auto* partner = drop_partner_for(dragged_tab);
    return side.has_value() && partner && split_at_edge(*partner, dragged_tab, *side);
}

void ElytraSplits::end_page_drag()
{
    if (m_drop_zone)
        m_drop_zone->hide();
    delete exchange(m_dragged_card, nullptr);
}

}
