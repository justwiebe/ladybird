/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/SidebarStore.h>

#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QString>

class QAction;
class QPushButton;
class QWidget;

namespace Ladybird {

class BrowserWindow;

// A small window of the Elytra layout for one page, such as a link from another app. It has no sidebar and no tab strip:
// its toolbar is its header, with a button that moves the page into a space, as a tab of a window with tabs.
//
// A mini window is a BrowserWindow of its own kind (BrowserWindow::IsPopupWindow::Mini), which owns this. It is in no
// session, and it never has more than one tab: the tabs that open from it go to the last used window with tabs.
class ElytraMiniWindow final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    // Opens a mini window on the page, or on the new tab page with the Command Bar open.
    static BrowserWindow& open(Optional<URL::URL> const&, WebView::IsPrivate);
    // Hook for links from other apps. Returns whether the link opened in a mini window.
    static bool open_external_link(URL::URL const&);
    // Hook for the launch. Opens the link that the browser was started with in front of the restored windows, if any, and
    // returns whether it opened in a mini window.
    static bool open_startup_link(BrowserWindow* restored_window);

    // The window itself, unless it is a mini window: then, the last used window with tabs of the same privacy, if any.
    static BrowserWindow* window_with_tabs(BrowserWindow*);
    // The window that takes the tabs that open from the mini window. It is opened if there is none, and comes to the
    // front for a tab that is to be shown.
    static BrowserWindow& window_for_new_tab(BrowserWindow& mini_window, Web::HTML::ActivateTab);
    static void window_was_activated(BrowserWindow&);
    // The buttons name the space that their page would move to, which changes in other windows.
    static void update_all();

    // The same as the one that opens a Peek as a tab.
    static QKeySequence open_in_space_shortcut();

    explicit ElytraMiniWindow(BrowserWindow&);
    virtual ~ElytraMiniWindow() override;

    // The live page moves into the space, or else the one that the button names, as a Today tab of the last used window
    // with tabs, which comes to the front. This window closes.
    void open_in_space(Optional<WebView::SidebarSpaceId> = {});
    // The space that the button names. A private page belongs to none.
    Optional<WebView::SidebarSpaceId> target_space() const { return m_target_space; }

    // Hook for the window, as it closes. The next mini window has its size.
    void window_will_close();

private:
    virtual bool eventFilter(QObject*, QEvent*) override;

    void place_buttons_in_toolbar();
    void update();
    void update_style();
    void show_space_menu();

    BrowserWindow& m_window;
    QWidget* m_buttons { nullptr };
    QPushButton* m_open_button { nullptr };
    QPushButton* m_spaces_button { nullptr };
    Optional<WebView::SidebarSpaceId> m_target_space;
};

// File ▸ New Mini Window.
QAction* create_elytra_mini_window_action(QObject& parent);
void update_elytra_mini_window_action();

}
