/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/Elytra/ElytraMiniWindow.h>
#include <UI/Qt/Elytra/ElytraPeek.h>
#include <UI/Qt/Elytra/ElytraSidebarChrome.h>
#include <UI/Qt/Elytra/ElytraSpaces.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WindowToolbar.h>

#include <QAction>
#include <QApplication>
#include <QBoxLayout>
#include <QCursor>
#include <QKeyEvent>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QTimer>

#if defined(AK_OS_MACOS)
#    include <UI/Qt/MacWindow.h>
#endif

namespace Ladybird {

static constexpr QSize DEFAULT_SIZE { 960, 720 };
static constexpr QSize MINIMUM_SIZE { 440, 320 };
// How far a mini window opens from another one in the same place.
static constexpr int CASCADE_OFFSET = 26;
static constexpr int BUTTON_HEIGHT = 26;
static constexpr int BUTTON_RADIUS = 6;
static constexpr int SPACES_BUTTON_WIDTH = 22;
static constexpr int SPACES_BUTTON_ICON_SIZE = 12;
static constexpr int SPACE_NAME_MAXIMUM_WIDTH = 140;

static Vector<ElytraMiniWindow*> s_mini_windows;
// The windows with tabs, the last used one first.
static Vector<QPointer<BrowserWindow>> s_windows_with_tabs;
static QPointer<QAction> s_new_mini_window_action;

static bool is_elytra_layout_setting()
{
    return Application::settings().tab_settings().sidebar_layout == WebView::SidebarLayout::Elytra;
}

static QString escape_mnemonics(QString text)
{
    return text.replace('&', "&&");
}

static WindowConfiguration configuration_for_new_mini_window()
{
    auto const* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    auto available_geometry = screen->availableGeometry();

    auto size = DEFAULT_SIZE.boundedTo(available_geometry.size() * 0.9);
    if (auto const& saved = Application::settings().tab_settings().elytra_mini_window.size; saved.has_value())
        size = { saved->width, saved->height };
    size = size.expandedTo(MINIMUM_SIZE).boundedTo(available_geometry.size());

    QRect rect { QPoint {}, size };
    rect.moveCenter(available_geometry.center());
    auto is_taken = [&] {
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = as_if<BrowserWindow>(widget);
            if (window && window->is_elytra_mini_window() && window->isVisible() && window->geometry().topLeft() == rect.topLeft())
                return true;
        }
        return false;
    };
    while (is_taken()) {
        auto next_rect = BrowserWindow::rect_fitted_into(rect.translated(CASCADE_OFFSET, CASCADE_OFFSET), available_geometry);
        if (next_rect == rect)
            break;
        rect = next_rect;
    }

    return {
        .x = Web::DevicePixels { rect.x() },
        .y = Web::DevicePixels { rect.y() },
        .width = Web::DevicePixels { rect.width() },
        .height = Web::DevicePixels { rect.height() },
        .maximized = false,
    };
}

BrowserWindow& ElytraMiniWindow::open(Optional<URL::URL> const& url, WebView::IsPrivate is_private)
{
    auto& application = Application::the();
    auto configuration = configuration_for_new_mini_window();
    if (url.has_value())
        return application.new_window({ *url }, configuration, BrowserWindow::IsPopupWindow::Mini, is_private);
    return application.new_window({}, configuration, BrowserWindow::IsPopupWindow::Mini, is_private, {}, ShowWindow::Yes, {}, [](BrowserWindow& window) {
        window.open_new_tab();
    });
}

static bool opens_in_mini_window(URL::URL const& url)
{
    return is_elytra_layout_setting()
        && Application::settings().tab_settings().elytra_mini_window.opens_external_links
        && url.scheme().is_one_of("http"sv, "https"sv, "file"sv);
}

bool ElytraMiniWindow::open_external_link(URL::URL const& url)
{
    if (!opens_in_mini_window(url))
        return false;
    // NB: What another app opens is never private, whatever window is active.
    open(url, WebView::IsPrivate::No);
    return true;
}

