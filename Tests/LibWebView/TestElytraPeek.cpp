/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/ElytraPeek.h>

using WebView::ElytraPeekPolicy;
using FollowedIn = WebView::ElytraPeekPolicy::FollowedIn;

static URL::URL parse_url(StringView spec)
{
    return URL::Parser::basic_parse(spec).release_value();
}

static Web::InputEvent mouse_press(Web::UIEvents::KeyModifier modifiers = Web::UIEvents::Mod_None, Web::UIEvents::MouseButton button = Web::UIEvents::MouseButton::Primary)
{
    Web::MouseEvent event {};
    event.type = Web::MouseEvent::Type::MouseDown;
    event.button = button;
    event.modifiers = modifiers;
    return event;
}

static Web::InputEvent key_press(Web::UIEvents::KeyCode key, Web::UIEvents::KeyModifier modifiers = Web::UIEvents::Mod_None)
{
    Web::KeyEvent event {};
    event.type = Web::KeyEvent::Type::KeyDown;
    event.key = key;
    event.modifiers = modifiers;
    return event;
}

TEST_CASE(sites_differ_by_registrable_domain)
{
    auto differ = [](StringView a, StringView b) {
        return WebView::are_different_elytra_sites(parse_url(a), parse_url(b));
    };
    EXPECT(!differ("https://example.com/"sv, "https://example.com/other"sv));
    EXPECT(!differ("https://mail.example.com/"sv, "http://www.example.com:8080/"sv));
    EXPECT(differ("https://example.com/"sv, "https://example.org/"sv));
    EXPECT(differ("https://example.com/"sv, "https://notexample.com/"sv));
    // Public suffixes, of which the sites under them are apart.
    EXPECT(differ("https://one.co.uk/"sv, "https://two.co.uk/"sv));
    EXPECT(!differ("https://www.one.co.uk/"sv, "https://one.co.uk/"sv));
    EXPECT(differ("https://one.github.io/"sv, "https://two.github.io/"sv));
    // Hosts without a registrable domain.
    EXPECT(!differ("http://127.0.0.1:1/"sv, "http://127.0.0.1:2/"sv));
    EXPECT(differ("http://127.0.0.1/"sv, "http://localhost/"sv));
    EXPECT(differ("https://example.com/"sv, "about:blank"sv));
}

TEST_CASE(shift_click_opens_a_peek_once)
{
    auto page = parse_url("https://example.com/"sv);
    auto link = parse_url("https://example.com/link"sv);
    ElytraPeekPolicy policy;

    // No link does in the other layouts, nor without a press.
    policy.did_receive_press(mouse_press(Web::UIEvents::Mod_Shift));
    EXPECT(!policy.take_followed_link(link, page, FollowedIn::TopLevelPage));
    policy.set(true, {});
    EXPECT(policy.take_followed_link(link, page, FollowedIn::TopLevelPage));
    EXPECT(!policy.take_followed_link(link, page, FollowedIn::TopLevelPage));

    policy.did_receive_press(mouse_press(Web::UIEvents::Mod_Shift));
    EXPECT(policy.take_followed_link(link, page, FollowedIn::Frame));
    policy.did_receive_press(key_press(Web::UIEvents::Key_Return, Web::UIEvents::Mod_Shift));
    EXPECT(policy.take_followed_link(link, page, FollowedIn::TopLevelPage));

    policy.did_receive_press(mouse_press(Web::UIEvents::Mod_Shift));
    EXPECT(policy.take_new_view());
    EXPECT(!policy.take_new_view());

    // Other presses leave links as they are, and so does a link that another application opens.
    Web::InputEvent const presses[] {
        mouse_press(),
        mouse_press(Web::UIEvents::Mod_Ctrl | Web::UIEvents::Mod_Shift),
        mouse_press(Web::UIEvents::Mod_Super | Web::UIEvents::Mod_Shift),
        mouse_press(Web::UIEvents::Mod_Shift, Web::UIEvents::MouseButton::Middle),
        key_press(Web::UIEvents::Key_Return),
        key_press(Web::UIEvents::Key_A, Web::UIEvents::Mod_Shift),
    };
    for (auto const& press : presses) {
        policy.did_receive_press(press);
        EXPECT(!policy.take_new_view());
        EXPECT(!policy.take_followed_link(link, page, FollowedIn::TopLevelPage));
    }
    policy.did_receive_press(mouse_press(Web::UIEvents::Mod_Shift));
    EXPECT(!policy.take_followed_link(parse_url("mailto:someone@example.com"sv), page, FollowedIn::TopLevelPage));

    // A press of long ago no longer follows a link.
    auto now = MonotonicTime::now();
    policy.did_receive_press(mouse_press(Web::UIEvents::Mod_Shift), now);
    EXPECT(!policy.take_followed_link(link, page, FollowedIn::TopLevelPage, now + AK::Duration::from_seconds(60)));
}

TEST_CASE(links_from_a_pinned_page_to_other_sites_open_a_peek)
{
    auto home = parse_url("https://mail.example.com/"sv);
    auto page = parse_url("https://www.example.com/inbox"sv);
    auto same_site = parse_url("https://example.com/link"sv);
    auto other_site = parse_url("https://example.org/"sv);
    ElytraPeekPolicy policy;
    policy.set(true, home);

    EXPECT(!policy.take_followed_link(other_site, page, FollowedIn::TopLevelPage));
    policy.did_receive_press(mouse_press());
    EXPECT(!policy.take_followed_link(same_site, page, FollowedIn::TopLevelPage));
    EXPECT(!policy.take_followed_link(other_site, page, FollowedIn::Frame));
    EXPECT(!policy.take_new_view());
    EXPECT(policy.take_followed_link(other_site, page, FollowedIn::TopLevelPage));

    // Once the tab has left its site, its links work in place, back home too.
    policy.did_receive_press(mouse_press());
    EXPECT(!policy.take_followed_link(parse_url("https://example.net/"sv), other_site, FollowedIn::TopLevelPage));
    EXPECT(!policy.take_followed_link(home, other_site, FollowedIn::TopLevelPage));
}
