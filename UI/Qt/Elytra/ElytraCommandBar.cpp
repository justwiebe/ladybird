/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Parser.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Elytra/ElytraCommandBar.h>
#include <UI/Qt/Elytra/ElytraCommands.h>
#include <UI/Qt/Elytra/ElytraMiniWindow.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SuggestionProvider.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QApplication>
#include <QFontMetricsF>
#include <QFrame>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <QtMath>

#include <memory>

namespace Ladybird {

// The bar is as wide as the column of a Ladybird page's content, and narrower in a narrow window.
static constexpr int CARD_WIDTH = 640;
static constexpr int CARD_MINIMUM_WIDTH = 320;
static constexpr int CARD_SIDE_ROOM = 48;
static constexpr int FIELD_HEIGHT = 44;
static constexpr int FIELD_FONT_SIZE = 16;
// The rows are those of the address field's suggestions: 34 px, with the list's padding around them.
static constexpr int ROW_HEIGHT = 34;
static constexpr int ROW_RADIUS = 6;
static constexpr int ROW_HORIZONTAL_PADDING = 10;
static constexpr int ROW_ICON_SIZE = 16;
static constexpr int ROW_GAP = 10;
static constexpr int LIST_PADDING = 6;
static constexpr int SEPARATOR_INSET = 8;
static constexpr int LIST_MAX_HEIGHT = 9 * ROW_HEIGHT;
static constexpr size_t RESULT_LIMIT = 8;
static constexpr size_t TAB_RESULT_LIMIT = 200;
static constexpr size_t SUGGESTION_LIMIT = 8;
static constexpr size_t CLOSED_TAB_LIMIT = 10;
// The pages of the browsing history, the last visited first, that the sites suggested for an empty field come from.
static constexpr size_t SUGGESTED_HISTORY_LIMIT = 200;
static constexpr int HEADING_HEIGHT = 28;
// A window that takes longer than this to be activated doesn't open the bar any more.
static constexpr int WINDOW_ACTIVATION_TIMEOUT_MS = 3000;

// NB: A text's width is rarely a whole number of pixels, and a text elides once it's a fraction of one too wide, so the
//     width is rounded up. QFontMetrics rounds it to the nearest pixel, which leaves half of the texts too little room.
static int width_of_text(QString const& text, QFont const& font)
{
    return text.isEmpty() ? 0 : qCeil(QFontMetricsF(font).horizontalAdvance(text));
}

ElytraCommandBarRowLayout lay_out_elytra_command_bar_row(QRect const& room, QString const& title, QString const& detail, QString const& trailing, QFont const& title_font, QFont const& detail_font)
{
    auto elide = [](QString const& text, QFont const& font, Qt::TextElideMode mode, int width) {
        return width_of_text(text, font) <= width ? text : QFontMetricsF(font).elidedText(text, mode, width);
    };

    ElytraCommandBarRowLayout row;
    auto x = room.left();
    auto right = room.right() + 1;

    if (auto width = min(width_of_text(trailing, detail_font), room.width() / 3); width > 0) {
        row.trailing = elide(trailing, detail_font, Qt::ElideRight, width);
        row.trailing_rect = QRect(right - width, room.top(), width, room.height());
        right -= width + ROW_GAP;
    }

    auto title_width = min(width_of_text(title, title_font), detail.isEmpty() ? right - x : (right - x) * 2 / 3);
    row.title = elide(title, title_font, Qt::ElideRight, title_width);
    row.title_rect = QRect(x, room.top(), title_width, room.height());
    x += title_width + ROW_GAP;

    if (!detail.isEmpty() && right > x) {
        row.detail = elide(detail, detail_font, Qt::ElideMiddle, right - x);
        row.detail_rect = QRect(x, room.top(), right - x, room.height());
    }
    return row;
}

struct ElytraCommandBarRow {
    QIcon icon;
    QString title;
    QString detail;
    QString trailing;
    bool is_command { false };
    // The title of the section that the row starts, which shows above it.
    QString heading;
};

// The rows of results, painted like the address field's suggestions. The pointer highlights a row as it moves over it,
// and a click runs it.
class ElytraCommandBarList final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraCommandBarList(QWidget* parent)
        : QWidget(parent)
    {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAccessibleName("Results");
    }

    Function<void(size_t)> on_activate;
    Function<void(size_t)> on_hover;

    void set_rows(Vector<ElytraCommandBarRow> rows, Optional<size_t> selected)
    {
        m_rows = AK::move(rows);
        m_selected = selected;
        m_row_tops.clear();
        auto height = 0;
        for (auto const& row : m_rows) {
            if (!row.heading.isEmpty())
                height += HEADING_HEIGHT;
            m_row_tops.append(height);
            height += ROW_HEIGHT;
        }
        setFixedHeight(height);
        update();
    }

    void set_selected(Optional<size_t> selected)
    {
        m_selected = selected;
        update();
    }

    Optional<size_t> selected() const { return m_selected; }
    size_t row_count() const { return m_rows.size(); }
    QRect row_rect(size_t row) const { return { 0, m_row_tops[row], width(), ROW_HEIGHT }; }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto const& panel = Theme::panel();

