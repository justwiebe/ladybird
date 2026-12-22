/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/SidebarStore.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Elytra/ElytraPeek.h>
#include <UI/Qt/Elytra/ElytraSidebar.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Elytra/ElytraSplits.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/PageHost.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WheelInput.h>
#include <UI/Qt/WindowToolbar.h>

#include <QApplication>
#include <QBoxLayout>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolButton>
#include <QWheelEvent>

#if defined(AK_OS_MACOS)
#    include <UI/Qt/MacWindow.h>
#endif
#if defined(USE_DIRECTX)
#    include <UI/Qt/FloatingSurfaceLayer.h>
#endif

namespace Ladybird {

static constexpr int CARD_CORNER_RADIUS = 12;
static constexpr int HEADER_HEIGHT = 36;
static constexpr int HEADER_ICON_SIZE = 16;
static constexpr int CARD_MAXIMUM_WIDTH = 1280;
// The room around the card grows with the page, between these.
static constexpr int SIDE_ROOM_MINIMUM = 24;
static constexpr int SIDE_ROOM_MAXIMUM = 96;
static constexpr int TOP_ROOM_MINIMUM = 16;
static constexpr int TOP_ROOM_MAXIMUM = 40;
static constexpr int DIM_OPACITY = 90;

// What dims the page behind the card, and keeps the pointer from it. A click closes the Peek.
class ElytraPeekScrim final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraPeekScrim(QWidget& parent)
        : QWidget(&parent)
    {
        setObjectName("LadybirdElytraPeekScrim");
#if defined(AK_OS_MACOS)
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
#endif
        setAttribute(Qt::WA_TranslucentBackground);
        setCursor(Qt::ArrowCursor);
        // NB: What is dragged onto the page behind is not for the page either.
        setAcceptDrops(true);
        hide();
    }

    Function<void()> on_click;

    // The page is a card with rounded corners itself, unless it fills the window.
    void set_corner_radius(qreal radius)
    {
#if defined(AK_OS_MACOS)
        round_appkit_view_corners(*this, radius, Qt::transparent);
#else
        (void)radius;
#endif
    }

private:
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
#if defined(AK_OS_MACOS)
        // NB: The scrim's native view shows its part of the window's backing store, which nothing else paints or clears,
        //     as the page behind paints on screen. So this replaces what an earlier scrim left there, or each would be
        //     darker than the one before.
        painter.setCompositionMode(QPainter::CompositionMode_Source);
#endif
        painter.fillRect(rect(), QColor(0, 0, 0, DIM_OPACITY));
    }

    virtual void mousePressEvent(QMouseEvent* event) override { event->accept(); }
    virtual void mouseReleaseEvent(QMouseEvent* event) override
    {
        event->accept();
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && on_click)
            on_click();
    }
    virtual void wheelEvent(QWheelEvent* event) override { event->accept(); }
    virtual void contextMenuEvent(QContextMenuEvent* event) override { event->accept(); }
};

// The card is a native child of the window on macOS, like the scrim under it, so both stack above the page. The Peek's
// view is a native child of the card, and the page host of its own puts its page into the card's view, which clips the
// page to the card's rounded corners.
class ElytraPeekCard final : public QFrame {
public:
    AK_ALLOC_WITH_KMALLOC;

