/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibWebView/Autocomplete.h>
#include <LibWebView/Export.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/Settings.h>

namespace WebView {

// A command of the Elytra layout's Command Bar: something the browser can do, found by its title or its keywords.
struct WEBVIEW_API ElytraCommand {
    String id;
    String title;
    Vector<String> keywords;
    // The shortcut that also runs it, as the platform writes it, if it has one.
    String shortcut;
    // Without this, the command is always enabled.
    Function<bool()> enabled;
    Function<void()> run;
    // A command that only makes sense once typed for, such as switching to one particular space, is left out of the
    // list of every command.
    bool is_listed_without_query { true };
    // What a setting is set to now, such as "On", or "Current" for the choice in use.
    String state {};

    bool is_enabled() const { return !enabled || enabled(); }
};

// The commands the Command Bar can run, each under an id of its own.
class WEBVIEW_API ElytraCommandRegistry {
public:
    AK_ALLOC_WITH_KMALLOC;

    // Adding a command under an id that is taken replaces the command that had it.
    void add(ElytraCommand);
    void remove(StringView id);
    void clear() { m_commands.clear(); }

    Optional<ElytraCommand const&> find(StringView id) const;
    Vector<ElytraCommand> const& commands() const { return m_commands; }
    size_t size() const { return m_commands.size(); }

    // Runs the command, if there is one under the id and it's enabled. Returns whether it ran.
    bool run(StringView id) const;

private:
    Vector<ElytraCommand> m_commands;
};

// How well typed text matches a title, a keyword or an address, ignoring ASCII case.
enum class ElytraMatchQuality : u8 {
    None,
    // The text is somewhere in it.
    Substring,
    // Each word of the text starts a word of it.
    WordPrefix,
    Prefix,
    Exact,
};
WEBVIEW_API ElytraMatchQuality elytra_match_quality(StringView query, StringView text);

// An address as the Command Bar compares it: without its scheme, "www.", fragment or trailing slash, in ASCII lower
// case. Two addresses that compare equal go to the same page.
WEBVIEW_API String elytra_comparable_address(StringView);

// A tab of the window, in any of its spaces, which the Command Bar can switch to.
struct WEBVIEW_API ElytraCommandBarTab {
    // Stands for the tab, for the window that listed it.
    u64 id { 0 };
    String title;
    String url;
    // The space it belongs to, when the window has more than one. A Favorite belongs to every space.
    Optional<String> space_name;
    // A Favorite or a pinned item that hasn't loaded is a place to go back to, more than an open tab.
    bool is_loaded { true };
    bool is_favorite { false };
    bool is_pinned { false };
    bool is_current { false };
    // An empty new tab, which is no place to go back to.
    bool is_blank { false };
    // The place of the tab among those the user selected, higher for a later one. None if it never was.
    Optional<u64> last_used {};
};

// A tab or a window that was closed, which the Command Bar can reopen.
struct WEBVIEW_API ElytraCommandBarClosedTab {
    i64 id { 0 };
    String title;
    // None for a window.
    String url;
    Optional<ByteBuffer> favicon_png {};
};

enum class ElytraCommandBarMode : u8 {
    // Tabs, commands, places and the web.
    Everything,
    // Only the window's tabs, and those closed recently, for View ▸ Search Tabs….
    TabsOnly,
};

enum class ElytraCommandBarResultKind : u8 {
    OpenTab,
    Favorite,
    PinnedItem,
    RecentlyClosed,
    Command,
    History,
    Bookmark,
    // An address typed or suggested, or one of the browser's own pages.
    Address,
    Search,
};

struct WEBVIEW_API ElytraCommandBarResult {
    ElytraCommandBarResultKind kind { ElytraCommandBarResultKind::Search };
    String title;
    // The address, for a page or a tab.
    String detail;
    // The space of a tab, when the window has more than one.
    Optional<String> space_name;
    // What Tab puts in the field.
    String completion;
    // What the row goes to: a tab, a closed tab, a command, or text to load.
    Optional<u64> tab_id;
    Optional<i64> closed_tab_id {};
    Optional<String> command_id;
    String text_to_load;
    // Where a page's favicon comes from, if not from a tab.
    Optional<ByteBuffer> favicon_png;
    String shortcut;
    // What the setting that a command changes is set to.
    String state {};
    i32 score { 0 };

    bool switches_to_tab() const { return tab_id.has_value(); }
};

struct ElytraCommandBarQuery {
    StringView text;
    ElytraCommandBarMode mode { ElytraCommandBarMode::Everything };
    ReadonlySpan<ElytraCommandBarTab> tabs;
    ElytraCommandRegistry const* commands { nullptr };
    // The location bar's suggestions for the text, in the order it ranked them.
    ReadonlySpan<AutocompleteSuggestion> suggestions;
    // The tabs closed recently, the last one first, which only the tabs-only mode lists.
    ReadonlySpan<ElytraCommandBarClosedTab> closed_tabs {};
    size_t limit { 8 };
};

// Text that starts with this asks for commands only.
static constexpr auto ELYTRA_COMMAND_PREFIX = ">"sv;

// The rows of the Command Bar for the text: open tabs first, then history, bookmarks, Favorites and pinned items, then
// the web. Commands rank with the tabs by how well they match, and a command's own words, or ">", put them first. A page
// that a tab already shows becomes that tab, so Return switches to it rather than opening it again.
WEBVIEW_API Vector<ElytraCommandBarResult> rank_elytra_command_bar_results(ElytraCommandBarQuery const&);

struct ElytraCommandBarSuggestionQuery {
    ReadonlySpan<ElytraCommandBarTab> tabs;
    // Pages of the browsing history. A private window has none.
    ReadonlySpan<HistoryEntry> history;
    UnixDateTime now;
    size_t tab_limit { 4 };
    size_t site_limit { 4 };
};

// The rows of the Command Bar before anything is typed: the other open tabs, the one used last first, then the sites
// visited often or recently, one page of each, without the pages that a tab shows.
WEBVIEW_API Vector<ElytraCommandBarResult> suggest_elytra_command_bar_results(ElytraCommandBarSuggestionQuery const&);

// The appearance with another interface theme, which websites end up following: a color scheme of their own stays only
// if it is the same as the theme.
WEBVIEW_API Appearance appearance_with_interface_theme(Appearance, ThemePreference);

}