        auto title_font = font();
        title_font.setPixelSize(13);
        auto detail_font = font();
        detail_font.setPixelSize(12);

        for (size_t index = 0; index < m_rows.size(); ++index) {
            auto const& row = m_rows[index];
            auto rect = row_rect(index);

            if (!row.heading.isEmpty()) {
                painter.setFont(detail_font);
                painter.setPen(panel.muted);
                painter.drawText(QRect(ROW_HORIZONTAL_PADDING, rect.top() - HEADING_HEIGHT, rect.width() - (2 * ROW_HORIZONTAL_PADDING), HEADING_HEIGHT), Qt::AlignVCenter | Qt::AlignLeft, row.heading);
            }

            if (m_selected == index) {
                QPainterPath path;
                path.addRoundedRect(QRectF(rect), ROW_RADIUS, ROW_RADIUS);
                painter.fillPath(path, panel.pressed);
            }

            auto x = rect.left() + ROW_HORIZONTAL_PADDING;
            QRect icon_rect { x, rect.center().y() - (ROW_ICON_SIZE / 2) + 1, ROW_ICON_SIZE, ROW_ICON_SIZE };
            if (row.is_command) {
                // A command shows the prompt that asks for commands.
                auto prompt_font = title_font;
                prompt_font.setPixelSize(15);
                prompt_font.setWeight(QFont::DemiBold);
                painter.setFont(prompt_font);
                painter.setPen(panel.muted);
                painter.drawText(icon_rect.adjusted(0, -2, 0, 0), Qt::AlignCenter, "›");
            } else {
                row.icon.paint(&painter, icon_rect);
            }
            x += ROW_ICON_SIZE + ROW_GAP;

            QRect room { x, rect.top(), rect.right() + 1 - ROW_HORIZONTAL_PADDING - x, rect.height() };
            auto text = lay_out_elytra_command_bar_row(room, row.title, row.detail, row.trailing, title_font, detail_font);
            painter.setFont(detail_font);
            painter.setPen(row.is_command ? panel.shortcut : panel.muted);
            painter.drawText(text.trailing_rect, Qt::AlignVCenter | Qt::AlignRight, text.trailing);
            painter.setPen(panel.muted);
            painter.drawText(text.detail_rect, Qt::AlignVCenter | Qt::AlignLeft, text.detail);
            painter.setFont(title_font);
            painter.setPen(panel.text);
            painter.drawText(text.title_rect, Qt::AlignVCenter | Qt::AlignLeft, text.title);
        }
    }

    Optional<size_t> row_at(QPoint position) const
    {
        if (!rect().contains(position))
            return {};
        for (size_t row = 0; row < m_rows.size(); ++row) {
            if (row_rect(row).contains(position))
                return row;
        }
        return {};
    }

    virtual void mouseMoveEvent(QMouseEvent* event) override
    {
        if (auto row = row_at(event->position().toPoint()); row.has_value() && row != m_selected && on_hover)
            on_hover(*row);
    }

    virtual void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        if (auto row = row_at(event->position().toPoint()); row.has_value() && on_activate)
            on_activate(*row);
    }

    Vector<ElytraCommandBarRow> m_rows;
    Vector<int> m_row_tops;
    Optional<size_t> m_selected;
};

static bool is_elytra_layout_setting()
{
    auto const& tab_settings = Application::settings().tab_settings();
    return tab_settings.vertical_tabs_enabled && tab_settings.everything_in_sidebar && tab_settings.sidebar_layout == WebView::SidebarLayout::Elytra;
}

bool ElytraCommandBar::is_available_in(BrowserWindow const& window)
{
    // NB: A mini window has no sidebar to be in the layout with.
    if (window.is_elytra_mini_window())
        return is_elytra_layout_setting();
    return window.tab_widget().elytra_chrome().is_elytra_layout();
}

static constexpr auto COMMAND_BAR_OBJECT_NAME = "LadybirdElytraCommandBarPopover";
static constexpr auto COMMAND_BAR_ACTION_OBJECT_NAME = "LadybirdElytraCommandBarAction";

// NB: The bar has no meta-object of its own to look it up by, so it goes by its name.
ElytraCommandBar* ElytraCommandBar::existing_for_window(BrowserWindow const& window)
{
    for (auto* child : window.children()) {
        if (child->objectName() == QLatin1StringView(COMMAND_BAR_OBJECT_NAME))
            return static_cast<ElytraCommandBar*>(child);
    }
    return nullptr;
}

ElytraCommandBar& ElytraCommandBar::for_window(BrowserWindow& window)
{
    if (auto* bar = existing_for_window(window))
        return *bar;
    return *new ElytraCommandBar(window);
}

