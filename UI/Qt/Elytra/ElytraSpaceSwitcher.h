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

#include <QRect>
#include <QString>
#include <QWidget>

namespace Ladybird {

// The row of space icons at the foot of the Elytra layout's sidebar, with a button for a new space at its end. The
// current space's icon sits on a tile, with a dot below it, so it is marked by more than its color. A tab dragged onto
// an icon moves to that space.
class ElytraSpaceSwitcher final : public QWidget {
    Q_OBJECT

public:
    AK_ALLOC_WITH_KMALLOC;

    struct Entry {
        WebView::SidebarSpaceId id { 0 };
        QString icon;
        QString name;
        Optional<QColor> color;
    };

    explicit ElytraSpaceSwitcher(QWidget* parent = nullptr);

    void set_spaces(Vector<Entry>, WebView::SidebarSpaceId current);

    Function<void(WebView::SidebarSpaceId)> on_space_selected;
    Function<void(Optional<WebView::SidebarSpaceId>, QPoint global_position)> on_context_menu;
    Function<void()> on_new_space;
    // Whether the tab being dragged can move to the space. The row takes no other drop, so a tab that can't move there
    // ends its drag as it would anywhere else.
    Function<bool(WebView::SidebarSpaceId)> can_accept_tab_drop;
    Function<void(WebView::SidebarSpaceId)> on_tab_dropped;

    virtual QSize sizeHint() const override;
    virtual QSize minimumSizeHint() const override;

private:
    virtual bool event(QEvent*) override;
    virtual void paintEvent(QPaintEvent*) override;
    virtual void mousePressEvent(QMouseEvent*) override;
    virtual void mouseMoveEvent(QMouseEvent*) override;
    virtual void mouseReleaseEvent(QMouseEvent*) override;
    virtual void leaveEvent(QEvent*) override;
    virtual void contextMenuEvent(QContextMenuEvent*) override;
    virtual void dragEnterEvent(QDragEnterEvent*) override;
    virtual void dragMoveEvent(QDragMoveEvent*) override;
    virtual void dragLeaveEvent(QDragLeaveEvent*) override;
    virtual void dropEvent(QDropEvent*) override;

    // The cells that fit, in order: the spaces' icons, then the new space button, which index -1 stands for.
    struct Cell {
        int index { -1 };
        QRect rect;
    };
    Vector<Cell> visible_cells() const;
    Optional<Cell> cell_at(QPoint) const;
    void set_hovered_index(Optional<int>);

    Vector<Entry> m_entries;
    WebView::SidebarSpaceId m_current { 0 };
    Optional<int> m_hovered_index;
    Optional<int> m_pressed_index;
    Optional<int> m_drop_index;
};

}
