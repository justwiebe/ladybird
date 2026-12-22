/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <LibWebCommon/HTML/PreparedNavigationDescriptor.h>

#include <QKeySequence>
#include <QObject>
#include <QPointer>

namespace Ladybird {

class BrowserWindow;
class ElytraPeekCard;
class Tab;

// The Peeks of a window of the Elytra layout. A Peek shows a page in a card over the page of the tab it was opened from,
// which is dimmed. It goes away with a key or a click, or becomes a tab.
//
// A Peek is a Tab that isn't in the window's tab strip, so the window's code, which counts and indexes the strip's tabs,
// needs to know nothing of it: it's in no session, no space and no list of tabs. It belongs to the tab it was opened
// from, its owner, which has one at most: it shows while its owner is the current tab, and closes with it. While it
// shows, it is the window's front tab: the toolbar and the browser's commands act on it (see BrowserWindow::front_tab()).
class ElytraPeek final : public QObject {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit ElytraPeek(BrowserWindow&);
    virtual ~ElytraPeek() override;

    // Opens a Peek over the tab's page, in place of the one it has.
    void open(Tab& owner, Web::HTML::PreparedNavigationDescriptor);
    // The same, for a page that the Hub has opened already, as for a link to a new tab.
    void open_view(Tab& owner, u64 hub_view_id);

    // The Peek that shows, over the current tab.
    Tab* shown_tab() const;
    Tab* tab_over(Tab const& owner) const;
    Vector<Tab*> tabs() const;

    // NB: The Peek takes this itself, once the page has left it alone, so it is no action of the window.
    static QKeySequence open_as_tab_shortcut();
    // Asks the page first, as closing a tab does.
    void request_close_shown();
    // The Peek's live page moves to a tab of its own, right after its owner, or first among Today's tabs if the owner is
    // pinned.
    void open_shown_as_tab();

    // Tells the views of the window's tabs which of their links open in a Peek.
    void update_link_policies();

    // Hooks for the window.
    // Only the Elytra layout has Peeks, so they close as the window leaves it.
    void did_take_up_layout();
    void did_get_view_of(Tab&);
    // A tab that leaves the window, or that another takes the place of, takes its Peek along.
    void will_let_go_of(Tab& owner);
    // Hook for a tab. Closes the Peek that the tab is, and returns whether it is one.
    bool close(Tab&);

private:
    struct Peek {
        QPointer<Tab> owner;
        QPointer<Tab> tab;
        QPointer<ElytraPeekCard> card;
    };

    bool is_available() const;
    Tab& create(Tab& owner, Optional<u64> hub_view_id);
    void remove(size_t index);
    void update_shown();
    void let_toolbar_show(Tab*);
    void focus(Tab&);

    BrowserWindow& m_window;
    Vector<Peek> m_peeks;
    QPointer<Tab> m_shown_tab;
};

}