ElytraCommandBar::ElytraCommandBar(BrowserWindow& window)
    : Popover(&window)
    , m_window(window)
    , m_commands(make<WebView::ElytraCommandRegistry>())
    , m_suggestion_provider(make<SuggestionProvider>(window.is_private()))
{
    setObjectName(COMMAND_BAR_OBJECT_NAME);
    setAccessibleName("Command Bar");
    card().setObjectName("LadybirdElytraCommandBar");
    card().setFixedWidth(CARD_WIDTH);

    auto* layout = new QVBoxLayout(&card());
    layout->setContentsMargins(6, 2, 6, 0);
    layout->setSpacing(0);

    m_field = new QLineEdit(&card());
    m_field->setObjectName("LadybirdElytraCommandBarField");
    m_field->setAccessibleName("Command Bar");
    m_field->setFixedHeight(FIELD_HEIGHT);
    m_field->installEventFilter(this);
    QObject::connect(m_field, &QLineEdit::textEdited, this, [this] { text_changed(); });
    layout->addWidget(m_field);

    auto* separator = new QFrame(&card());
    separator->setObjectName("LadybirdElytraCommandBarSeparator");
    separator->setFixedHeight(1);
    auto* separator_row = new QHBoxLayout;
    separator_row->setContentsMargins(SEPARATOR_INSET - 6, 0, SEPARATOR_INSET - 6, 0);
    separator_row->addWidget(separator);
    layout->addLayout(separator_row);

    m_list = new ElytraCommandBarList(&card());
    m_list->on_activate = [this](size_t index) { activate(index); };
    m_list->on_hover = [this](size_t index) {
        m_selection_is_explicit = true;
        m_list->set_selected(index);
        update_accessible_description();
    };

    m_scroll_area = new QScrollArea(&card());
    m_scroll_area->setObjectName("LadybirdElytraCommandBarList");
    m_scroll_area->setFrameShape(QFrame::NoFrame);
    m_scroll_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll_area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll_area->setWidgetResizable(true);
    m_scroll_area->setWidget(m_list);
    m_list->setAutoFillBackground(false);
    m_scroll_area->viewport()->setAutoFillBackground(false);
    m_scroll_area->setContentsMargins(0, LIST_PADDING, 0, LIST_PADDING);
    layout->addWidget(m_scroll_area);

    // NB: The separator and the list only show while there are rows, so the bar is the field alone until then.
    m_scroll_area->hide();
    separator->hide();
    QObject::connect(m_scroll_area->verticalScrollBar(), &QScrollBar::valueChanged, m_list, qOverload<>(&QWidget::update));

    m_suggestion_provider->on_suggestions = [this](WebView::AutocompleteQueryID query_id, Vector<WebView::AutocompleteSuggestion> suggestions, WebView::AutocompleteResultKind) {
        received_suggestions(query_id, AK::move(suggestions));
    };
}

ElytraCommandBar::~ElytraCommandBar()
{
    m_suggestion_provider->cancel();
}

void ElytraCommandBar::update_chrome_style()
{
    auto const& panel = Theme::panel();
    auto style = qformatted(R"(
QFrame#LadybirdElytraCommandBar {{
    color: {0};
    background: {1};
    border: 1px solid {2};
    border-radius: 12px;
}}

QLineEdit#LadybirdElytraCommandBarField {{
    color: {0};
    background: transparent;
    border: 0;
    padding: 0 6px;
    font-size: {4}px;
}}

QFrame#LadybirdElytraCommandBarSeparator {{
    background: {3};
    border: 0;
}}

QScrollArea#LadybirdElytraCommandBarList, QScrollArea#LadybirdElytraCommandBarList > QWidget {{
    background: transparent;
}}
)",
                     ChromeStyle::style_sheet_color(panel.text), ChromeStyle::style_sheet_color(panel.surface), ChromeStyle::style_sheet_color(panel.edge),
                     ChromeStyle::style_sheet_color(panel.separator_soft), FIELD_FONT_SIZE)
        + ChromeStyle::panel_text_selection_style_sheet({ "QLineEdit#LadybirdElytraCommandBarField" }, panel.text);
    if (styleSheet() != style)
        setStyleSheet(style);
    m_list->update();
}

void ElytraCommandBar::changeEvent(QEvent* event)
{
    Popover::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && isVisible())
        update_chrome_style();
}

void ElytraCommandBar::open(Purpose purpose, QString const& text)
{
    m_purpose = purpose;
    if (purpose == Purpose::EditLocation)
        m_location_tab = m_window.front_tab();
    else
        m_location_tab = purpose == Purpose::NewPane ? m_window.current_tab() : nullptr;
    m_seeded_text = purpose == Purpose::EditLocation ? text : QString {};
    m_selection_is_explicit = false;

    m_commands = make<WebView::ElytraCommandRegistry>();
    if (purpose != Purpose::SearchTabs && purpose != Purpose::NewPane)
        populate_elytra_commands(*m_commands, m_window, *this);

    m_suggestion_provider->cancel();
    m_query_id = 0;
    m_suggestions.clear();

    switch (purpose) {
    case Purpose::NewTab:
        m_field->setPlaceholderText("Search tabs, history and the web, or type > for commands");
        break;
    case Purpose::EditLocation:
        m_field->setPlaceholderText("Search or enter address");
        break;
    case Purpose::SearchTabs:
        m_field->setPlaceholderText("Search tabs");
        break;
    case Purpose::NewPane:
        m_field->setPlaceholderText("Choose a tab or a page to show beside this one");
        break;
    }

    update_chrome_style();
    m_field->setText(text);
    if (purpose == Purpose::EditLocation)
        m_field->selectAll();
    else
        m_field->end(false);
    text_changed();

    place_over_page();
    if (!isVisible())
        show();
    raise();
    m_field->setFocus();
}