bool ElytraMiniWindow::open_startup_link(BrowserWindow* restored_window)
{
    auto const& options = Application::browser_options();
    // NB: Only macOS tells a link that starts the browser from a URL on its command line, which opens in a window with
    //     tabs, as that belongs in the session.
    if (Application::count_of_links_that_started_the_browser() != 1 || options.raw_urls.size() != 1 || options.urls.size() != 1 || options.new_window != WebView::NewWindow::No || options.webdriver_browser_endpoint.has_value())
        return false;
    // NB: A restart passes on the link that the browser was started with before it.
    if (Application::session_store(WebView::IsPrivate::No).follows_restart() || !opens_in_mini_window(options.urls[0]))
        return false;

    auto& application = Application::the();
    // With only pinned tabs restored, the window shows a new tab after them, as at any other launch.
    if (restored_window && application.launch_restore_policy() == SessionLaunchPolicy::PinnedOnly) {
        auto& tab = restored_window->new_tab_from_url(Application::settings().new_tab_page_url(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        tab.set_url_is_hidden(true);
    }
    application.offer_to_restore_unexpectedly_closed_tabs();
    return open_external_link(options.urls[0]);
}

BrowserWindow* ElytraMiniWindow::window_with_tabs(BrowserWindow* window)
{
    if (!window || !window->is_elytra_mini_window())
        return window;
    for (auto const& candidate : s_windows_with_tabs) {
        // NB: A window that closes goes away only later.
        if (candidate && candidate->isVisible() && !candidate->is_window_close_approved() && candidate->is_private() == window->is_private())
            return candidate;
    }
    return nullptr;
}

BrowserWindow& ElytraMiniWindow::window_for_new_tab(BrowserWindow& mini_window, Web::HTML::ActivateTab activate_tab)
{
    auto shows_tab = activate_tab == Web::HTML::ActivateTab::Yes;
    if (auto* window = window_with_tabs(&mini_window)) {
        if (shows_tab)
            window->bring_to_front();
        return *window;
    }

    auto& application = Application::the();
    auto& window = application.new_window({}, application.configuration_for_new_window(), BrowserWindow::IsPopupWindow::No, mini_window.is_private(), {}, shows_tab ? ShowWindow::Yes : ShowWindow::No);
    if (!shows_tab) {
        // A tab in the background leaves the mini window in front.
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.show();
        window.setAttribute(Qt::WA_ShowWithoutActivating, false);
        mini_window.raise();
        application.set_active_window(mini_window);
    }
    return window;
}

void ElytraMiniWindow::window_was_activated(BrowserWindow& window)
{
    if (window.m_is_popup_window == BrowserWindow::IsPopupWindow::No) {
        auto was_known = s_windows_with_tabs.remove_all_matching([&](auto const& known) { return known == &window; });
        s_windows_with_tabs.remove_all_matching([](auto const& known) { return !known; });
        s_windows_with_tabs.prepend(&window);
        if (!was_known) {
            QObject::connect(&window, &QObject::destroyed, qApp, [] {
                QTimer::singleShot(0, qApp, [] { update_all(); });
            });
        }
    }
    update_all();
}

void ElytraMiniWindow::update_all()
{
    for (auto* mini_window : s_mini_windows)
        mini_window->update();
}

QKeySequence ElytraMiniWindow::open_in_space_shortcut()
{
    return ElytraPeek::open_as_tab_shortcut();
}

ElytraMiniWindow::ElytraMiniWindow(BrowserWindow& window)
    : QObject(&window)
    , m_window(window)
{
    window.setMinimumSize(MINIMUM_SIZE);

    m_buttons = new QWidget(&window.toolbar());
    m_buttons->setObjectName("LadybirdElytraMiniWindowButtons");
    auto* layout = new QHBoxLayout(m_buttons);
    layout->setContentsMargins(4, 0, 4, 0);
    layout->setSpacing(1);
    auto make_button = [&](char const* object_name) {
        auto* button = new QPushButton(m_buttons);
        button->setObjectName(object_name);
        button->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(button);
        return button;
    };
    m_open_button = make_button("LadybirdElytraMiniWindowOpenButton");
    connect(m_open_button, &QPushButton::clicked, this, [this] { open_in_space(); });
    m_spaces_button = make_button("LadybirdElytraMiniWindowSpacesButton");
    m_spaces_button->setAccessibleName("Open in Another Space");
    m_spaces_button->setToolTip("Open in Another Space");
    m_spaces_button->setIconSize({ SPACES_BUTTON_ICON_SIZE, SPACES_BUTTON_ICON_SIZE });
    connect(m_spaces_button, &QPushButton::clicked, this, [this] { show_space_menu(); });

    window.tab_widget().elytra_chrome().on_toolbar_laid_out = [this] { place_buttons_in_toolbar(); };
    place_buttons_in_toolbar();
    window.installEventFilter(this);
    s_mini_windows.append(this);
    update();
}

ElytraMiniWindow::~ElytraMiniWindow()
{
    s_mini_windows.remove_first_matching([this](auto* mini_window) { return mini_window == this; });
}

// NB: The toolbar's row is laid out anew as the window controls change sides, and leaves out what it doesn't know of.
void ElytraMiniWindow::place_buttons_in_toolbar()
{
    auto& trailing_slot = m_window.toolbar().trailing_sidebar_slot();
    auto* row = as_if<QBoxLayout>(trailing_slot.parentWidget()->layout());
    if (!row || row->indexOf(m_buttons) >= 0)
        return;
    row->insertWidget(row->indexOf(&trailing_slot), m_buttons, 0, Qt::AlignVCenter);
    m_buttons->show();
}

void ElytraMiniWindow::update()
{
    auto const& store = Application::sidebar_store();
    m_target_space = {};
    if (m_window.is_private() == WebView::IsPrivate::No && is_elytra_layout_setting()) {
        auto* window = window_with_tabs(&m_window);
        auto space_id = (window ? *window : m_window).elytra_spaces().current_space_id();
        m_target_space = store.has_space(space_id) ? space_id : store.first_space_id();
    }

    QString text = "Open as Tab";
    auto full_text = text;
    if (m_target_space.has_value()) {
        auto name = qstring_from_ak_string(store.space(*m_target_space)->name);
        full_text = QString("Open in %1").arg(name);
        text = QString("Open in %1").arg(m_open_button->fontMetrics().elidedText(name, Qt::ElideRight, SPACE_NAME_MAXIMUM_WIDTH));
    }
    m_open_button->setText(escape_mnemonics(text));
    m_open_button->setAccessibleName(full_text);
    m_open_button->setToolTip(QString("%1  %2").arg(full_text, open_in_space_shortcut().toString(QKeySequence::NativeText)));
    m_spaces_button->setVisible(m_target_space.has_value() && store.spaces().size() > 1);
    update_style();
}

void ElytraMiniWindow::update_style()
{
    auto primary = Theme::primary();
    auto joins_spaces_button = !m_spaces_button->isHidden();
    // NB: Setting a style sheet changes the palette, so it is only set when it changed, or it would set itself forever.
    auto style = qformatted(R"(
QPushButton {{
    color: #ffffff;
    background: {0};
    border: 0;
    border-radius: {3}px;
    min-height: {4}px;
    max-height: {4}px;
    font-size: 12px;
    font-weight: 500;
}}

QPushButton#LadybirdElytraMiniWindowOpenButton {{
    padding: 0 10px;
    border-top-right-radius: {5}px;
    border-bottom-right-radius: {5}px;
}}

QPushButton#LadybirdElytraMiniWindowSpacesButton {{
    padding: 0;
    min-width: {6}px;
    max-width: {6}px;
    border-top-left-radius: 0;
    border-bottom-left-radius: 0;
}}

