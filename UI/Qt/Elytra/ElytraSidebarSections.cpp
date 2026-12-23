/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/NumericLimits.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSidebarSections.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Elytra/ElytraTabBarMetrics.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>

#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

namespace Ladybird {

// The sidebar indents the contents of a folder by this much for each level, and its divider is a row of this height,
// which holds the Clear button.
static constexpr int SIDEBAR_FOLDER_INDENT = 14;
static constexpr int SIDEBAR_DIVIDER_HEIGHT = 24;
static constexpr int SIDEBAR_CHEVRON_SIZE = 12;
// The gap between the segments of a split's row.
static constexpr int SPLIT_SEGMENT_GAP = 2;
static constexpr int SEGMENT_CLOSE_BUTTON_SIZE = 20;
// The mark on the favicon of a pinned tab that is in a split: a page with a line down its middle.
static constexpr QSizeF SPLIT_MARK_SIZE { 9, 7 };

static ElytraTabBarMetrics const& metrics()
{
    return elytra_tab_bar_metrics();
}

ElytraSidebarSections::ElytraSidebarSections(TabBar& tab_bar)
    : QObject(&tab_bar)
    , m_tab_bar(tab_bar)
{
    QObject::connect(&tab_bar, &QTabBar::tabMoved, this, [this] {
        invalidate();
    });
}

void ElytraSidebarSections::set_store(WebView::SidebarStore const* store)
{
    if (m_store == store)
        return;
    m_store = store;
    items_changed();
}

void ElytraSidebarSections::set_space_id(WebView::SidebarSpaceId space_id)
{
    if (m_space_id == space_id)
        return;
    m_space_id = space_id;
    items_changed();
}

void ElytraSidebarSections::items_changed()
{
    invalidate();
    m_tab_bar.refresh_tab_layout();
}

bool ElytraSidebarSections::is_shown() const
{
    return (m_store || (window_has_splits && window_has_splits())) && m_tab_bar.m_tab_widget && m_tab_bar.m_tab_widget->elytra_chrome().is_elytra_layout() && m_tab_bar.tab_layout() == TabLayout::VerticalExpanded;
}

void ElytraSidebarSections::invalidate()
{
    m_sections = {};
}

Tab* ElytraSidebarSections::tab(int index) const
{
    return m_tab_bar.m_tab_widget ? m_tab_bar.m_tab_widget->tab(index) : nullptr;
}

// The Favorites lead the strip, then the other pinned tabs, in the order the store gives them, as the window keeps them.
// Rows take their places from the store's tree, which also gives the folders their rows.
ElytraSidebarSections::Sections const& ElytraSidebarSections::sections() const
{
    if (m_sections.has_value())
        return *m_sections;

    auto row_height = metrics().row_height;
    Sections sections;
    sections.pinned_end = m_tab_bar.pinned_tab_count();

    auto item_of_tab = [&](int index) -> Optional<WebView::SidebarItem const&> {
        auto* tab = this->tab(index);
        if (!tab || !tab->sidebar_item_id().has_value() || !m_store)
            return {};
        return m_store->item(*tab->sidebar_item_id());
    };

    while (sections.favorites_count < sections.pinned_end) {
        auto item = item_of_tab(sections.favorites_count);
        if (!item.has_value() || !item->is_favorite())
            break;
        ++sections.favorites_count;
    }
    // NB: Without a store, the pinned tabs are all tiles, as in the other layouts.
    if (!m_store)
        sections.favorites_count = sections.pinned_end;

    HashMap<WebView::SidebarItemId, int> tab_of_item;
    for (int index = sections.favorites_count; index < sections.pinned_end; ++index) {
        if (auto item = item_of_tab(index); item.has_value())
            tab_of_item.set(item->id, index);
    }

    int top = 0;
    HashTable<int> tabs_with_rows;
    HashTable<int> tabs_in_collapsed_folders;
    if (m_store) {
        auto visible_rows = m_store->rows(WebView::SidebarLocation::pinned({}, m_space_id), WebView::SidebarStore::IncludeCollapsed::No);
        HashTable<WebView::SidebarItemId> visible_items;
        for (auto const& row : visible_rows)
            visible_items.set(row.id);
        for (auto const& row : m_store->rows(WebView::SidebarLocation::pinned({}, m_space_id))) {
            if (visible_items.contains(row.id))
                continue;
            if (auto index = tab_of_item.get(row.id); index.has_value())
                tabs_in_collapsed_folders.set(*index);
        }

        for (auto const& row : visible_rows) {
            auto const& item = *m_store->item(row.id);
            Row sidebar_row {
                .kind = item.is_folder() ? Row::Kind::Folder : Row::Kind::Tab,
                .tab_index = -1,
                .item_id = item.id,
                .parent_folder_id = item.parent_folder_id,
                .depth = row.depth,
                .top = top,
                .is_collapsed = item.collapsed,
            };
            if (item.is_tab()) {
                auto index = tab_of_item.get(item.id);
                if (!index.has_value())
                    continue;
                sidebar_row.tab_index = *index;
                tabs_with_rows.set(*index);
            }
            sections.pinned_rows.append(sidebar_row);
            top += row_height;
        }
    }

    // A pinned tab that the store doesn't know of yet still has a row, at the end.
    for (int index = sections.favorites_count; index < sections.pinned_end; ++index) {
        if (tabs_with_rows.contains(index) || tabs_in_collapsed_folders.contains(index))
            continue;
        sections.pinned_rows.append({ .kind = Row::Kind::Tab, .tab_index = index, .item_id = 0, .parent_folder_id = {}, .depth = 0, .top = top, .is_collapsed = false });
        top += row_height;
    }

    sections.divider_top = top;
    if (m_store)
        top += SIDEBAR_DIVIDER_HEIGHT;
    sections.today_top = top;

    // A split's row is where the first of its Today tabs is. One of only pinned tabs comes first.
    HashMap<Tab const*, int> index_of_tab;
    for (int index = 0; index < m_tab_bar.count(); ++index)
        index_of_tab.set(this->tab(index), index);
    HashMap<int, Vector<int>> panes_of_today_tab;
    for (auto const& panes : splits_in_strip ? splits_in_strip() : Vector<Vector<Tab*>> {}) {
        Vector<int> tabs;
        for (auto const* pane : panes) {
            if (auto index = index_of_tab.get(pane); index.has_value())
                tabs.append(*index);
        }
        if (tabs.size() != panes.size())
            continue;
        auto has_today_tab = false;
        for (auto index : tabs) {
            if (index < sections.pinned_end)
                continue;
            has_today_tab = true;
            panes_of_today_tab.set(index, tabs);
        }
        if (!has_today_tab)
            sections.today_rows.append({ .first_tab = sections.pinned_end, .tabs = AK::move(tabs) });
    }
    HashTable<int> tabs_in_split_rows;
    for (int index = sections.pinned_end; index < m_tab_bar.count(); ++index) {
        if (tabs_in_split_rows.contains(index))
            continue;
        Vector<int> tabs { index };
        if (auto panes = panes_of_today_tab.take(index); panes.has_value())
            tabs = panes.release_value();
        for (auto tab : tabs)
            tabs_in_split_rows.set(tab);
        sections.today_rows.append({ .first_tab = index, .tabs = AK::move(tabs) });
    }
    top += static_cast<int>(sections.today_rows.size()) * row_height;
    sections.content_height = top;

    m_sections = AK::move(sections);
    return *m_sections;
}

Optional<int> ElytraSidebarSections::favorites_count() const
{
    // NB: Only the Favorites are tiles. The other pinned tabs are rows below them.
    if (!is_shown())
        return {};
    return sections().favorites_count;
}

Optional<QRect> ElytraSidebarSections::tab_rect(int index, TabBar::PinnedRegion const& region) const
{
    if (!is_shown())
        return {};
    auto const& sections = this->sections();
    // A tab in a collapsed folder has no place.
    if (index < sections.pinned_end) {
        auto row = row_of_tab(index);
        return row.has_value() ? row_rect(*row) : QRect {};
    }
    auto row_index = today_row_of_tab(index);
    if (!row_index.has_value())
        return QRect {};
    auto place = *sections.today_rows[*row_index].tabs.find_first_index(index);
    return segment_rect(*row_index, place).translated(0, region.height - m_tab_bar.pinned_region().height);
}

QRect ElytraSidebarSections::segment_rect(size_t row, size_t place) const
{
    auto rect = today_row_rect(row);
    auto count = static_cast<int>(sections().today_rows[row].tabs.size());
    if (count == 1)
        return rect;
    // The segments' cards share the row's, with a gap between them.
    // NB: A tab's card is inset into its rect, so the rects of neighboring segments overlap.
    auto card_inset = metrics().card_shape_horizontal_inset;
    auto cards_width = rect.width() - (2 * card_inset) - ((count - 1) * SPLIT_SEGMENT_GAP);
    auto left_of = [&](int segment) { return (cards_width * segment / count) + (segment * SPLIT_SEGMENT_GAP); };
    auto left = left_of(static_cast<int>(place));
    auto width = left_of(static_cast<int>(place) + 1) - SPLIT_SEGMENT_GAP - left;
    return { rect.left() + left, rect.top(), width + (2 * card_inset), rect.height() };
}

Optional<size_t> ElytraSidebarSections::today_row_of_tab(int index) const
{
    return sections().today_rows.find_first_index_if([&](auto const& row) {
        return row.tabs.contains_slow(index);
    });
}

Optional<size_t> ElytraSidebarSections::today_row_at(QPoint position) const
{
    if (!is_shown())
        return {};
    // NB: Rows that scrolled under the Favorites' tiles are out of reach.
    auto region = m_tab_bar.pinned_region();
    if (!region.scrolls && position.y() < metrics().bar_end_room + region.height)
        return {};
    for (size_t row = 0; row < sections().today_rows.size(); ++row) {
        if (today_row_rect(row).contains(position))
            return row;
    }
    return {};
}

Optional<int> ElytraSidebarSections::today_tab_at(QPoint position) const
{
    auto row = today_row_at(position);
    if (!row.has_value())
        return {};
    // NB: The segments of a split's row overlap, and part in the middle of that.
    auto const& tabs = sections().today_rows[*row].tabs;
    size_t place = 0;
    while (place + 1 < tabs.size() && position.x() > (segment_rect(*row, place).right() + segment_rect(*row, place + 1).left()) / 2)
        ++place;
    return tabs[place];
}

Optional<QRect> ElytraSidebarSections::segment_rect_of_pinned_tab(int index) const
{
    if (!is_shown() || index < 0 || index >= sections().pinned_end)
        return {};
    auto row = today_row_of_tab(index);
    if (!row.has_value())
        return {};
    return segment_rect(*row, *sections().today_rows[*row].tabs.find_first_index(index));
}

// NB: Only a pane that closing puts back in its place has the button, so not a pinned tab of a private window.
QRect ElytraSidebarSections::close_button_rect_of_pinned_segment(int index) const
{
    auto segment = segment_rect_of_pinned_tab(index);
    auto const* tab = this->tab(index);
    if (!segment.has_value() || !tab || !tab->is_loaded() || !tab->sidebar_item_id().has_value())
        return {};
    // The button shares its center with the round end of the card, as the tabs' own buttons do.
    auto card = metrics().card_shape_rect(*segment);
    QRect button { card.right() + 1 - (card.height() / 2) - (SEGMENT_CLOSE_BUTTON_SIZE / 2), card.top() + ((card.height() - SEGMENT_CLOSE_BUTTON_SIZE) / 2), SEGMENT_CLOSE_BUTTON_SIZE, SEGMENT_CLOSE_BUTTON_SIZE };
    if (button.left() < card.left() + metrics().content_leading_inset + TAB_ICON_SIZE + metrics().content_button_gap)
        return {};
    return button;
}

Optional<QRect> ElytraSidebarSections::dragged_segment_rect(int index) const
{
    if (!m_pressed_segment || tab(index) != m_pressed_segment)
        return {};
    return segment_rect_of_pinned_tab(index);
}

QRect ElytraSidebarSections::today_row_rect(size_t row) const
{
    auto rows_top = metrics().bar_end_room + m_tab_bar.pinned_region().height;
    return { m_tab_bar.vertical_tabs_left(), rows_top + sections().today_top + (static_cast<int>(row) * metrics().row_height) - m_tab_bar.m_scroll_offset, m_tab_bar.vertical_bar_width(), metrics().row_height };
}

bool ElytraSidebarSections::shows_close_button(int index) const
{
    if (!is_shown() || index == m_tab_bar.m_hovered_tab_index)
        return true;
    auto row = today_row_of_tab(index);
    return index < sections().pinned_end || !row.has_value() || sections().today_rows[*row].tabs.size() == 1;
}

void ElytraSidebarSections::paint_split_rows(QPainter& painter, QRect const& clip) const
{
    if (!is_shown())
        return;
    painter.save();
    painter.setClipRect(clip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(metrics().hover_surface(Theme::chrome_palette(m_tab_bar), 1.0));
    auto const& rows = sections().today_rows;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].tabs.size() > 1)
            painter.drawRoundedRect(metrics().card_shape_rect_f(QRectF(today_row_rect(i))), metrics().row_radius, metrics().row_radius);
    }
    painter.restore();
}

