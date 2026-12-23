/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QColor>
#include <QPalette>
#include <QRect>

class QPainter;

namespace Ladybird {

// The tab bar's and the tab widget's metrics that the Elytra layout's parts of them share, so that they keep to the
// tab bar's rows and the sidebar's insets as upstream changes them.
// NB: TabBar.cpp fills this in (see elytra_tab_bar_metrics()), as the metrics are its own.
struct ElytraTabBarMetrics {
    // The tab bar's rows.
    int row_height { 0 };
    qreal row_radius { 0 };
    int bar_end_room { 0 };
    int pinned_tabs_separator_height { 0 };
    int pinned_tabs_separator_inset { 0 };
    int card_shape_horizontal_inset { 0 };
    int content_leading_inset { 0 };
    int content_horizontal_inset { 0 };
    int content_gap { 0 };
    int content_button_gap { 0 };
    qreal button_radius { 0 };
    int fading_title_end_width { 0 };
    int loading_favicon_size { 0 };
    qreal unloaded_favicon_opacity { 0 };
    QRect (*card_shape_rect)(QRect const&) { nullptr };
    QRectF (*card_shape_rect_f)(QRectF const&) { nullptr };
    QColor (*hover_surface)(QPalette const&, qreal hover_progress) { nullptr };
    void (*paint_selected_card)(QPainter&, QPalette const&, QRectF const& card, qreal radius) { nullptr };

    // The sidebar's top row and footer.
    int sidebar_content_inset { 0 };
    int expanded_sidebar_side_margin { 0 };
    int toggle_button_size { 0 };
    int all_tabs_button_leading_gap { 0 };
    int ladybird_button_focus_ring_room { 0 };
};

ElytraTabBarMetrics const& elytra_tab_bar_metrics();

}
