/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/StringView.h>
#include <AK/Time.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Page/QueuedInputEvent.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace Web::HTML {

struct NavigationStartRequest;

}

namespace WebView {

class CanonicalNavigable;
class WebContentPage;

// Whether the two URLs belong to different sites, which their registrable domains tell. Hosts without one, such as IP
// addresses, are compared as they are. The scheme and port don't count, so a site that moves to HTTPS stays itself.
WEBVIEW_API bool are_different_elytra_sites(URL::URL const&, URL::URL const&);

// Which links that the user follows in a view open in a Peek, a card over the view's page, in the Elytra layout. The UI
// sets this for the views of its tabs. No link does until then, as in the other layouts, and in a Peek itself.
class WEBVIEW_API ElytraPeekPolicy {
public:
    void set(bool shift_click_opens_peek, Optional<URL::URL> home_url);

    // The press that the user gave the page last is what follows a link, if the page follows one.
    void did_receive_press(Web::InputEvent const&, MonotonicTime now = MonotonicTime::now());

    enum class FollowedIn : u8 {
        TopLevelPage,
        Frame,
    };
    // Whether a link that the user follows opens in a Peek rather than in place. Each press opens one Peek at most.
    bool take_followed_link(URL::URL const& destination, URL::URL const& current_url, FollowedIn, MonotonicTime now = MonotonicTime::now());
    // Whether a page that opens in a new tab opens in a Peek instead, as the user held Shift.
    bool take_new_view(MonotonicTime now = MonotonicTime::now());

private:
    struct Press {
        MonotonicTime time;
        bool with_shift_alone { false };
    };
    Optional<Press> recent_press(MonotonicTime now) const;

    bool m_shift_click_opens_peek { false };
    // The site that a pinned tab stays on.
    Optional<URL::URL> m_home_url;
    Optional<Press> m_last_press;
};

// Hook for a navigation that a page starts. Opens it in a Peek if it is a link that the view's policy opens there, and
// returns whether it did, in which case it doesn't take place in the page.
bool open_navigation_in_elytra_peek(WebContentPage&, CanonicalNavigable const& target, URL::URL const&, Optional<Web::HTML::NavigationStartRequest> const&);

}