Optional<int> ElytraSidebarSections::tab_index_at(QPoint position, TabBar::PinnedRegion const& region) const
{
    if (!is_shown())
        return {};
    for (int index = region.count; index < sections().pinned_end; ++index) {
        if (m_tab_bar.visual_tab_rect(index).contains(position))
            return index;
    }
    return today_tab_at(position).value_or(-1);
}

Optional<int> ElytraSidebarSections::content_height() const
{
    if (!is_shown())
        return {};
    return sections().content_height;
}

bool ElytraSidebarSections::ensure_tab_visible(int index, TabBar::PinnedRegion const& region)
{
    if (!is_shown())
        return false;
    // A pinned tab is in view by its segment of a split's row, too.
    auto segment = segment_rect_of_pinned_tab(index);
    if (segment.has_value() && segment->top() >= metrics().bar_end_room + region.fixed_height() && segment->bottom() < m_tab_bar.height())
        return true;
    if (index < region.count)
        return false;
    auto tab_rect = m_tab_bar.visual_tab_rect(index);
    if (tab_rect.isEmpty() && segment.has_value())
        tab_rect = *segment;
    if (tab_rect.isEmpty())
        return true;
    auto scroll_offset = m_tab_bar.m_scroll_offset;
    auto tab_top = tab_rect.top() + scroll_offset - metrics().bar_end_room - region.fixed_height();
    auto tab_bottom = tab_top + metrics().row_height;
    auto visible_height = m_tab_bar.height() - (2 * metrics().bar_end_room) - region.fixed_height();
    if (tab_top < scroll_offset)
        m_tab_bar.set_scroll_offset(tab_top);
    else if (tab_bottom > scroll_offset + visible_height)
        m_tab_bar.set_scroll_offset(tab_bottom - visible_height);
    return true;
}

