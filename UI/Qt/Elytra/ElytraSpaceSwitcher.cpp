/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Elytra/ElytraSpaceSwitcher.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Theme.h>

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QHelpEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>

namespace Ladybird {

static constexpr int CELL_SIZE = 26;
static constexpr int CELL_GAP = 2;
static constexpr int CELL_RADIUS = 7;
static constexpr int CURRENT_DOT_SIZE = 3;
static constexpr int ICON_FONT_PIXEL_SIZE = 14;
static constexpr int ROW_HEIGHT = CELL_SIZE + CURRENT_DOT_SIZE + 3;
// NB: The sidebar's footer is as wide as the widest it holds, so the row asks for room for no more than a few icons,
//     the current one and the new space button among them, and shows those that fit.
static constexpr int MINIMUM_VISIBLE_CELLS = 2;
static constexpr auto TAB_MIME_TYPE = "application/x-ladybird-tab";

ElytraSpaceSwitcher::ElytraSpaceSwitcher(QWidget* parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_Hover);
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::NoFocus);
    setAccessibleName("Spaces");
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void ElytraSpaceSwitcher::set_spaces(Vector<Entry> entries, WebView::SidebarSpaceId current)
{
    m_entries = AK::move(entries);
    m_current = current;
    m_hovered_index = {};
    m_drop_index = {};
    for (auto const& entry : m_entries) {
        if (entry.id == current)
            setAccessibleDescription(QString("Current space: %1").arg(entry.name));
    }
    updateGeometry();
    update();
}

QSize ElytraSpaceSwitcher::sizeHint() const
{
    auto cells = static_cast<int>(m_entries.size()) + 1;
    return { (cells * CELL_SIZE) + ((cells - 1) * CELL_GAP), ROW_HEIGHT };
}

QSize ElytraSpaceSwitcher::minimumSizeHint() const
{
    auto cells = min(static_cast<int>(m_entries.size()) + 1, MINIMUM_VISIBLE_CELLS);
    return { (cells * CELL_SIZE) + ((cells - 1) * CELL_GAP), ROW_HEIGHT };
}

// The icons are centered in the row. If not all of them fit, the row shows those around the current space's, and the new
// space button keeps its place at the end.
Vector<ElytraSpaceSwitcher::Cell> ElytraSpaceSwitcher::visible_cells() const
{
    auto pitch = CELL_SIZE + CELL_GAP;
    auto capacity = max(1, (width() + CELL_GAP) / pitch);
    auto space_count = static_cast<int>(m_entries.size());
    auto shown_spaces = min(space_count, capacity - 1);

    int first = 0;
    if (shown_spaces < space_count) {
        auto current = 0;
        for (int i = 0; i < space_count; ++i) {
            if (m_entries[i].id == m_current)
                current = i;
        }
        first = clamp(current - (shown_spaces / 2), 0, space_count - shown_spaces);
    }

    auto total = ((shown_spaces + 1) * pitch) - CELL_GAP;
    auto x = (width() - total) / 2;
    Vector<Cell> cells;
    for (int i = first; i < first + shown_spaces; ++i) {
        cells.append({ i, QRect(x, 0, CELL_SIZE, CELL_SIZE) });
        x += pitch;
    }
    cells.append({ -1, QRect(x, 0, CELL_SIZE, CELL_SIZE) });
    return cells;
}

Optional<ElytraSpaceSwitcher::Cell> ElytraSpaceSwitcher::cell_at(QPoint position) const
{
    for (auto const& cell : visible_cells()) {
        if (cell.rect.adjusted(-CELL_GAP / 2, 0, CELL_GAP / 2, CURRENT_DOT_SIZE + 3).contains(position))
            return cell;
    }
    return {};
}

void ElytraSpaceSwitcher::set_hovered_index(Optional<int> index)
{
    if (m_hovered_index == index)
        return;
    m_hovered_index = index;
    update();
}

bool ElytraSpaceSwitcher::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        auto* help_event = static_cast<QHelpEvent*>(event);
        auto cell = cell_at(help_event->pos());
        if (!cell.has_value()) {
            QToolTip::hideText();
            return true;
        }
        if (cell->index < 0) {
            QToolTip::showText(help_event->globalPos(), "New Space", this, cell->rect);
            return true;
        }
        auto const& entry = m_entries[cell->index];
        auto text = entry.name;
        if (cell->index < 9) {
#if defined(AK_OS_MACOS)
            text += QString("  ⌃%1").arg(cell->index + 1);
#else
            text += QString("  Ctrl+Shift+%1").arg(cell->index + 1);
#endif
        }
        QToolTip::showText(help_event->globalPos(), text, this, cell->rect);
        return true;
    }
    return QWidget::event(event);
}