    ElytraPeekCard(TabWidget& parent, Tab& owner, Tab& tab)
        : QFrame(&parent)
        , m_tab_widget(parent)
        , m_owner(&owner)
        , m_tab(&tab)
        , m_scrim(new ElytraPeekScrim(parent))
    {
        setObjectName("LadybirdElytraPeek");
        setAccessibleName("Peek");
#if defined(AK_OS_MACOS)
        setAttribute(Qt::WA_DontCreateNativeAncestors);
        setAttribute(Qt::WA_NativeWindow);
#endif
        hide();
        auto& shadow = cast_floating_shadow(*this, CARD_CORNER_RADIUS);
#if defined(USE_DIRECTX)
        new FloatingSurfaceLayer(*this, &shadow, CARD_CORNER_RADIUS);
#else
        (void)shadow;
#endif

        auto* layout = new QVBoxLayout(this);
#if defined(AK_OS_MACOS)
        layout->setContentsMargins(0, 0, 0, 0);
#else
        // NB: Nothing clips the page to the card's corners here, so it stays clear of them.
        layout->setContentsMargins(1, 0, 1, CARD_CORNER_RADIUS / 2);
#endif
        layout->setSpacing(0);

        auto* header = new QWidget(this);
        header->setFixedHeight(HEADER_HEIGHT);
        auto* header_layout = new QHBoxLayout(header);
        header_layout->setContentsMargins(6, 0, 6, 0);
        header_layout->setSpacing(4);
        auto make_button = [&](QString const& name, QString const& tool_tip) {
            auto* button = new QToolButton(header);
            button->setObjectName("LadybirdElytraPeekButton");
            button->setIconSize({ HEADER_ICON_SIZE, HEADER_ICON_SIZE });
            button->setFixedSize(26, 26);
            button->setFocusPolicy(Qt::NoFocus);
            button->setAccessibleName(name);
            button->setToolTip(tool_tip);
            return button;
        };
        m_close_button = make_button("Close Peek", "Close  Esc");
        connect(m_close_button, &QToolButton::clicked, this, [this] { if (on_close_requested) on_close_requested(); });
        header_layout->addWidget(m_close_button);
        m_title = new QLabel(header);
        m_title->setObjectName("LadybirdElytraPeekTitle");
        m_title->setTextFormat(Qt::PlainText);
        m_title->setAlignment(Qt::AlignCenter);
        m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        header_layout->addWidget(m_title, 1);
        m_open_as_tab_button = make_button("Open as Tab", QString("Open as Tab  %1").arg(ElytraPeek::open_as_tab_shortcut().toString(QKeySequence::NativeText)));
        connect(m_open_as_tab_button, &QToolButton::clicked, this, [this] { if (on_open_as_tab_requested) on_open_as_tab_requested(); });
        header_layout->addWidget(m_open_as_tab_button);
        layout->addWidget(header);
        layout->addWidget(&tab, 1);

        m_scrim->on_click = [this] { if (on_close_requested) on_close_requested(); };
        connect(&tab, &Tab::title_changed, this, [this] { update_title(); });
        connect(&tab, &Tab::url_changed, this, [this] { update_title(); });
        update_chrome_style();
        update_title();
    }

    virtual ~ElytraPeekCard() override
    {
        delete m_scrim.data();
    }

    ElytraPeekScrim& scrim() const { return *m_scrim; }

    void show_over_page()
    {
        follow_page();
        place_over_page();
        // NB: Where a window of its own shows the page behind, it lies above what Qt paints, so it steps aside.
        if (m_owner && m_owner->is_loaded())
            m_owner->view().add_floating_surface(*m_scrim, WebContentView::FloatingSurfaceStay::UntilDismissed);
        keep_pointer_from_page();
        m_scrim->show();
        m_scrim->set_corner_radius(corner_radius_of_page());
        m_scrim->raise();
        show();
        raise();
    }

    void hide_from_page()
    {
        hide();
        m_scrim->hide();
        if (m_owner && m_owner->is_loaded())
            m_owner->view().remove_floating_surface(*m_scrim);
        if (m_page_behind)
            m_page_behind->removeEventFilter(this);
        m_page_behind = nullptr;
        stop_following_page();
    }

    Function<void()> on_close_requested;
    Function<void()> on_open_as_tab_requested;

private:
    // AppKit tells every view under the pointer that it moves, also those that another view covers, so the page behind
    // would go on highlighting its links.
    void keep_pointer_from_page()
    {
        if (!m_owner || !m_owner->is_loaded() || m_page_behind)
            return;
        m_page_behind = &m_owner->view();
        // The page may be highlighting the link that opened the Peek.
        QEvent leave_event { QEvent::Leave };
        QApplication::sendEvent(m_page_behind, &leave_event);
        m_page_behind->installEventFilter(this);
    }