QPushButton:hover {{
    background: {1};
}}

QPushButton:pressed {{
    background: {2};
}}
)",
        ChromeStyle::style_sheet_color(primary), ChromeStyle::style_sheet_color(primary.darker(110)), ChromeStyle::style_sheet_color(primary.darker(122)),
        BUTTON_RADIUS, BUTTON_HEIGHT, joins_spaces_button ? 0 : BUTTON_RADIUS, SPACES_BUTTON_WIDTH);
    if (m_buttons->styleSheet() == style)
        return;
    m_buttons->setStyleSheet(style);
    m_spaces_button->setIcon(create_chrome_icon(ChromeIcon::ChevronDown, QColor(Qt::white)));
}

void ElytraMiniWindow::show_space_menu()
{
    auto* menu = new QMenu(&m_window);
    menu->setObjectName("LadybirdElytraMiniWindowSpaceMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (auto const& space : Application::sidebar_store().spaces()) {
        if (space.id == m_target_space)
            continue;
        auto* action = menu->addAction(escape_mnemonics(QString("Open in %1").arg(qstring_from_ak_string(space.name))));
        connect(action, &QAction::triggered, this, [this, space_id = space.id] { open_in_space(space_id); });
    }
    menu->popup(m_buttons->mapToGlobal(QPoint(m_spaces_button->x(), m_buttons->height())));
}