void ElytraSpaceSwitcher::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);

    auto palette = Theme::chrome_palette(*this);
    auto const& chrome = Theme::chrome(palette);
    auto is_active = ChromeStyle::window_activity(*this) == ChromeStyle::WindowActivity::Active;

    auto font = ChromeStyle::chrome_title_font();
    font.setPixelSize(ICON_FONT_PIXEL_SIZE);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);

    for (auto const& cell : visible_cells()) {
        QRectF rect = cell.rect;
        auto is_current = cell.index >= 0 && m_entries[cell.index].id == m_current;
        auto is_hovered = m_hovered_index == cell.index || m_drop_index == cell.index;

        // The current space sits on a tile like the selected tab's, and has a dot below it.
        if (is_current || is_hovered) {
            QPainterPath path;
            path.addRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), CELL_RADIUS, CELL_RADIUS);
            painter.fillPath(path, is_current ? chrome.toolbar : chrome.hover);
            if (is_current && chrome.active_tab_edge.alpha() > 0) {
                painter.setPen(QPen(chrome.active_tab_edge, 1));
                painter.drawPath(path);
            }
            if (m_drop_index == cell.index) {
                painter.setPen(QPen(Theme::accent(), 1.5));
                painter.drawPath(path);
            }
        }

        if (cell.index < 0) {
            auto icon_rect = QRect(0, 0, CHROME_ICON_CANVAS_SIZE, CHROME_ICON_CANVAS_SIZE);
            icon_rect.moveCenter(cell.rect.center());
            create_chrome_icon(ChromeIcon::NewTab, palette).paint(&painter, icon_rect);
            continue;
        }

        auto const& entry = m_entries[cell.index];
        painter.save();
        // The other spaces' icons are dimmed, like the tabs that aren't selected.
        if (!is_current && !is_hovered)
            painter.setOpacity(0.6);
        painter.setPen(is_active || is_current ? chrome.text : chrome.muted);
        painter.drawText(rect, Qt::AlignCenter | Qt::TextSingleLine, entry.icon);
        painter.restore();

        if (is_current) {
            auto dot_color = entry.color.value_or(chrome.text);
            QRectF dot { rect.center().x() - (CURRENT_DOT_SIZE / 2.0), rect.bottom() + 3, static_cast<qreal>(CURRENT_DOT_SIZE), static_cast<qreal>(CURRENT_DOT_SIZE) };
            painter.setPen(Qt::NoPen);
            painter.setBrush(dot_color);
            painter.drawEllipse(dot);
        }
    }
}

void ElytraSpaceSwitcher::mousePressEvent(QMouseEvent* event)
{
    // NB: The footer moves the window when pressed, so the row keeps its presses to itself.
    event->accept();
    if (event->button() != Qt::LeftButton)
        return;
    if (auto cell = cell_at(event->position().toPoint()); cell.has_value())
        m_pressed_index = cell->index;
}

void ElytraSpaceSwitcher::mouseMoveEvent(QMouseEvent* event)
{
    event->accept();
    auto cell = cell_at(event->position().toPoint());
    set_hovered_index(cell.has_value() ? Optional<int> { cell->index } : Optional<int> {});
}

void ElytraSpaceSwitcher::mouseReleaseEvent(QMouseEvent* event)
{
    event->accept();
    auto pressed = exchange(m_pressed_index, {});
    if (event->button() != Qt::LeftButton || !pressed.has_value())
        return;
    auto cell = cell_at(event->position().toPoint());
    if (!cell.has_value() || cell->index != *pressed)
        return;
    if (cell->index < 0) {
        if (on_new_space)
            on_new_space();
    } else if (on_space_selected) {
        on_space_selected(m_entries[cell->index].id);
    }
}

void ElytraSpaceSwitcher::leaveEvent(QEvent*)
{
    set_hovered_index({});
}

void ElytraSpaceSwitcher::contextMenuEvent(QContextMenuEvent* event)
{
    event->accept();
    if (!on_context_menu)
        return;
    auto cell = cell_at(event->pos());
    Optional<WebView::SidebarSpaceId> space;
    if (cell.has_value() && cell->index >= 0)
        space = m_entries[cell->index].id;
    on_context_menu(space, event->globalPos());
}

void ElytraSpaceSwitcher::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat(TAB_MIME_TYPE))
        event->acceptProposedAction();
}

void ElytraSpaceSwitcher::dragMoveEvent(QDragMoveEvent* event)
{
    auto cell = cell_at(event->position().toPoint());
    if (!event->mimeData()->hasFormat(TAB_MIME_TYPE) || !cell.has_value() || cell->index < 0 || !can_accept_tab_drop || !can_accept_tab_drop(m_entries[cell->index].id)) {
        m_drop_index = {};
        update();
        event->ignore();
        return;
    }
    m_drop_index = cell->index;
    update();
    event->acceptProposedAction();
}

void ElytraSpaceSwitcher::dragLeaveEvent(QDragLeaveEvent*)
{
    m_drop_index = {};
    update();
}

void ElytraSpaceSwitcher::dropEvent(QDropEvent* event)
{
    m_drop_index = {};
    update();
    auto cell = cell_at(event->position().toPoint());
    if (!event->mimeData()->hasFormat(TAB_MIME_TYPE) || !cell.has_value() || cell->index < 0 || !can_accept_tab_drop || !can_accept_tab_drop(m_entries[cell->index].id)) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    if (on_tab_dropped)
        on_tab_dropped(m_entries[cell->index].id);
}

}