Optional<ElytraSidebarSections::Row const&> ElytraSidebarSections::row_of_tab(int index) const
{
    for (auto const& row : sections().pinned_rows) {
        if (row.kind == Row::Kind::Tab && row.tab_index == index)
            return row;
    }
    return {};
}

QRect ElytraSidebarSections::row_rect(Row const& row) const
{
    auto rows_top = metrics().bar_end_room + m_tab_bar.pinned_region().height;
    auto indent = static_cast<int>(row.depth) * SIDEBAR_FOLDER_INDENT;
    return { m_tab_bar.vertical_tabs_left() + indent, rows_top + row.top - m_tab_bar.m_scroll_offset, m_tab_bar.vertical_bar_width() - indent, metrics().row_height };
}

QRect ElytraSidebarSections::divider_rect() const
{
    auto rows_top = metrics().bar_end_room + m_tab_bar.pinned_region().height;
    return { m_tab_bar.vertical_tabs_left(), rows_top + sections().divider_top - m_tab_bar.m_scroll_offset, m_tab_bar.vertical_bar_width(), m_store ? SIDEBAR_DIVIDER_HEIGHT : 0 };
}

// The Clear button sits at the divider's end, while there are tabs for it to close.
QRect ElytraSidebarSections::clear_button_rect() const
{
    auto const& sections = this->sections();
    if (!m_store || sections.today_rows.is_empty())
        return {};
    auto divider = metrics().card_shape_rect(divider_rect());
    auto text_width = QFontMetrics(ChromeStyle::chrome_title_font()).horizontalAdvance(QStringLiteral("Clear"));
    auto width = text_width + (2 * metrics().content_horizontal_inset);
    return { divider.right() + 1 - width, divider.top(), width, divider.height() };
}

// A pinned tab that left the site it was pinned at shows a back arrow in its favicon's place while it is hovered.
QRect ElytraSidebarSections::back_button_rect(int index) const
{
    if (!is_shown() || index < sections().favorites_count || index >= sections().pinned_end)
        return {};
    auto* tab = this->tab(index);
    if (!tab || !tab_is_away_from_pinned_site || !tab_is_away_from_pinned_site(*tab))
        return {};
    auto tab_rect = m_tab_bar.visual_tab_rect(index);
    if (tab_rect.isEmpty())
        return {};
    auto shape_rect = metrics().card_shape_rect(tab_rect);
    auto icon_left = shape_rect.left() + metrics().content_leading_inset;
    QRect icon_rect { icon_left, shape_rect.top() + ((shape_rect.height() - TAB_ICON_SIZE) / 2), TAB_ICON_SIZE, TAB_ICON_SIZE };
    return icon_rect.adjusted(-3, -3, 3, 3);
}

Optional<ToolTipContent> ElytraSidebarSections::tooltip_at(int hovered_tab, QPoint position) const
{
    if (auto back_button = back_button_rect(hovered_tab); !back_button.isEmpty() && back_button.contains(position))
        return ToolTipContent { .text = QStringLiteral("Back to Pinned URL"), .rect = back_button };
    if (today_tab_at(position) != hovered_tab)
        return {};
    auto segment = segment_rect_of_pinned_tab(hovered_tab);
    auto const* tab = this->tab(hovered_tab);
    if (!segment.has_value() || !tab)
        return {};
    if (auto close_button = close_button_rect_of_pinned_segment(hovered_tab); close_button.contains(position))
        return ToolTipContent { .text = QStringLiteral("Close Tab"), .rect = close_button };
    // NB: The tab bar only knows whether the title is cut in the tab's own tile or row.
    auto text = m_tab_bar.tabText(hovered_tab);
    if (auto const& url = tab->url(); url.host().has_value() && !url.serialized_host().is_empty())
        text += QLatin1Char('\n') + qstring_from_ak_string(url.serialized_host());
    return ToolTipContent { .text = AK::move(text), .rect = *segment };
}

