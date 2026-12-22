/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Random.h>
#include <LibWebCommon/HTML/NavigationPopulationRequest.h>
#include <LibWebCommon/HTML/PreparedNavigationDescriptor.h>
#include <LibWebView/CanonicalNavigable.h>
#include <LibWebView/ElytraPeek.h>
#include <LibWebView/URL.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

// A page that takes longer than this to follow a link was no longer answering the press.
static constexpr auto LONGEST_PRESS_DELIVERY = AK::Duration::from_seconds(30);

static bool is_website(URL::URL const& url)
{
    return url.scheme().is_one_of("http"sv, "https"sv) && url.host().has_value();
}

bool are_different_elytra_sites(URL::URL const& a, URL::URL const& b)
{
    if (!a.host().has_value() || !b.host().has_value())
        return a.scheme() != b.scheme() || a.host().has_value() != b.host().has_value();
    auto domain_of_a = a.host()->registrable_domain();
    auto domain_of_b = b.host()->registrable_domain();
    if (domain_of_a.has_value() && domain_of_b.has_value())
        return *domain_of_a != *domain_of_b;
    return *a.host() != *b.host();
}

void ElytraPeekPolicy::set(bool shift_click_opens_peek, Optional<URL::URL> home_url)
{
    m_shift_click_opens_peek = shift_click_opens_peek;
    m_home_url = move(home_url);
}

void ElytraPeekPolicy::did_receive_press(Web::InputEvent const& event, MonotonicTime now)
{
    static constexpr auto held_keys = Web::UIEvents::Mod_Alt | Web::UIEvents::Mod_Ctrl | Web::UIEvents::Mod_Shift | Web::UIEvents::Mod_Super;
    event.visit(
        [&](Web::MouseEvent const& mouse_event) {
            auto is_primary = mouse_event.button == Web::UIEvents::MouseButton::Primary;
            m_last_press = Press { now, is_primary && (mouse_event.modifiers & held_keys) == Web::UIEvents::Mod_Shift };
        },
        [&](Web::KeyEvent const& key_event) {
            auto is_return = key_event.key == Web::UIEvents::KeyCode::Key_Return;
            m_last_press = Press { now, is_return && (key_event.modifiers & held_keys) == Web::UIEvents::Mod_Shift };
        },
        [](auto const&) { });
}

Optional<ElytraPeekPolicy::Press> ElytraPeekPolicy::recent_press(MonotonicTime now) const
{
    if (!m_last_press.has_value() || now - m_last_press->time >= LONGEST_PRESS_DELIVERY)
        return {};
    return m_last_press;
}

bool ElytraPeekPolicy::take_followed_link(URL::URL const& destination, URL::URL const& current_url, FollowedIn followed_in, MonotonicTime now)
{
    auto press = recent_press(now);
    if (!press.has_value())
        return false;

    auto opens_in_peek = m_shift_click_opens_peek && press->with_shift_alone && is_url_handled_internally(destination);
    // A pinned tab that has left its site already, as its address was edited, has no place to keep, so its links work as
    // those of any tab do, until it is back.
    if (!opens_in_peek && m_home_url.has_value() && followed_in == FollowedIn::TopLevelPage) {
        opens_in_peek = is_website(destination)
            && !are_different_elytra_sites(current_url, *m_home_url)
            && are_different_elytra_sites(destination, *m_home_url);
    }
    if (opens_in_peek)
        m_last_press.clear();
    return opens_in_peek;
}

bool ElytraPeekPolicy::take_new_view(MonotonicTime now)
{
    auto press = recent_press(now);
    if (!m_shift_click_opens_peek || !press.has_value() || !press->with_shift_alone)
        return false;
    m_last_press.clear();
    return true;
}

// NB: Only a link that the user follows has their activation. A redirect goes on with the navigation that it redirects,
//     which started before, and a script, a traversal and the browser's UI navigate without one.
bool open_navigation_in_elytra_peek(WebContentPage& page, CanonicalNavigable const& target, URL::URL const& url, Optional<Web::HTML::NavigationStartRequest> const& request)
{
    if (!request.has_value()
        || request->user_involvement != Web::HTML::UserNavigationInvolvement::Activation
        || request->csp_navigation_type != Web::ContentSecurityPolicy::Directives::NavigationType::Other
        || !request->document_resource.has<Empty>()
        || !request->source_snapshot_params.fetch_client.has_value())
        return false;
    auto const& fetch_client = *request->source_snapshot_params.fetch_client;
    auto* view = page.view_if_exists();
    if (!view || !view->on_open_in_elytra_peek)
        return false;

    // A link of a frame that navigates the whole page is the frame's, and not one of the pinned page.
    auto followed_in = target.is_top_level_traversable() && WebContentPage::source_of_navigation(target, page, fetch_client).has_value()
        ? ElytraPeekPolicy::FollowedIn::TopLevelPage
        : ElytraPeekPolicy::FollowedIn::Frame;
    auto source = WebContentPage::find_source_of_navigation(page.client(), fetch_client);
    if (!source.has_value())
        return false;
    if (!view->elytra_peek_policy().take_followed_link(url, view->url(), followed_in))
        return false;

    // NB: The Hub's record of the source document says whether it allows downloading, which its process does not.
    auto source_snapshot_params = request->source_snapshot_params;
    source_snapshot_params.allows_downloading = source->allows_downloading();
    auto navigation_id = generate_random_uuid();
    Web::HTML::PreparedNavigationDescriptor descriptor {
        .url = url,
        .document_resource = {},
        .history_handling = Web::Bindings::NavigationHistoryBehavior::Push,
        .navigation_api_state = {},
        .referrer_policy = request->request_referrer_policy,
        .user_involvement = request->user_involvement,
        .navigation_id = Utf16String::from_ascii_without_validation(navigation_id.bytes()),
        .initial_insertion = Web::HTML::InitialInsertion::No,
        .csp_navigation_type = request->csp_navigation_type,
        .source_snapshot_params = move(source_snapshot_params),
        .initiator_origin_snapshot = request->initiator_origin,
        .initiator_base_url_snapshot = request->initiator_base_url.value_or(URL::about_blank()),
        .source_page_id = source->page_id,
    };
    auto blob_url = BlobURLHandle::for_url(page.client().session().blob_url_store.ptr(), url);
    view->on_open_in_elytra_peek({ move(descriptor), source.release_value(), move(blob_url) });
    return true;
}

}