void ElytraCommandBar::showEvent(QShowEvent* event)
{
    Popover::showEvent(event);
    m_field->setFocus();
}

void ElytraCommandBar::hideEvent(QHideEvent* event)
{
    m_suggestion_provider->cancel();
    m_query_id = 0;
    Popover::hideEvent(event);
}

void ElytraCommandBar::place_over_page()
{
    QWidget* page = m_window.current_tab();
    if (!page || page->width() <= 0 || page->height() <= 0)
        page = &m_window;
    QRect page_rect { page->mapToGlobal(QPoint(0, 0)), page->size() };

    auto width = clamp(page_rect.width() - CARD_SIDE_ROOM, CARD_MINIMUM_WIDTH, CARD_WIDTH);
    card().setFixedWidth(width);
    card().adjustSize();
    adjustSize();

    auto margins = layout()->contentsMargins();
    QPoint card_position { page_rect.center().x() - (width / 2), page_rect.top() + max(32, page_rect.height() / 6) };
    move(card_position - QPoint(margins.left(), margins.top()));
    set_anchor_point(QPoint(page_rect.center().x(), card_position.y()));
}

void ElytraCommandBar::text_changed()
{
    auto text = m_field->text().trimmed();
    auto asks_the_web = m_purpose != Purpose::SearchTabs && !text.isEmpty() && !text.startsWith(qstring_from_ak_string(MUST(String::from_utf8(WebView::ELYTRA_COMMAND_PREFIX))))
        && !(m_purpose == Purpose::EditLocation && m_field->text() == m_seeded_text);

    m_suggestion_provider->cancel();
    m_suggestions.clear();
    m_query_id = 0;
    if (asks_the_web) {
        m_query_id = m_next_query_id++;
        m_suggestion_provider->query(m_query_id, ak_string_from_qstring(text), SUGGESTION_LIMIT);
    }

    m_selection_is_explicit = false;
    update_results(false);
}

void ElytraCommandBar::received_suggestions(u64 query_id, Vector<WebView::AutocompleteSuggestion> suggestions)
{
    if (query_id != m_query_id)
        return;
    m_suggestions = AK::move(suggestions);
    update_results(true);
}

Vector<WebView::ElytraCommandBarTab> ElytraCommandBar::tab_candidates()
{
    m_tabs.clear();
    Vector<Tab*> tabs;
    for (int index = 0; index < m_window.tab_count(); ++index)
        tabs.append(m_window.tab_at(index));

    auto& spaces = m_window.elytra_spaces();
    auto labels_spaces = false;
    if (spaces.is_active()) {
        tabs.extend(spaces.hidden_tabs());
        labels_spaces = Application::sidebar_store().spaces().size() > 1;
    }

    auto recently_used_tabs = spaces.recently_used_tabs();
    Vector<WebView::ElytraCommandBarTab> candidates;
    for (auto* tab : tabs) {
        if (!tab || (m_purpose == Purpose::EditLocation && tab == m_location_tab))
            continue;
        if (m_purpose == Purpose::NewPane && (!m_location_tab || !m_window.elytra_splits().can_split(*m_location_tab, *tab)))
            continue;
        auto id = static_cast<u64>(reinterpret_cast<FlatPtr>(tab));
        m_tabs.set(id, tab);

        Optional<String> space_name;
        if (labels_spaces) {
            if (auto space_id = spaces.space_of(*tab); space_id.has_value()) {
                if (auto space = Application::sidebar_store().space(*space_id); space.has_value())
                    space_name = space->name;
            }
        }
        // NB: Only a loaded tab has an address field, which is what knows whether the tab's URL is hidden.
        auto url_is_hidden = tab->is_loaded() && tab->url_is_hidden();
        candidates.append({
            .id = id,
            .title = ak_string_from_qstring(tab->title()),
            .url = url_is_hidden ? String {} : tab->url().serialize(),
            .space_name = AK::move(space_name),
            .is_loaded = tab->is_loaded(),
            .is_favorite = m_window.elytra_sidebar().tab_is_favorite(*tab),
            .is_pinned = tab->is_pinned(),
            .is_current = tab == m_window.current_tab(),
            .is_blank = Application::settings().is_builtin_new_tab_page(tab->url()),
            .last_used = recently_used_tabs.find_first_index(tab).map([&](auto index) { return static_cast<u64>(recently_used_tabs.size() - index); }),
        });
    }
    return candidates;
}