Optional<ElytraSidebarSections::Row const&> ElytraSidebarSections::folder_at(QPoint position) const
{
    if (!is_shown())
        return {};
    // NB: Rows that scrolled under the Favorites' tiles are out of reach.
    auto region = m_tab_bar.pinned_region();
    if (!region.scrolls && position.y() < metrics().bar_end_room + region.height)
        return {};
    for (auto const& row : sections().pinned_rows) {
        if (row.kind == Row::Kind::Folder && row_rect(row).contains(position))
            return row;
    }
    return {};
}

Optional<SidebarDropTarget> ElytraSidebarSections::drop_target_at(QPoint position, bool incoming) const
{
    if (!is_shown())
        return {};

    auto const& sections = this->sections();
    auto region = m_tab_bar.pinned_region();
    auto row_height = metrics().row_height;
    auto y = position.y();

    // Over the Favorites' tiles, the tab goes before the nearest one, or after the last.
    // NB: Without a store, a drag never moves a tab across the boundary between the pinned and unpinned tabs.
    if (!incoming && region.count > 0 && (m_store || m_tab_bar.dragging_pinned_tab())) {
        auto grid_top = metrics().bar_end_room - (region.scrolls ? m_tab_bar.m_scroll_offset : 0);
        if (!m_store || y < grid_top + region.height - (metrics().pinned_tabs_separator_height / 2)) {
            size_t best_slot = 0;
            auto best_distance = NumericLimits<int>::max();
            for (int slot = 0; slot <= region.count; ++slot) {
                auto tile = m_tab_bar.vertical_tab_rect(min(slot, region.count - 1), region);
                QPoint anchor { slot < region.count ? tile.left() : tile.right() + 1, tile.center().y() };
                if (auto distance = (anchor - position).manhattanLength(); distance < best_distance) {
                    best_distance = distance;
                    best_slot = static_cast<size_t>(slot);
                }
            }
            return SidebarDropTarget { .section = SidebarDropTarget::Section::Favorites, .parent_folder_id = {}, .index = best_slot };
        }
    }

    auto sibling_index = [&](Row const& row) -> size_t {
        if (!m_store || row.item_id == 0)
            return m_store ? m_store->children_of(WebView::SidebarLocation::pinned({}, m_space_id)).size() : 0;
        auto siblings = m_store->children_of(WebView::SidebarLocation::pinned(row.parent_folder_id, m_space_id));
        return siblings.find_first_index(row.item_id).value_or(siblings.size());
    };

    if (!incoming && m_store) {
        for (auto const& row : sections.pinned_rows) {
            auto rect = row_rect(row);
            if (y < rect.top() || y > rect.bottom())
                continue;
            auto offset = y - rect.top();
            if (row.kind == Row::Kind::Folder) {
                if (offset < row_height / 4)
                    return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = row.parent_folder_id, .index = sibling_index(row) };
                if (offset >= (3 * row_height) / 4) {
                    // Below a collapsed folder is after it. Below an open one is at the start of its contents.
                    if (row.is_collapsed)
                        return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = row.parent_folder_id, .index = sibling_index(row) + 1 };
                    return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = row.item_id, .index = 0 };
                }
                auto contents = m_store ? m_store->children_of(WebView::SidebarLocation::pinned(row.item_id, m_space_id)).size() : 0;
                return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = row.item_id, .index = contents };
            }
            auto index = sibling_index(row) + (offset < row_height / 2 ? 0 : 1);
            return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = row.parent_folder_id, .index = index };
        }

        // Above the middle of the divider, the tab is pinned at the end of the pinned items.
        if (y < divider_rect().center().y()) {
            auto top_level = m_store ? m_store->children_of(WebView::SidebarLocation::pinned({}, m_space_id)).size() : 0;
            return SidebarDropTarget { .section = SidebarDropTarget::Section::Pinned, .parent_folder_id = {}, .index = top_level };
        }
    }

    // A tab lands between the rows, so never among the panes of a split.
    auto today_top = divider_rect().bottom() + 1;
    auto row_count = static_cast<int>(sections.today_rows.size());
    auto slot = clamp((y - today_top + (row_height / 2)) / row_height, 0, row_count);
    auto tab_index = slot < row_count ? sections.today_rows[slot].first_tab : m_tab_bar.count();
    return SidebarDropTarget { .section = SidebarDropTarget::Section::Today, .parent_folder_id = {}, .index = static_cast<size_t>(tab_index - sections.pinned_end) };
}

// NB: Dropped near the edges of the row, the tab goes between the rows instead. A pane that is dragged moves its whole split.
//     A tab that has come loose from the strip lands between the rows, too.
//     A tile takes the tab in the middle of both directions, as the tab goes before or after it at its sides.
Optional<ElytraSidebarSections::SplitTarget> ElytraSidebarSections::split_target_at(QPoint position) const
{
    auto* splits = this->splits();
    auto* dragged_tab = TabBar::dragged_tab();
    if (!is_shown() || !m_tab_bar.m_strip_drag_card || !splits || !dragged_tab || splits->is_in_split(*dragged_tab))
        return {};
    auto index = m_tab_bar.tab_index_at(position);
    auto* target = tab(index);
    if (!target || !splits->can_split(*target, *dragged_tab))
        return {};
    auto row = today_row_at(position);
    auto is_tile = !row.has_value() && index < sections().favorites_count;
    auto rect = row.has_value() ? today_row_rect(*row) : m_tab_bar.visual_tab_rect(index);
    auto edge = rect.height() / 4;
    auto side = is_tile ? rect.width() / 4 : 0;
    if (!rect.adjusted(side, edge, -side, -edge).contains(position))
        return {};
    return SplitTarget { .tab = target, .rect = rect, .is_tile = is_tile };
}

