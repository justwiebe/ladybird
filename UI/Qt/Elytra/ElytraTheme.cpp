/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/NeverDestroyed.h>
#include <UI/Qt/Elytra/ElytraTheme.h>

#include <QVariant>
#include <QWidget>

namespace Ladybird::Elytra {

static constexpr auto SPACE_TINT_PROPERTY = "ladybirdElytraSpaceTint";

// How saturated the chrome's surfaces are in the space's hue. Lower than a color theme's, as the space's color is a
// reminder of where the user is rather than the browser's own look, and lower still on the dark surfaces, where a
// saturated violet would look like a private window.
static constexpr float LIGHT_SURFACE_SATURATION = 0.18f;
static constexpr float DARK_SURFACE_SATURATION = 0.11f;

// NB: A palette is marked with the space's tint by its disabled visited-link color, which nothing in the chrome uses,
//     at an alpha that no theme color has.
static constexpr int TINT_MARKER_ALPHA = 254;

Optional<QColor> space_base_color(WebView::ColorTheme color)
{
    // NB: These are the color themes' base colors (see Theme.cpp).
    switch (color) {
    case WebView::ColorTheme::Neutral:
        return {};
    case WebView::ColorTheme::Harbor:
        return QColor::fromRgb(0x2f6fd6);
    case WebView::ColorTheme::Glacier:
        return QColor::fromRgb(0x1798b8);
    case WebView::ColorTheme::Lagoon:
        return QColor::fromRgb(0x12957f);
    case WebView::ColorTheme::Moss:
        return QColor::fromRgb(0x3b8f3e);
    case WebView::ColorTheme::Saffron:
        return QColor::fromRgb(0xc99500);
    case WebView::ColorTheme::Copper:
        return QColor::fromRgb(0xd0631c);
    case WebView::ColorTheme::Cherry:
        return QColor::fromRgb(0xd1344b);
    case WebView::ColorTheme::Blossom:
        return QColor::fromRgb(0xd2459a);
    case WebView::ColorTheme::Lavender:
        return QColor::fromRgb(0x7563d4);
    }
    VERIFY_NOT_REACHED();
}

void set_space_tint(QWidget& window, Optional<WebView::ColorTheme> color)
{
    auto base = color.has_value() ? space_base_color(*color) : Optional<QColor> {};
    window.setProperty(SPACE_TINT_PROPERTY, base.has_value() ? QVariant(*base) : QVariant());
}

void mark_palette_with_space_tint(QPalette& palette, QWidget const& widget)
{
    auto const* window = widget.window();
    if (!window)
        return;
    auto tint = window->property(SPACE_TINT_PROPERTY);
    if (!tint.isValid())
        return;
    auto color = tint.value<QColor>();
    color.setAlpha(TINT_MARKER_ALPHA);
    palette.setColor(QPalette::Disabled, QPalette::LinkVisited, color);
}

static void tint_surface(QColor& color, QColor const& tint, float saturation)
{
    // NB: Translucent fills, such as hovers, stay neutral and take on the tint of the surface below.
    if (color.alpha() != 255)
        return;
    color = QColor::fromHslF(tint.hslHueF(), saturation, color.lightnessF());
}

Theme::ChromeColors const* space_tinted_chrome(QPalette const& palette)
{
    auto marker = palette.color(QPalette::Disabled, QPalette::LinkVisited);
    if (marker.alpha() != TINT_MARKER_ALPHA || Theme::has_increased_contrast())
        return nullptr;

    auto const& base = Theme::chrome();
    auto tint = marker;
    tint.setAlpha(255);
    auto key = (static_cast<u64>(tint.rgb()) << 32) ^ base.sidebar.rgba() ^ (static_cast<u64>(base.strip.rgba()) << 8) ^ (Theme::is_dark() ? 1u : 0u);

    static NeverDestroyed<HashMap<u64, Theme::ChromeColors>> cache;
    if (auto cached = cache->find(key); cached != cache->end())
        return &cached->value;
    // NB: The cache only grows as the color theme, the appearance or the spaces' colors change.
    if (cache->size() > 64)
        cache->clear();

    auto colors = base;
    auto saturation = Theme::is_dark() ? DARK_SURFACE_SATURATION : LIGHT_SURFACE_SATURATION;
    // The selected tab and the address field, which use the toolbar's and the focused field's colors, stay neutral, so
    // they stand out from the tinted sidebar around them.
    for (auto* surface : { &colors.strip, &colors.sidebar, &colors.separator, &colors.divider })
        tint_surface(*surface, tint, saturation);
    cache->set(key, colors);
    return &cache->find(key)->value;
}

}