// NB: A private window has a session of its own, and no history to take titles from.
Vector<WebView::ElytraCommandBarClosedTab> ElytraCommandBar::closed_tab_candidates() const
{
    Vector<WebView::ElytraCommandBarClosedTab> candidates;
    for (auto const& unit : m_window.session().recently_closed_units(CLOSED_TAB_LIMIT)) {
        if (unit.was_window) {
            candidates.append({
                .id = unit.id,
                .title = unit.tab_count == 1 ? "Window with 1 tab"_string : MUST(String::formatted("Window with {} tabs", unit.tab_count)),
                .url = {},
            });
            continue;
        }
        auto entry = m_window.history_entry_for_url(unit.active_url);
        candidates.append({
            .id = unit.id,
            .title = entry.has_value() ? entry->title.value_or({}) : String {},
            .url = unit.active_url.serialize(),
            .favicon_png = entry.has_value() ? entry->favicon_png : Optional<ByteBuffer> {},
        });
    }
    return candidates;
}

Vector<WebView::ElytraCommandBarResult> ElytraCommandBar::suggested_results(ReadonlySpan<WebView::ElytraCommandBarTab> tabs) const
{
    // NB: A private window suggests nothing from the history of the others, and records none.
    Vector<WebView::HistoryEntry> history;
    if (m_window.is_private() == WebView::IsPrivate::No)
        history = Application::history_store().list_entries({}, 0, SUGGESTED_HISTORY_LIMIT, { .with_favicons = false });

    auto results = WebView::suggest_elytra_command_bar_results({ .tabs = tabs, .history = history, .now = UnixDateTime::now() });
    for (auto& result : results) {
        if (result.kind != WebView::ElytraCommandBarResultKind::History)
            continue;
        if (auto url = URL::Parser::basic_parse(result.text_to_load); url.has_value()) {
            if (auto entry = m_window.history_entry_for_url(*url); entry.has_value())
                result.favicon_png = AK::move(entry->favicon_png);
        }
    }
    return results;
}

static bool is_same_result(WebView::ElytraCommandBarResult const& a, WebView::ElytraCommandBarResult const& b)
{
    return a.kind == b.kind && a.tab_id == b.tab_id && a.closed_tab_id == b.closed_tab_id && a.command_id == b.command_id && a.text_to_load == b.text_to_load;
}

static QString hint_of_command(WebView::ElytraCommandBarResult const& result)
{
    if (result.state.is_empty() || result.shortcut.is_empty())
        return qstring_from_ak_string(result.state.is_empty() ? result.shortcut : result.state);
    return qformatted("{} · {}", result.state, result.shortcut);
}