void ElytraSidebarSections::paint_split_target(QPainter& painter) const
{
    auto fill = Theme::accent();
    fill.setAlpha(64);
    painter.save();
    // NB: The tiles are above what the rows are clipped to.
    if (m_split_target->is_tile)
        painter.setClipping(false);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(fill);
    painter.setPen(QPen(Theme::accent(), 2));
    painter.drawRoundedRect(metrics().card_shape_rect_f(QRectF(m_split_target->rect)).adjusted(1, 1, -1, -1), metrics().row_radius - 1, metrics().row_radius - 1);
    painter.restore();
}

// The segments of the pinned tabs in the splits' rows, which look like those that the tab bar paints for Today's tabs.
void ElytraSidebarSections::paint_pinned_segments(QPainter& painter) const
{
    auto const& palette = Theme::chrome_palette(m_tab_bar);
    auto const& chrome = Theme::chrome(m_tab_bar);
    auto text_color = ChromeStyle::window_activity(m_tab_bar) == ChromeStyle::WindowActivity::Inactive ? chrome.muted : chrome.text;

    for (int index = 0; index < sections().pinned_end; ++index) {
        auto segment = segment_rect_of_pinned_tab(index);
        auto const* tab = this->tab(index);
        if (!segment.has_value() || !tab || index == m_tab_bar.dragged_tab_index())
            continue;
        if (segment->bottom() < 0 || segment->top() > m_tab_bar.height())
            continue;

        painter.save();
        auto card = metrics().card_shape_rect_f(QRectF(*segment));
        auto selection = m_tab_bar.selection_of(index);
        if (selection < 1.0 && index == m_tab_bar.m_hovered_tab_index) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(metrics().hover_surface(palette, 1.0));
            painter.drawRoundedRect(card, metrics().row_radius, metrics().row_radius);
        }
        if (selection > 0.0) {
            painter.setOpacity(selection);
            metrics().paint_selected_card(painter, palette, card, metrics().row_radius);
            painter.setOpacity(1.0);
        }

        auto contents = card.toAlignedRect().adjusted(metrics().content_leading_inset, 0, -metrics().content_horizontal_inset, 0);
        QRect icon_rect { contents.left(), contents.top() + ((contents.height() - TAB_ICON_SIZE) / 2), TAB_ICON_SIZE, TAB_ICON_SIZE };
        auto ring_opacity = m_tab_bar.loading_ring_opacity(index);
        if (!tab->is_loaded()) {
            ChromeStyle::paint_unloaded_ring(painter, palette, QRectF(icon_rect).center());
        } else if (ring_opacity > 0) {
            painter.setOpacity(ring_opacity);
            ChromeStyle::paint_loading_ring(painter, palette, QRectF(icon_rect).center(), ChromeStyle::LoadingRingSize::Favicon, tab->is_waiting_for_response() ? ChromeStyle::LoadingPhase::WaitingForResponse : ChromeStyle::LoadingPhase::Receiving);
        }
        auto icon = m_tab_bar.tabIcon(index);
        auto overhang = icon.isNull() ? (CHROME_ICON_CANVAS_SIZE - TAB_ICON_SIZE) / 2 : 0;
        auto shrink = static_cast<int>(tab->loading_favicon_shrink() * (TAB_ICON_SIZE - metrics().loading_favicon_size) / 2);
        overhang -= shrink;
        painter.setOpacity(tab->is_loaded() ? 1.0 : metrics().unloaded_favicon_opacity);
        (icon.isNull() ? m_tab_bar.m_fallback_tab_icon : icon).paint(&painter, icon_rect.adjusted(-overhang, -overhang, overhang, overhang));
        painter.setOpacity(1.0);

        auto title_rect = contents;
        title_rect.setLeft(icon_rect.right() + 1 + metrics().content_gap);
        if (auto close_button = close_button_rect_of_pinned_segment(index); tab == m_hovered_segment && !close_button.isEmpty()) {
            title_rect.setRight(min(title_rect.right(), close_button.left() - metrics().content_button_gap));
            create_chrome_icon(ChromeIcon::TabClose, palette).paint(&painter, close_button.adjusted(2, 2, -2, -2));
        }
        if (title_rect.width() > 0) {
            auto title = m_tab_bar.tabText(index);
            title.replace(QLatin1Char('\n'), QLatin1Char(' '));
            painter.setPen(text_color);
            // A title too long for its segment fades out, as those of the other tabs do.
            if (QFontMetricsF(painter.font()).horizontalAdvance(title) > title_rect.width()) {
                auto transparent = text_color;
                transparent.setAlpha(0);
                QLinearGradient fade(max(title_rect.left(), title_rect.right() + 1 - metrics().fading_title_end_width), 0, title_rect.right() + 1, 0);
                fade.setColorAt(0.0, text_color);
                fade.setColorAt(1.0, transparent);
                painter.setPen(QPen(QBrush(fade), 1));
            }
            painter.setClipRect(title_rect, Qt::IntersectClip);
            painter.setOpacity(m_tab_bar.m_tab_widget->vertical_tab_title_opacity());
            painter.drawText(title_rect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, title);
        }
        painter.restore();
    }
}