    // The card follows the page as it moves or resizes, as when the window does or the sidebar opens.
    void follow_page()
    {
        stop_following_page();
        for (QWidget* widget = m_owner; widget && widget != parentWidget(); widget = widget->parentWidget()) {
            widget->installEventFilter(this);
            m_followed_widgets.append(widget);
        }
    }

    void stop_following_page()
    {
        for (auto& widget : m_followed_widgets) {
            if (widget)
                widget->removeEventFilter(this);
        }
        m_followed_widgets.clear();
    }

    // NB: A pane of a split is a card, also where a page alone would fill the window.
    qreal corner_radius_of_page() const
    {
        if (auto* window = as_if<BrowserWindow>(m_tab_widget.window()); window && window->elytra_splits().shows_split())
            return ElytraSplits::PANE_RADIUS;
        return m_tab_widget.elytra_chrome().page_corner_radius();
    }

    void place_over_page()
    {
        if (!m_owner)
            return;
        // The page reaches past the window's edge while the sidebar opens or closes.
        auto page_rect = QRect(m_owner->mapTo(parentWidget(), QPoint(0, 0)), m_owner->size()) & parentWidget()->rect();
        m_scrim->setGeometry(page_rect);
        if (m_scrim->isVisible())
            m_scrim->set_corner_radius(corner_radius_of_page());
        auto side_room = clamp(page_rect.width() / 14, SIDE_ROOM_MINIMUM, SIDE_ROOM_MAXIMUM);
        auto top_room = clamp(page_rect.height() / 20, TOP_ROOM_MINIMUM, TOP_ROOM_MAXIMUM);
        auto width = clamp(page_rect.width() - (2 * side_room), 1, CARD_MAXIMUM_WIDTH);
        auto height = max(page_rect.height() - (2 * top_room), 1);
        setGeometry(page_rect.x() + ((page_rect.width() - width) / 2), page_rect.y() + top_room, width, height);
    }

    void update_title()
    {
        if (!m_tab)
            return;
        auto host = m_tab->url().host().has_value() ? qstring_from_ak_string(m_tab->url().serialized_host()) : QString {};
        auto title = m_tab->title();
        // NB: The host always shows, as the page chooses its title.
        if (title.isEmpty() || title == host)
            m_full_title = host;
        else
            m_full_title = host.isEmpty() ? title : QString("%1 — %2").arg(host, title);
        m_title->setToolTip(m_full_title);
        elide_title();
    }

    void elide_title()
    {
        m_title->setText(m_title->fontMetrics().elidedText(m_full_title, Qt::ElideRight, m_title->width()));
    }

    void update_chrome_style()
    {
        auto const& panel = Theme::panel();
        // NB: Setting a style sheet changes the palette, so it is only set when it changed, or it would set itself
        //     forever.
        auto style = qformatted(R"(
QFrame#LadybirdElytraPeek {{
    background: {0};
    border: 0;
    border-radius: {4}px;
}}

QLabel#LadybirdElytraPeekTitle {{
    color: {1};
    background: transparent;
    font-size: 12px;
}}

QToolButton#LadybirdElytraPeekButton {{
    background: transparent;
    border: 0;
    border-radius: 6px;
}}

QToolButton#LadybirdElytraPeekButton:hover {{
    background: {2};
}}

QToolButton#LadybirdElytraPeekButton:pressed {{
    background: {3};
}}
)",
            ChromeStyle::style_sheet_color(panel.surface), ChromeStyle::style_sheet_color(panel.body), ChromeStyle::style_sheet_color(panel.control),
            ChromeStyle::style_sheet_color(panel.pressed), CARD_CORNER_RADIUS);
        if (styleSheet() == style)
            return;
        setStyleSheet(style);
        m_close_button->setIcon(create_chrome_icon(ChromeIcon::Close, panel.body));
        m_open_as_tab_button->setIcon(create_chrome_icon(ChromeIcon::ExternalLink, panel.body));
#if defined(AK_OS_MACOS)
        if (isVisible())
            round_appkit_view_corners(*this, CARD_CORNER_RADIUS, panel.edge);