void ElytraCommandBar::update_results(bool keep_selection)
{
    Optional<WebView::ElytraCommandBarResult> previously_selected;
    if (keep_selection && m_selection_is_explicit) {
        if (auto selected = m_list->selected(); selected.has_value() && *selected < m_results.size())
            previously_selected = m_results[*selected];
    }

    auto tabs = tab_candidates();
    auto is_suggesting = m_purpose != Purpose::SearchTabs && m_field->text().trimmed().isEmpty();
    if (is_suggesting) {
        m_results = suggested_results(tabs);
    } else if (m_purpose == Purpose::EditLocation && m_field->text() == m_seeded_text) {
        m_results.clear();
    } else {
        auto text = ak_string_from_qstring(m_field->text());
        Vector<WebView::ElytraCommandBarClosedTab> closed_tabs;
        if (m_purpose == Purpose::SearchTabs)
            closed_tabs = closed_tab_candidates();
        m_results = WebView::rank_elytra_command_bar_results({
            .text = text,
            .mode = m_purpose == Purpose::SearchTabs ? WebView::ElytraCommandBarMode::TabsOnly : WebView::ElytraCommandBarMode::Everything,
            .tabs = tabs,
            .commands = m_commands.ptr(),
            .suggestions = m_suggestions,
            .closed_tabs = closed_tabs,
            .limit = m_purpose == Purpose::SearchTabs ? TAB_RESULT_LIMIT : RESULT_LIMIT,
        });
    }

    auto const& panel = Theme::panel();
    Vector<ElytraCommandBarRow> rows;
    auto has_closed_tab = false;
    for (auto const& result : m_results) {
        ElytraCommandBarRow row;
        row.title = qstring_from_ak_string(result.title);
        row.detail = qstring_from_ak_string(result.detail);
        row.is_command = result.kind == WebView::ElytraCommandBarResultKind::Command;

        if (result.tab_id.has_value()) {
            auto tab = m_tabs.get(*result.tab_id).value_or(nullptr);
            if (tab)
                row.icon = tab->favicon_on_panel();
            auto is_loaded = tab && tab->is_loaded();
            if (is_loaded || m_purpose == Purpose::NewPane)
                row.trailing = tab_hint();
            else if (result.kind == WebView::ElytraCommandBarResultKind::Favorite)
                row.trailing = "Favorite";
            else if (result.kind == WebView::ElytraCommandBarResultKind::PinnedItem)
                row.trailing = "Pinned";
            if (result.space_name.has_value())
                row.trailing = row.trailing.isEmpty() ? qstring_from_ak_string(*result.space_name) : row.trailing + " · " + qstring_from_ak_string(*result.space_name);
        } else if (row.is_command) {
            row.trailing = hint_of_command(result);
        } else {
            if (result.favicon_png.has_value() && !result.favicon_png->is_empty())
                row.icon = favicon_from_png(result.favicon_png->bytes(), ROW_ICON_SIZE);
            if (result.kind == WebView::ElytraCommandBarResultKind::RecentlyClosed) {
                row.trailing = "Reopen";
                if (!exchange(has_closed_tab, true))
                    row.heading = "Recently Closed";
            }
            if (result.kind == WebView::ElytraCommandBarResultKind::Search)
                row.icon = create_chrome_icon(ChromeIcon::Search, panel.muted);
            else if (result.kind == WebView::ElytraCommandBarResultKind::Bookmark)
                row.trailing = "Bookmark";
        }
        if (row.icon.isNull() && !row.is_command)
            row.icon = create_chrome_icon(result.kind == WebView::ElytraCommandBarResultKind::Bookmark ? ChromeIcon::Star : ChromeIcon::Globe, panel.muted);
        rows.append(AK::move(row));
    }

    // The top row is selected, unless the user picked another that is still there. In a bar that edits a tab's address,
    // Return is about that tab, so nothing is selected before something is typed.
    Optional<size_t> selected;
    if (!m_results.is_empty() && !(is_suggesting && m_purpose == Purpose::EditLocation))
        selected = 0;
    auto kept_selection = false;
    if (previously_selected.has_value()) {
        for (size_t index = 0; index < m_results.size() && !kept_selection; ++index) {
            if (is_same_result(m_results[index], *previously_selected)) {
                selected = index;
                kept_selection = true;
            }
        }
    }
    m_selection_is_explicit = kept_selection;

    m_list->set_rows(AK::move(rows), selected);
    auto has_rows = !m_results.is_empty();
    m_scroll_area->setVisible(has_rows);
    if (auto* separator = card().findChild<QFrame*>("LadybirdElytraCommandBarSeparator"))
        separator->setVisible(has_rows);
    m_scroll_area->setFixedHeight(min(LIST_MAX_HEIGHT, m_list->height()) + (2 * LIST_PADDING));
    if (selected.has_value())
        m_scroll_area->ensureVisible(0, m_list->row_rect(*selected).center().y(), 0, ROW_HEIGHT);
    update_accessible_description();

    card().adjustSize();
    adjustSize();
}

Optional<size_t> ElytraCommandBar::selected_index() const
{
    return m_list->selected();
}

void ElytraCommandBar::move_selection(int delta)
{
    if (m_results.is_empty())
        return;
    auto current = static_cast<int>(m_list->selected().value_or(delta > 0 ? -1 : m_results.size()));
    auto next = clamp(current + delta, 0, static_cast<int>(m_results.size()) - 1);
    m_selection_is_explicit = true;
    m_list->set_selected(static_cast<size_t>(next));
    m_scroll_area->ensureVisible(0, m_list->row_rect(next).center().y(), 0, ROW_HEIGHT);
    update_accessible_description();
}

void ElytraCommandBar::complete_selected()
{
    auto selected = m_list->selected();
    if (!selected.has_value() || *selected >= m_results.size())
        return;
    m_field->setText(qstring_from_ak_string(m_results[*selected].completion));
    m_field->end(false);
    text_changed();
}

void ElytraCommandBar::update_accessible_description()
{
    auto selected = m_list->selected();
    if (!selected.has_value() || *selected >= m_results.size()) {
        m_field->setAccessibleDescription({});
        return;
    }
    auto const& result = m_results[*selected];
    auto description = qstring_from_ak_string(result.title);
    if (result.switches_to_tab())
        description = qformatted("{}, {}", result.title, tab_hint());
    else if (result.closed_tab_id.has_value())
        description = qformatted("{}, Reopen", result.title);
    else if (auto hint = hint_of_command(result); !hint.isEmpty())
        description = qformatted("{}, {}", description, hint);
    m_field->setAccessibleDescription(description);
}

void ElytraCommandBar::activate_selected()
{
    if (auto selected = m_list->selected(); selected.has_value() && *selected < m_results.size()) {
        activate(*selected);
        return;
    }

    auto text = m_field->text().trimmed();
    auto is_command_text = text.startsWith(qstring_from_ak_string(MUST(String::from_utf8(WebView::ELYTRA_COMMAND_PREFIX))));
    if (text.isEmpty() || is_command_text || m_purpose == Purpose::SearchTabs || (m_purpose == Purpose::EditLocation && m_field->text() == m_seeded_text)) {
        close();
        return;
    }
    close_immediately();
    load_text(text);
}