// A pinned tab that is in a split has a mark on its favicon's corner, in its own tile or row.
void ElytraSidebarSections::paint_split_marks(QPainter& painter) const
{
    auto const& palette = Theme::chrome_palette(m_tab_bar);
    auto const& chrome = Theme::chrome(m_tab_bar);
    auto region = m_tab_bar.pinned_region();
    for (int index = 0; index < sections().pinned_end; ++index) {
        if (!segment_rect_of_pinned_tab(index).has_value() || index == m_tab_bar.dragged_tab_index())
            continue;
        auto rect = m_tab_bar.visual_tab_rect(index);
        if (rect.isEmpty())
            continue;
        auto is_tile = index < sections().favorites_count;
        auto card = metrics().card_shape_rect_f(QRectF(rect));
        auto icon_left = is_tile ? card.center().x() - (TAB_ICON_SIZE / 2.0) : card.left() + metrics().content_leading_inset;
        QPointF corner { icon_left, card.center().y() + (TAB_ICON_SIZE / 2.0) };
        QRectF mark { corner - QPointF(SPLIT_MARK_SIZE.width() / 2, SPLIT_MARK_SIZE.height() / 2), SPLIT_MARK_SIZE };

        painter.save();
        // NB: The tiles are above what the rows are clipped to.
        if (is_tile && !region.scrolls)
            painter.setClipping(false);
        painter.setPen(Qt::NoPen);
        // The mark is cut out of what is behind it.
        // NB: On a dark sidebar, the selected tab is lit rather than filled with a color of its own.
        auto backing = mark.adjusted(-1.5, -1.5, 1.5, 1.5);
        auto is_filled_with_toolbar_color = index == m_tab_bar.currentIndex() && !Theme::is_dark(m_tab_bar);
        painter.setBrush(is_filled_with_toolbar_color ? chrome.toolbar : chrome.sidebar);
        painter.drawRoundedRect(backing, 2, 2);
        if (!is_filled_with_toolbar_color && (is_tile || index == m_tab_bar.m_hovered_tab_index || index == m_tab_bar.currentIndex())) {
            painter.setBrush(metrics().hover_surface(palette, 1.0));
            painter.drawRoundedRect(backing, 2, 2);
        }
        painter.setPen(QPen(chrome.text, 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(mark.adjusted(0.5, 0.5, -0.5, -0.5), 1.5, 1.5);
        painter.drawLine(QPointF(mark.center().x(), mark.top() + 1), QPointF(mark.center().x(), mark.bottom() - 1));
        painter.restore();
    }
}

// Folders, the divider and its Clear button, the back arrow of a pinned tab off its site, and where a dragged tab lands.
void ElytraSidebarSections::paint(QPainter& painter, QRect const& clip)
{
    auto const& sections = this->sections();
    auto const& palette = Theme::chrome_palette(m_tab_bar);
    auto const& chrome = Theme::chrome(m_tab_bar);
    auto text_color = ChromeStyle::window_activity(m_tab_bar) == ChromeStyle::WindowActivity::Inactive ? chrome.muted : chrome.text;
    auto title_font = ChromeStyle::chrome_title_font();
    auto title_opacity = m_tab_bar.m_tab_widget ? m_tab_bar.m_tab_widget->vertical_tab_title_opacity() : 1.0;

    painter.save();
    painter.setClipRect(clip);
    painter.setFont(title_font);

    for (auto const& row : sections.pinned_rows) {
        if (row.kind != Row::Kind::Folder || !m_store)
            continue;
        auto rect = row_rect(row);
        if (rect.bottom() < 0 || rect.top() > m_tab_bar.height())
            continue;
        auto item = m_store->item(row.item_id);
        if (!item.has_value())
            continue;

        auto shape_rect = metrics().card_shape_rect_f(QRectF(rect));
        auto is_drop_folder = m_drop_target.has_value() && m_drop_target->section == SidebarDropTarget::Section::Pinned && m_drop_target->parent_folder_id == row.item_id;
        if (m_hovered_folder == row.item_id || is_drop_folder) {
            QPainterPath path;
            path.addRoundedRect(shape_rect, metrics().row_radius, metrics().row_radius);
            painter.fillPath(path, metrics().hover_surface(palette, 1.0));
        }

        auto contents = shape_rect.toAlignedRect().adjusted(metrics().content_leading_inset, 0, -metrics().content_horizontal_inset, 0);
        QRect icon_rect { contents.left(), contents.top() + ((contents.height() - TAB_ICON_SIZE) / 2), TAB_ICON_SIZE, TAB_ICON_SIZE };
        create_chrome_icon(ChromeIcon::Folder, palette).paint(&painter, icon_rect);

        // The chevron at the row's end points down while the folder is open, and toward the folder's contents' side
        // otherwise.
        QRectF chevron_rect { static_cast<qreal>(contents.right() + 1 - SIDEBAR_CHEVRON_SIZE), contents.top() + ((contents.height() - SIDEBAR_CHEVRON_SIZE) / 2.0), static_cast<qreal>(SIDEBAR_CHEVRON_SIZE), static_cast<qreal>(SIDEBAR_CHEVRON_SIZE) };
        painter.save();
        painter.translate(chevron_rect.center());
        if (row.is_collapsed)
            painter.rotate(-90);
        painter.translate(-chevron_rect.center());
        painter.setOpacity(0.7);
        create_chrome_icon(ChromeIcon::ChevronDown, palette, ChromeStyle::WindowActivity::Active, SIDEBAR_CHEVRON_SIZE).paint(&painter, chevron_rect.toAlignedRect());
        painter.restore();

        QRect title_rect { icon_rect.right() + 1 + metrics().content_gap, contents.top(), static_cast<int>(chevron_rect.left()) - metrics().content_button_gap - (icon_rect.right() + 1 + metrics().content_gap), contents.height() };
        painter.save();
        painter.setOpacity(title_opacity);
        painter.setPen(text_color);
        auto title = QFontMetrics(title_font).elidedText(qstring_from_ak_string(item->title), Qt::ElideRight, title_rect.width());
        painter.drawText(title_rect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, title);
        painter.restore();
    }

    // The divider parts the pinned items from Today's tabs, and makes room for the Clear button at its end.
    // NB: Without a store, a line parts the tiles of the pinned tabs from the others, as in the other layouts.
    auto separator_height = metrics().pinned_tabs_separator_height;
    auto divider = metrics().card_shape_rect(m_store ? divider_rect() : QRect { m_tab_bar.vertical_tabs_left(), divider_rect().top() - separator_height, m_tab_bar.vertical_bar_width(), separator_height });
    auto clear_button = clear_button_rect();
    auto separator_inset = metrics().pinned_tabs_separator_inset;
    auto line_right = clear_button.isEmpty() ? divider.right() - separator_inset : clear_button.left() - metrics().content_button_gap;
    QRect line { divider.left() + separator_inset, divider.center().y(), max(0, line_right - divider.left() - separator_inset), 1 };
    if (m_store || sections.pinned_end > 0)
        painter.fillRect(line, ChromeStyle::chrome_separator(palette));
    if (!clear_button.isEmpty()) {
        painter.save();
        painter.setOpacity(title_opacity);
        painter.setPen(m_clear_button_hovered ? text_color : ChromeStyle::chrome_muted_text(palette));
        painter.drawText(clear_button, Qt::AlignCenter | Qt::TextSingleLine, QStringLiteral("Clear"));
        painter.restore();
    }

    if (auto back_button = back_button_rect(m_tab_bar.m_hovered_tab_index); !back_button.isEmpty() && !m_hovered_segment) {
        QPainterPath path;
        path.addRoundedRect(QRectF(back_button), metrics().button_radius, metrics().button_radius);
        painter.fillPath(path, metrics().hover_surface(palette, 1.0));
        create_chrome_icon(ChromeIcon::Back, palette).paint(&painter, back_button.adjusted(3, 3, -3, -3));
    }

    paint_pinned_segments(painter);
    paint_split_marks(painter);

    // A line marks where a dragged tab lands, or the folder it lands at the end of.
    if (m_split_target.has_value())
        paint_split_target(painter);
    if (m_drop_target.has_value())
        paint_drop_marker(painter);

    painter.restore();
}

void ElytraSidebarSections::paint_drop_marker(QPainter& painter)
{
    auto const& target = *m_drop_target;
    auto const& sections = this->sections();
    auto region = m_tab_bar.pinned_region();
    auto card_inset = metrics().card_shape_horizontal_inset;
    auto left = m_tab_bar.vertical_tabs_left();
    auto width = m_tab_bar.vertical_bar_width();
    QRect marker;

    if (target.section == SidebarDropTarget::Section::Favorites) {
        if (region.count == 0)
            return;
        auto slot = static_cast<int>(target.index);
        auto tile = m_tab_bar.vertical_tab_rect(min(slot, region.count - 1), region);
        auto x = slot < region.count ? tile.left() : tile.right() + 1;
        marker = { x - 1, tile.top() + 4, 2, tile.height() - 8 };
    } else if (target.section == SidebarDropTarget::Section::Today) {
        auto today_top = divider_rect().bottom() + 1;
        auto row = today_row_of_tab(sections.pinned_end + static_cast<int>(target.index)).value_or(sections.today_rows.size());
        marker = { left + card_inset, today_top + (static_cast<int>(row) * metrics().row_height) - 1, width - (2 * card_inset), 2 };
    } else {
        // Before the row of the item now at the index, or after the last row of the location.
        Optional<int> y;
        size_t depth = 0;
        Optional<Row const&> last_row_of_location;
        size_t index_in_location = 0;
        auto end_of = [&](Row const& row) {
            // The last row inside a folder that is open, or the folder's own row.
            auto bottom = row_rect(row).bottom() + 1;
            if (row.kind == Row::Kind::Folder && !row.is_collapsed) {
                bool inside = false;
                for (auto const& other : sections.pinned_rows) {
                    if (&other == &row) {
                        inside = true;
                        continue;
                    }
                    if (!inside)
                        continue;
                    if (other.depth <= row.depth)
                        break;
                    bottom = row_rect(other).bottom() + 1;
                }
            }
            return bottom;
        };
        for (auto const& row : sections.pinned_rows) {
            if (row.parent_folder_id != target.parent_folder_id || row.item_id == 0)
                continue;
            if (index_in_location == target.index && !y.has_value()) {
                y = row_rect(row).top();
                depth = row.depth;
            }
            last_row_of_location = row;
            ++index_in_location;
        }
        if (!y.has_value()) {
            if (last_row_of_location.has_value()) {
                y = end_of(*last_row_of_location);
                depth = last_row_of_location->depth;
            } else if (target.parent_folder_id.has_value()) {
                for (auto const& row : sections.pinned_rows) {
                    if (row.kind == Row::Kind::Folder && row.item_id == *target.parent_folder_id) {
                        y = row_rect(row).bottom() + 1;
                        depth = row.depth + 1;
                    }
                }
            } else {
                y = divider_rect().top();
            }
        }
        if (!y.has_value())
            return;
        auto indent = static_cast<int>(depth) * SIDEBAR_FOLDER_INDENT;
        marker = { left + indent + card_inset, *y - 1, width - indent - (2 * card_inset), 2 };
    }

    painter.fillRect(marker, Theme::accent());
}

bool ElytraSidebarSections::handle_context_menu(QContextMenuEvent const& event)
{
    if (!is_shown())
        return false;
    if (auto folder = folder_at(event.pos()); folder.has_value()) {
        if (on_folder_context_menu)
            on_folder_context_menu(folder->item_id, event.globalPos());
        return true;
    }
    if (divider_rect().contains(event.pos())) {
        if (on_divider_context_menu)
            on_divider_context_menu(event.globalPos());
        return true;
    }
    return false;
}

bool ElytraSidebarSections::handle_press(QMouseEvent& event)
{
    m_pressed_segment = nullptr;
    m_pressed_close_button = nullptr;
    if (!is_shown() || event.button() != Qt::LeftButton)
        return false;

    auto position = event.pos();
    auto handled = [&] {
        event.accept();
        return true;
    };

    if (auto clear_button = clear_button_rect(); !clear_button.isEmpty() && clear_button.contains(position)) {
        if (on_clear_today_tabs)
            on_clear_today_tabs();
        return handled();
    }

    if (auto folder = folder_at(position); folder.has_value()) {
        if (on_folder_toggled)
            on_folder_toggled(folder->item_id);
        return handled();
    }

    auto index = m_tab_bar.tab_index_at(position);
    auto is_pinned_segment = index >= 0 && index < sections().pinned_end && today_tab_at(position) == index;
    m_pressed_segment = is_pinned_segment ? tab(index) : nullptr;
    if (is_pinned_segment && close_button_rect_of_pinned_segment(index).contains(position)) {
        m_pressed_close_button = tab(index);
        return handled();
    }

    if (auto back_button = back_button_rect(index); !back_button.isEmpty() && back_button.contains(position)) {
        auto* tab = this->tab(index);
        m_tab_bar.setCurrentIndex(index);
        if (tab && on_back_to_pinned_url)
            on_back_to_pinned_url(*tab);
        return handled();
    }

    return false;
}

void ElytraSidebarSections::update_hover(QPoint position)
{
    auto folder = folder_at(position);
    Optional<WebView::SidebarItemId> hovered_folder;
    if (folder.has_value())
        hovered_folder = folder->item_id;
    auto clear_button = is_shown() ? clear_button_rect() : QRect {};
    auto clear_button_hovered = !clear_button.isEmpty() && clear_button.contains(position);
    auto today_tab = today_tab_at(position);
    auto* hovered_segment = today_tab.has_value() && *today_tab < sections().pinned_end ? tab(*today_tab) : nullptr;
    if (hovered_folder == m_hovered_folder && m_hovered_segment == hovered_segment && clear_button_hovered == m_clear_button_hovered)
        return;
    m_hovered_folder = hovered_folder;
    m_hovered_segment = hovered_segment;
    m_clear_button_hovered = clear_button_hovered;
    m_tab_bar.update();
}

// The tab lands where it was dropped, which the window carries out.
bool ElytraSidebarSections::handle_drop(QMouseEvent& event)
{
    if (event.button() == Qt::LeftButton && m_pressed_close_button) {
        auto tab = exchange(m_pressed_close_button, nullptr);
        event.accept();
        if (m_tab_bar.m_tab_widget && close_button_rect_of_pinned_segment(m_tab_bar.m_tab_widget->index_of(tab)).contains(event.pos()) && on_close_tab)
            on_close_tab(*tab);
        return true;
    }
    if (!m_tab_bar.m_strip_drag_card || event.button() != Qt::LeftButton)
        return false;
    QPointer<Tab> dragged_tab = TabBar::dragged_tab();
    if (dragged_tab && drag_tab_over_page(*dragged_tab, event.pos())) {
        m_tab_bar.end_strip_drag();
        m_tab_bar.clear_drop_preview();
        event.accept();
        auto global_position = m_tab_bar.mapToGlobal(event.pos());
        splits()->drop_on_page(*dragged_tab, global_position);
        return true;
    }
    if (!is_shown())
        return false;
    if (auto split_target = split_target_at(event.pos()); split_target.has_value()) {
        m_tab_bar.end_strip_drag();
        m_tab_bar.clear_drop_preview();
        splits()->split(*split_target->tab, *dragged_tab);
        event.accept();
        return true;
    }
    auto target = drop_target_at(event.pos(), false);
    m_tab_bar.end_strip_drag();
    m_tab_bar.clear_drop_preview();
    // A pinned tab that is dragged by its segment moves its split's row, and stays pinned.
    if (dragged_tab && dragged_tab == m_pressed_segment && target.has_value() && target->section == SidebarDropTarget::Section::Today) {
        for (auto* pane : splits()->panes_of(*dragged_tab)) {
            if (pane->is_pinned())
                continue;
            move_in_strip(*pane, *target);
            break;
        }
        event.accept();
        return true;
    }
    if (dragged_tab && target.has_value() && !reorders_tabs_itself(*dragged_tab, *target) && on_tab_dropped)
        on_tab_dropped(*dragged_tab, *target);
    event.accept();
    return true;
}

ElytraSplits* ElytraSidebarSections::splits() const
{
    auto* window = as_if<BrowserWindow>(m_tab_bar.window());
    return window ? &window->elytra_splits() : nullptr;
}

bool ElytraSidebarSections::drag_tab_over_page(Tab& tab, QPoint position)
{
    auto* splits = this->splits();
    return splits && splits->update_page_drag(tab, m_tab_bar.mapToGlobal(position), m_tab_bar.m_tab_drag_pixmap, m_tab_bar.tab_drag_hot_spot());
}

void ElytraSidebarSections::end_page_drag()
{
    if (auto* splits = this->splits())
        splits->end_page_drag();
}

// NB: Without a store, a drop only changes the order of the tabs.
bool ElytraSidebarSections::reorders_tabs_itself(Tab const& tab, SidebarDropTarget const& target)
{
    if (m_store)
        return false;
    move_in_strip(tab, target);
    return true;
}

void ElytraSidebarSections::move_in_strip(Tab const& tab, SidebarDropTarget const& target)
{
    auto* window = as_if<BrowserWindow>(m_tab_bar.window());
    if (!window)
        return;
    auto from = window->tab_index(const_cast<Tab*>(&tab));
    auto to = static_cast<int>(target.index) + (target.section == SidebarDropTarget::Section::Today ? sections().pinned_end : 0);
    // NB: The index counts the tab in its old place.
    if (from >= 0)
        window->move_tab(from, to > from ? to - 1 : to);
}

// A tab dragged in from another window joins Today's tabs.
Optional<int> ElytraSidebarSections::drop_slot_at(QPoint position) const
{
    if (!is_shown())
        return {};
    auto target = drop_target_at(position, true);
    return sections().pinned_end + static_cast<int>(target.has_value() ? target->index : 0);
}

// The sidebar marks where the tab lands, rather than moving the other tabs aside.
bool ElytraSidebarSections::update_drop_preview(QPoint position)
{
    if (!is_shown())
        return false;
    auto split_target = split_target_at(position);
    auto target = split_target.has_value() ? Optional<SidebarDropTarget> {} : drop_target_at(position, !m_tab_bar.dragged_tab_index().has_value());
    if (target != m_drop_target || split_target != m_split_target) {
        m_drop_target = target;
        m_split_target = AK::move(split_target);
        m_tab_bar.update();
    }
    return true;
}

void ElytraSidebarSections::hide_drop_marker()
{
    if (!m_drop_target.has_value() && !m_split_target.has_value())
        return;
    forget_drop_target();
    m_tab_bar.update();
}

bool ElytraSidebarSections::keeps_dragged_tab(Tab const& tab) const
{
    return is_shown() && tab.sidebar_item_id().has_value();
}

void ElytraSidebarSections::hide_buttons_of_tab_without_place(int index)
{
    for (auto* button : { static_cast<QWidget*>(m_tab_bar.tab_close_button(index)), static_cast<QWidget*>(m_tab_bar.tab_audio_button(index)), static_cast<QWidget*>(m_tab_bar.microphone_indicator(index)), static_cast<QWidget*>(m_tab_bar.camera_indicator(index)) }) {
        if (button && button->isVisible())
            button->setVisible(false);
    }
}

}