#endif
    }

    virtual bool event(QEvent* event) override
    {
        if (event->type() == QEvent::PaletteChange)
            update_chrome_style();
        return QFrame::event(event);
    }

    virtual bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == m_page_behind && (event->type() == QEvent::Enter || event->type() == QEvent::MouseMove))
            return true;
        if (event->type() == QEvent::Move || event->type() == QEvent::Resize)
            place_over_page();
        return QFrame::eventFilter(watched, event);
    }

    virtual void resizeEvent(QResizeEvent* event) override
    {
        QFrame::resizeEvent(event);
        // NB: The layout gives the title its width only after this.
        QTimer::singleShot(0, this, [this] { elide_title(); });
    }

    virtual void showEvent(QShowEvent* event) override
    {
        QFrame::showEvent(event);
#if defined(AK_OS_MACOS)
        round_appkit_view_corners(*this, CARD_CORNER_RADIUS, Theme::panel().edge);
#endif
    }

    // NB: The view sends its keys here only once the page has had them and left them alone, and after it used them
    //     itself, as Esc closes the find bar and stops a load. So the page and the find bar come before the Peek.
    virtual void keyPressEvent(QKeyEvent* event) override
    {
        auto modifiers = event->modifiers() & ~Qt::KeypadModifier;
        if (event->key() == Qt::Key_Escape && modifiers == Qt::NoModifier) {
            event->accept();
            if (on_close_requested)
                on_close_requested();
            return;
        }
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && modifiers == Qt::ControlModifier) {
            event->accept();
            if (on_open_as_tab_requested)
                on_open_as_tab_requested();
            return;
        }
        QFrame::keyPressEvent(event);
    }

    // What the pointer does over the card is not for the page behind it.
    virtual void mousePressEvent(QMouseEvent* event) override { event->accept(); }
    virtual void mouseReleaseEvent(QMouseEvent* event) override { event->accept(); }
    virtual void wheelEvent(QWheelEvent* event) override
    {
        event->accept();
        if (!m_tab || !event->modifiers().testFlag(Qt::ControlModifier) || wheel_event_scrolls_continuously(*event))
            return;
        if (event->angleDelta().y() > 0)
            m_tab->view().zoom_in();
        else if (event->angleDelta().y() < 0)
            m_tab->view().zoom_out();
    }

    TabWidget& m_tab_widget;
    QPointer<Tab> m_owner;
    QPointer<Tab> m_tab;
    QPointer<ElytraPeekScrim> m_scrim;
    QPointer<QWidget> m_page_behind;
    QLabel* m_title { nullptr };
    QString m_full_title;
    QToolButton* m_close_button { nullptr };
    QToolButton* m_open_as_tab_button { nullptr };
    Vector<QPointer<QWidget>> m_followed_widgets;
};

ElytraPeek::ElytraPeek(BrowserWindow& window)
    : QObject(&window)
    , m_window(window)
{
    connect(&window.tab_widget(), &TabWidget::current_tab_changed, this, [this] { update_shown(); });
}

ElytraPeek::~ElytraPeek() = default;

QKeySequence ElytraPeek::open_as_tab_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::Key_Return);
}

// NB: A popup has no sidebar, and no tabs that a Peek could join.
bool ElytraPeek::is_available() const
{
    return m_window.m_is_popup_window == BrowserWindow::IsPopupWindow::No && m_window.tab_widget().elytra_chrome().is_elytra_layout();
}

Tab* ElytraPeek::tab_over(Tab const& owner) const
{
    for (auto const& peek : m_peeks) {
        if (peek.owner == &owner)
            return peek.tab;
    }
    return nullptr;
}

Tab* ElytraPeek::shown_tab() const
{
    auto* current = m_window.current_tab();
    return current ? tab_over(*current) : nullptr;
}

Vector<Tab*> ElytraPeek::tabs() const
{
    Vector<Tab*> tabs;
    for (auto const& peek : m_peeks) {
        if (peek.tab)
            tabs.append(peek.tab);
    }
    return tabs;
}