void ElytraCommandBar::activate(size_t index)
{
    if (index >= m_results.size())
        return;
    auto result = m_results[index];
    close_immediately();

    if (result.tab_id.has_value()) {
        if (auto tab = m_tabs.get(*result.tab_id).value_or(nullptr))
            switch_to_tab(*tab);
        return;
    }
    if (result.closed_tab_id.has_value()) {
        Application::the().reopen_recently_closed_tab(&m_window, *result.closed_tab_id);
        return;
    }
    if (result.command_id.has_value()) {
        run_command(*result.command_id);
        return;
    }
    load_text(qstring_from_ak_string(result.text_to_load));
}

QString ElytraCommandBar::tab_hint() const
{
    return m_purpose == Purpose::NewPane ? "Open in Split View" : "Switch to Tab";
}

void ElytraCommandBar::switch_to_tab(Tab& tab)
{
    if (m_purpose == Purpose::NewPane) {
        if (m_location_tab)
            m_window.elytra_splits().split(*m_location_tab, tab);
        return;
    }
    auto& spaces = m_window.elytra_spaces();
    if (spaces.tab_is_hidden(tab)) {
        if (auto space_id = spaces.space_of(tab); space_id.has_value())
            spaces.switch_to_space(*space_id, ElytraSpaces::Transition::None);
    }
    if (auto index = m_window.tab_index(&tab); index >= 0)
        m_window.activate_tab(index);
}

void ElytraCommandBar::load_text(QString const& text)
{
    auto input = ak_string_from_qstring(text);
    Tab* tab = m_purpose == Purpose::EditLocation ? m_location_tab.data() : nullptr;
    if (m_purpose == Purpose::NewPane && m_location_tab) {
        // NB: The page beside it stays shown, as the new tab is only selected as a pane.
        tab = &m_window.create_new_tab(Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
        m_window.elytra_splits().split(*m_location_tab, *tab);
    }
    if (!tab || !tab->is_loaded())
        tab = &m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    tab->view().load_from_user_input(input.bytes_as_string_view());
    tab->view().setFocus();
}

void ElytraCommandBar::run_command(String const& id)
{
    // NB: A command may open the bar again, which fills its registry anew, or close the window, so the registry it ran
    //     from stays with this call.
    auto commands = AK::move(m_commands);
    m_commands = make<WebView::ElytraCommandRegistry>();
    commands->run(id);
}

bool ElytraCommandBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_field && event->type() == QEvent::KeyPress) {
        auto& key_event = *static_cast<QKeyEvent*>(event);
        auto modifiers = key_event.modifiers() & ~Qt::KeypadModifier;
        switch (key_event.key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
            move_selection(key_event.key() == Qt::Key_Up ? -1 : 1);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            activate_selected();
            return true;
        case Qt::Key_Tab:
            if (modifiers == Qt::NoModifier) {
                complete_selected();
                return true;
            }
            break;
        case Qt::Key_Backtab:
            return true;
        case Qt::Key_Escape:
            close();
            return true;
        default:
            break;
        }
    }
    return Popover::eventFilter(watched, event);
}

static QKeySequence command_bar_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::Key_T);
}

// NB: Ctrl/Cmd+Shift+N is a new private window, and Ctrl/Cmd+N a new window.
static QKeySequence blank_tab_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N);
}

// A new window isn't active yet, and a popup of a window that isn't doesn't get the keyboard. A window opens one bar at
// most once it is.
static void run_once_active(BrowserWindow& window, Function<void()> callback)
{
    static constexpr auto PENDING_OPENING_NAME = "LadybirdElytraPendingCommandBar";
    delete window.findChild<QObject*>(PENDING_OPENING_NAME, Qt::FindDirectChildrenOnly);
    if (window.isActiveWindow()) {
        callback();
        return;
    }

    auto* pending = new QObject(&window);
    pending->setObjectName(PENDING_OPENING_NAME);
    auto shared_callback = std::make_shared<Function<void()>>(AK::move(callback));
    QObject::connect(qApp, &QGuiApplication::focusWindowChanged, pending, [pending, window = &window, shared_callback](QWindow* focus_window) {
        if (!focus_window || focus_window != window->windowHandle())
            return;
        pending->deleteLater();
        QTimer::singleShot(0, window, [window, shared_callback] {
            if (window->isActiveWindow() && !QApplication::activePopupWidget())
                (*shared_callback)();
        });
    });
    QTimer::singleShot(WINDOW_ACTIVATION_TIMEOUT_MS, pending, &QObject::deleteLater);
}

// The tabs that a mini window opens are those of the last used window with tabs, so the bar opens there.
static void open_bar_in_window_with_tabs(BrowserWindow& mini_window, ElytraCommandBar::Purpose purpose)
{
    auto* window = ElytraMiniWindow::window_with_tabs(&mini_window);
    if (!window) {
        // NB: A new window opens the bar on its new tab.
        Application::the().open_new_window(mini_window.is_private());
        return;
    }
    window->bring_to_front();
    run_once_active(*window, [window, purpose] {
        if (ElytraCommandBar::is_available_in(*window))
            ElytraCommandBar::for_window(*window).open(purpose);
    });
}

