/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Theme.h>

#include <QColor>
#include <QPalette>

class QWidget;

namespace Ladybird::Elytra {

// The color a space stands for: the base color of the color theme it is named after, or none for Neutral.
Optional<QColor> space_base_color(WebView::ColorTheme);

// A window of the Elytra layout tints its chrome's surfaces with the color of the space it shows. The tint keeps each
// surface's lightness, at a low saturation, so contrast stays as it is, and it never reaches the accent, which still
// marks focus and selection alone. With increased contrast, the chrome stays neutral, as it does for color themes.
void set_space_tint(QWidget& window, Optional<WebView::ColorTheme>);

// Hooks for Theme: a window's chrome palette carries its space's tint, and the chrome colors of a palette that carries
// one are tinted with it.
void mark_palette_with_space_tint(QPalette&, QWidget const& widget);
Theme::ChromeColors const* space_tinted_chrome(QPalette const&);

}