void ElytraMiniWindow::open_in_space(Optional<WebView::SidebarSpaceId> space_id)
{
    auto* tab = m_window.current_tab();
    if (!tab || m_window.is_window_close_approved())
        return;
    if (!space_id.has_value())
        space_id = m_target_space;

    // NB: The page leaves full screen while its window still knows of it.
    m_window.fullscreen_mode().exit(FullscreenMode::ExitInitiatedBy::UI);
    tab->close_popovers();

    auto& application = Application::the();
    auto* window = window_with_tabs(&m_window);
    auto is_new_window = !window;
    auto configuration = application.configuration_for_new_window();
    if (is_new_window)
        window = &application.new_window({}, configuration, BrowserWindow::IsPopupWindow::No, m_window.is_private(), {}, ShowWindow::No);

    window->elytra_spaces().take_tab_of_window(m_window, *tab, space_id);

    if (is_new_window && configuration.maximized == true)
        window->showMaximized();
    else if (is_new_window)
        window->show();
    window->bring_to_front();
#if defined(AK_OS_MACOS)
    make_appkit_window_first_responder(tab->view());
#endif
    tab->view().setFocus();
}

void ElytraMiniWindow::window_will_close()
{
    // NB: A private window leaves nothing behind.
    if (m_window.is_private() == WebView::IsPrivate::Yes || m_window.isMaximized() || m_window.isFullScreen())
        return;
    WebView::ElytraMiniWindowSettings::Size size {
        .width = static_cast<u16>(clamp(m_window.width(), 1, NumericLimits<u16>::max())),
        .height = static_cast<u16>(clamp(m_window.height(), 1, NumericLimits<u16>::max())),
    };
    auto tab_settings = Application::settings().tab_settings();
    if (tab_settings.elytra_mini_window.size == size)
        return;
    tab_settings.elytra_mini_window.size = size;
    Application::settings().set_tab_settings(tab_settings);
}

// NB: As with a Peek, the window gets the page's keys only once the page has had them and left them alone, and after the
//     view used them itself, as Esc closes the find bar and stops a load.
bool ElytraMiniWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != &m_window)
        return QObject::eventFilter(watched, event);

    if (event->type() == QEvent::PaletteChange) {
        update_style();
    } else if (event->type() == QEvent::KeyPress) {
        auto const& key_event = *static_cast<QKeyEvent*>(event);
        auto modifiers = key_event.modifiers() & ~Qt::KeypadModifier;
        auto* tab = m_window.current_tab();
        auto comes_from_page = tab && tab->is_loaded() && QApplication::focusWidget() == &tab->view();
        if (comes_from_page && key_event.key() == Qt::Key_Escape && modifiers == Qt::NoModifier) {
            event->accept();
            // Asks the page first, as closing a tab does.
            tab->request_close();
            return true;
        }
        if (comes_from_page && (key_event.key() == Qt::Key_Return || key_event.key() == Qt::Key_Enter) && modifiers == Qt::ControlModifier) {
            event->accept();
            open_in_space();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

// NB: Ctrl/Cmd+Alt+N is a new blank tab.
static QKeySequence new_mini_window_shortcut()
{
    return QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_N);
}

QAction* create_elytra_mini_window_action(QObject& parent)
{
    s_new_mini_window_action = create_action(parent, "New &Mini Window"sv, [] {
        auto* window = Application::the().active_window_if_any();
        ElytraMiniWindow::open({}, window ? window->is_private() : WebView::IsPrivate::No);
    });
    return s_new_mini_window_action;
}

void update_elytra_mini_window_action()
{
    if (!s_new_mini_window_action)
        return;
    auto is_elytra_layout = is_elytra_layout_setting();
    s_new_mini_window_action->setVisible(is_elytra_layout);
    s_new_mini_window_action->setShortcut(is_elytra_layout ? new_mini_window_shortcut() : QKeySequence());
    ElytraMiniWindow::update_all();
}

}