QAction* create_elytra_command_bar_action(QObject& parent)
{
    auto* action = create_action(parent, "Command &Bar…"sv, [] {
        auto* window = Application::the().active_window_if_any();
        if (window && window->is_elytra_mini_window())
            open_bar_in_window_with_tabs(*window, ElytraCommandBar::Purpose::NewTab);
        else if (window && ElytraCommandBar::is_available_in(*window))
            ElytraCommandBar::for_window(*window).open(ElytraCommandBar::Purpose::NewTab);
        else if (window)
            window->open_new_tab();
        else
            Application::the().new_tab_action()->trigger();
    });
    action->setObjectName(COMMAND_BAR_ACTION_OBJECT_NAME);
    return action;
}

void update_elytra_command_bar_actions(QAction& command_bar_action, QAction& new_tab_action)
{
    auto is_elytra_layout = is_elytra_layout_setting();
    command_bar_action.setVisible(is_elytra_layout);
    command_bar_action.setShortcut(is_elytra_layout ? command_bar_shortcut() : QKeySequence());
    new_tab_action.setShortcut(is_elytra_layout ? blank_tab_shortcut() : command_bar_shortcut());
    update_elytra_mini_window_action();

    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* window = as_if<BrowserWindow>(widget))
            update_elytra_new_tab_button(*window);
    }
}

void update_elytra_new_tab_button(BrowserWindow& window)
{
    auto* action = Application::the().new_tab_action();
    if (is_elytra_layout_setting()) {
        for (auto* window_action : window.actions()) {
            if (window_action->objectName() == QLatin1StringView(COMMAND_BAR_ACTION_OBJECT_NAME))
                action = window_action;
        }
    }
    window.tab_widget().set_new_tab_action(action);
}

static BrowserWindow* window_with_command_bar()
{
    auto* window = Application::the().active_window_if_any();
    if (!window || !ElytraCommandBar::is_available_in(*window))
        return nullptr;
    return window;
}

static QString editing_text_of(Tab const& tab)
{
    // NB: Only a loaded tab has an address field. The new tab page's address is never shown.
    if ((tab.is_loaded() && tab.url_is_hidden()) || Application::settings().is_builtin_new_tab_page(tab.url()))
        return {};
    return qstring_from_ak_string(WebView::url_for_editing(tab.url()));
}

bool open_elytra_command_bar_for_location()
{
    auto* window = window_with_command_bar();
    auto* tab = window ? window->front_tab() : nullptr;
    if (!tab)
        return false;
    ElytraCommandBar::for_window(*window).open(ElytraCommandBar::Purpose::EditLocation, editing_text_of(*tab));
    return true;
}

bool open_elytra_command_bar_for_tabs()
{
    auto* window = window_with_command_bar();
    if (!window)
        return false;
    if (window->is_elytra_mini_window()) {
        open_bar_in_window_with_tabs(*window, ElytraCommandBar::Purpose::SearchTabs);
        return true;
    }
    ElytraCommandBar::for_window(*window).open(ElytraCommandBar::Purpose::SearchTabs);
    return true;
}

bool elytra_command_bar_takes_location_edit_event(Tab& tab, QEvent& event)
{
    if (event.type() != QEvent::MouseButtonPress && event.type() != QEvent::MouseButtonDblClick)
        return false;
    if (static_cast<QMouseEvent&>(event).button() != Qt::LeftButton)
        return false;

    auto& location_edit = tab.location_edit();
    // NB: A field that already has the keyboard, as in a new tab, is being edited, and keeps its clicks.
    if (location_edit.hasFocus())
        return false;
    auto* window = as_if<BrowserWindow>(location_edit.window());
    if (!window || !ElytraCommandBar::is_available_in(*window) || window->front_tab() != &tab)
        return false;

    ElytraCommandBar::for_window(*window).open(ElytraCommandBar::Purpose::EditLocation, editing_text_of(tab));
    return true;
}

static void open_bar_on_address_of(BrowserWindow& window, Tab& tab)
{
    auto text = editing_text_of(tab);
    // NB: A new tab's address stays out of its field until the field loses the keyboard, which it never gets here.
    if (tab.url_is_hidden()) {
        tab.set_url_is_hidden(false);
        if (auto url = tab.location_edit().url(); url.has_value())
            tab.location_edit().set_url(URL::URL { *url });
    }
    ElytraCommandBar::for_window(window).open(ElytraCommandBar::Purpose::EditLocation, text);
}

// NB: This is asked for by whoever would give the field the keyboard, rather than when the field gets it. Qt gives the
//     focus back to where it was once the bar closes, which must not open the bar again, and a user who moves through
//     the window with Tab only passes the field.
bool open_elytra_command_bar_for_location_editor(Tab& tab)
{
    auto* window = as_if<BrowserWindow>(tab.window());
    if (!window || !tab.is_loaded() || !ElytraCommandBar::is_available_in(*window) || window->front_tab() != &tab)
        return false;
    run_once_active(*window, [window, tab = QPointer(&tab)] {
        if (tab && tab->is_loaded() && window->front_tab() == tab)
            open_bar_on_address_of(*window, *tab);
    });
    return true;
}

}