void ElytraPeek::open(Tab& owner, Web::HTML::PreparedNavigationDescriptor navigation)
{
    create(owner, {}).view().load(AK::move(navigation));
}

void ElytraPeek::open_view(Tab& owner, u64 hub_view_id)
{
    create(owner, hub_view_id);
}

Tab& ElytraPeek::create(Tab& owner, Optional<u64> hub_view_id)
{
    if (auto index = m_peeks.find_first_index_if([&](auto const& peek) { return peek.owner == &owner; }); index.has_value())
        remove(*index);

    auto* tab = new Tab(&m_window, hub_view_id);
    auto& view = tab->view();
    // The page host of the window shows the page behind.
    view.show_in_page_host_of_its_own();
#ifdef LADYBIRD_QT_USE_WIN32_PAGE_WINDOW
    view.page_host()->set_clip_page_window_to_widget(true);
#endif
    // A page that opens from the Peek opens as one from a tab does, and never in another Peek.
    view.on_open_new_view = [this](auto activate_tab, Web::HTML::WebViewHints hints, u64 new_view_id) {
        if (hints.popup)
            m_window.open_popup_window(hints, m_window.is_private(), new_view_id, *m_window.screen());
        else
            m_window.create_new_tab(activate_tab, new_view_id);
    };
    connect(&view, &WebContentView::urls_dropped, this, [tab](auto const& dropped_urls) {
        auto is_first = true;
        for (auto const& dropped_url : dropped_urls) {
            auto url = ak_url_from_qurl(dropped_url);
            if (!url.has_value())
                continue;
            if (exchange(is_first, false))
                tab->view().load_from_user_input(*url);
            else
                tab->view().open_url_in_new_tab(*url, Web::HTML::ActivateTab::No);
        }
    });

    auto* card = new ElytraPeekCard(m_window.tab_widget(), owner, *tab);
    card->on_close_requested = [this] { request_close_shown(); };
    card->on_open_as_tab_requested = [this] { open_shown_as_tab(); };
    connect(&owner, &QObject::destroyed, card, [this, owner = &owner] {
        // NB: The window may be going away, so this leaves it alone. The Peek isn't shown, as its owner wasn't current.
        m_peeks.remove_all_matching([&](auto const& peek) {
            if (peek.owner && peek.owner != owner)
                return false;
            if (peek.card)
                peek.card->deleteLater();
            return true;
        });
    });
    m_peeks.append({ .owner = &owner, .tab = tab, .card = card });
    update_shown();
    if (m_shown_tab != tab)
        view.set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    return *tab;
}

void ElytraPeek::update_shown()
{
    auto* tab = shown_tab();
    if (tab == m_shown_tab)
        return;

    if (m_shown_tab) {
        m_shown_tab->close_popovers();
        m_shown_tab->view().set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
        for (auto& peek : m_peeks) {
            if (peek.tab == m_shown_tab && peek.card)
                peek.card->hide_from_page();
        }
    }
    m_shown_tab = tab;

    if (tab) {
        for (auto& peek : m_peeks) {
            if (peek.tab == tab && peek.card)
                peek.card->show_over_page();
        }
        tab->view().set_system_visibility_state(Web::HTML::VisibilityState::Visible);
        let_toolbar_show(tab);
        focus(*tab);
    }
    m_window.update_pointer_lock_toast();
    Application::the().report_active_view();
}

// The window's toolbar, with its address field and its Back, Forward and Reload buttons, is that of the front tab.
void ElytraPeek::let_toolbar_show(Tab* tab)
{
    m_window.toolbar().bind(tab);
}

void ElytraPeek::focus(Tab& tab)
{
#if defined(AK_OS_MACOS)
    make_appkit_window_first_responder(tab.view());
#endif
    tab.view().setFocus();
}

void ElytraPeek::remove(size_t index)
{
    auto peek = m_peeks.take(index);
    auto was_shown = peek.tab && peek.tab == m_shown_tab;
    auto had_focus = peek.card && (peek.card->isAncestorOf(QApplication::focusWidget()) || !QApplication::focusWidget());
    if (peek.card)
        peek.card->hide_from_page();
    if (was_shown) {
        m_shown_tab = nullptr;
        auto* current = m_window.current_tab();
        let_toolbar_show(current);
        if (had_focus && current && current->is_loaded())
            focus(*current);
    }
    if (peek.tab)
        m_window.toolbar().release_location_edit(*peek.tab);
    // NB: The view may be telling of the event that closed the Peek, so it goes away only later, with the card.
    if (peek.card)
        peek.card->deleteLater();
    if (was_shown) {
        m_window.update_pointer_lock_toast();
        Application::the().report_active_view();
    }
}

bool ElytraPeek::close(Tab& tab)
{
    auto index = m_peeks.find_first_index_if([&](auto const& peek) { return peek.tab == &tab; });
    if (!index.has_value())
        return false;
    remove(*index);
    return true;
}

void ElytraPeek::request_close_shown()
{
    if (auto* tab = shown_tab())
        tab->request_close();
}

void ElytraPeek::open_shown_as_tab()
{
    auto* tab = shown_tab();
    if (!tab)
        return;
    auto index = m_peeks.find_first_index_if([&](auto const& peek) { return peek.tab == tab; });
    auto peek = m_peeks.take(*index);
    m_shown_tab = nullptr;

    QObject::disconnect(tab, nullptr, peek.card, nullptr);
    QObject::disconnect(&tab->view(), nullptr, this, nullptr);
    tab->close_popovers();
    // NB: The view keeps its pages as it moves. It joins the page host of the window, and leaves its own.
    peek.card->hide_from_page();
    m_window.toolbar().bind(peek.owner);
    m_window.toolbar().release_location_edit(*tab);
    tab->setParent(&m_window);
    m_window.adopt_tab(*tab, m_window.tab_index(peek.owner) + 1, Web::HTML::ActivateTab::Yes);
    tab->view().leave_page_host_of_its_own();
    m_window.tab_favicon_changed(m_window.tab_index(tab), tab->favicon());
    peek.card->deleteLater();
    focus(*tab);
    Application::the().report_active_view();
}

void ElytraPeek::did_get_view_of(Tab& tab)
{
    auto& view = tab.view();
    view.on_open_in_elytra_peek = [this, tab = QPointer(&tab)](Web::HTML::PreparedNavigationDescriptor navigation) {
        if (tab)
            open(*tab, AK::move(navigation));
    };
    view.on_open_new_view_in_elytra_peek = [this, tab = QPointer(&tab)](u64 hub_view_id) {
        if (tab)
            open_view(*tab, hub_view_id);
    };
    // NB: The sidebar binds a tab to its item only after the window has the tab.
    QTimer::singleShot(0, this, [this] { update_link_policies(); });
}

void ElytraPeek::update_link_policies()
{
    auto available = is_available();
    auto has_pinned_items = available && m_window.elytra_sidebar().is_active();
    auto update_policy = [&](Tab& tab) {
        if (!tab.is_loaded())
            return;
        Optional<URL::URL> home_url;
        if (has_pinned_items && tab.sidebar_item_id().has_value()) {
            if (auto item = Application::sidebar_store().item(*tab.sidebar_item_id()); item.has_value())
                home_url = item->home_url;
        }
        tab.view().set_elytra_peek_policy(available, AK::move(home_url));
    };
    for (int i = 0; i < m_window.tab_count(); ++i)
        update_policy(*m_window.tab_at(i));
    for (auto* tab : m_window.elytra_spaces().hidden_tabs())
        update_policy(*tab);
}

void ElytraPeek::will_let_go_of(Tab& owner)
{
    if (owner.is_loaded()) {
        owner.view().on_open_in_elytra_peek = nullptr;
        owner.view().on_open_new_view_in_elytra_peek = nullptr;
    }
    if (auto index = m_peeks.find_first_index_if([&](auto const& peek) { return peek.owner == &owner; }); index.has_value())
        remove(*index);
}

void ElytraPeek::did_take_up_layout()
{
    if (!is_available()) {
        while (!m_peeks.is_empty())
            remove(m_peeks.size() - 1);
    }
    update_link_policies();
}

}
