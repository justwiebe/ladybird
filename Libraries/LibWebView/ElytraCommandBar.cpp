/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/AnyOf.h>
#include <AK/CharacterTypes.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Math.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibWebView/ElytraCommandBar.h>
#include <LibWebView/URL.h>

namespace WebView {

void ElytraCommandRegistry::add(ElytraCommand command)
{
    for (auto& existing : m_commands) {
        if (existing.id == command.id) {
            existing = move(command);
            return;
        }
    }
    m_commands.append(move(command));
}

void ElytraCommandRegistry::remove(StringView id)
{
    m_commands.remove_first_matching([&](auto const& command) { return command.id == id; });
}

Optional<ElytraCommand const&> ElytraCommandRegistry::find(StringView id) const
{
    for (auto const& command : m_commands) {
        if (command.id == id)
            return command;
    }
    return {};
}

bool ElytraCommandRegistry::run(StringView id) const
{
    auto command = find(id);
    if (!command.has_value() || !command->is_enabled() || !command->run)
        return false;
    command->run();
    return true;
}

// NB: Bytes outside ASCII belong to the words they're in, so that words in other scripts stay whole.
static bool is_word_character(char character)
{
    return is_ascii_alphanumeric(character) || static_cast<u8>(character) >= 0x80;
}

static Vector<StringView> words_of(StringView text)
{
    return text.split_view_if([](char character) { return !is_word_character(character); });
}

ElytraMatchQuality elytra_match_quality(StringView query, StringView text)
{
    query = query.trim_whitespace();
    if (query.is_empty() || text.is_empty())
        return ElytraMatchQuality::None;

    if (text.equals_ignoring_ascii_case(query))
        return ElytraMatchQuality::Exact;
    if (text.starts_with(query, CaseSensitivity::CaseInsensitive))
        return ElytraMatchQuality::Prefix;

    auto text_words = words_of(text);
    auto query_words = words_of(query);
    if (!query_words.is_empty()) {
        auto every_word_starts_a_word = all_of(query_words, [&](auto query_word) {
            return any_of(text_words, [&](auto text_word) { return text_word.starts_with(query_word, CaseSensitivity::CaseInsensitive); });
        });
        if (every_word_starts_a_word)
            return ElytraMatchQuality::WordPrefix;
    }

    if (text.contains(query, CaseSensitivity::CaseInsensitive))
        return ElytraMatchQuality::Substring;
    return ElytraMatchQuality::None;
}

String elytra_comparable_address(StringView address)
{
    auto text = address.trim_whitespace();
    for (auto scheme : { "https://"sv, "http://"sv }) {
        if (text.starts_with(scheme, CaseSensitivity::CaseInsensitive)) {
            text = text.substring_view(scheme.length());
            break;
        }
    }
    if (text.starts_with("www."sv, CaseSensitivity::CaseInsensitive))
        text = text.substring_view(4);
    if (auto fragment = text.find('#'); fragment.has_value())
        text = text.substring_view(0, *fragment);
    while (text.ends_with('/'))
        text = text.substring_view(0, text.length() - 1);

    StringBuilder builder;
    for (auto character : text)
        builder.append(to_ascii_lowercase(character));
    return builder.to_string_without_validation();
}

// Rows rank by tier first, then by how well they match within it.
static constexpr i32 TAB_TIER = 4000;
static constexpr i32 PLACE_TIER = 3000;
static constexpr i32 WEAK_COMMAND_TIER = 2000;
static constexpr i32 WEB_TIER = 1000;
static constexpr i32 QUALITY_STEP = 100;
// The closed tabs come below every open one, in the order they closed.
static constexpr i32 CLOSED_TAB_SCORE = -1;
// A command named by the text ranks just above a tab that matches as well, and any other command just below.
static constexpr i32 FAVORED_COMMAND_BONUS = 50;
static constexpr i32 COMMAND_PENALTY = -50;

static i32 quality_score(ElytraMatchQuality quality)
{
    return static_cast<i32>(quality) * QUALITY_STEP;
}

static ElytraMatchQuality better(ElytraMatchQuality a, ElytraMatchQuality b)
{
    return static_cast<u8>(a) >= static_cast<u8>(b) ? a : b;
}

static StringView without_ellipsis(StringView title)
{
    for (auto ellipsis : { "…"sv, "..."sv }) {
        if (title.ends_with(ellipsis))
            return title.substring_view(0, title.length() - ellipsis.length());
    }
    return title;
}

static ElytraMatchQuality tab_match_quality(StringView needle, ElytraCommandBarTab const& tab)
{
    return better(elytra_match_quality(needle, tab.title), elytra_match_quality(needle, address_text_without_scheme(tab.url)));
}

static ElytraCommandBarResultKind tab_kind(ElytraCommandBarTab const& tab)
{
    if (tab.is_favorite)
        return ElytraCommandBarResultKind::Favorite;
    if (tab.is_pinned)
        return ElytraCommandBarResultKind::PinnedItem;
    return ElytraCommandBarResultKind::OpenTab;
}

static ElytraCommandBarResult result_for_tab(ElytraCommandBarTab const& tab, i32 score)
{
    return {
        .kind = tab_kind(tab),
        .title = tab.title.is_empty() ? tab.url : tab.title,
        .detail = MUST(String::from_utf8(address_text_without_scheme(tab.url))),
        .space_name = tab.space_name,
        .completion = tab.title.is_empty() ? tab.url : tab.title,
        .tab_id = tab.id,
        .command_id = {},
        .text_to_load = {},
        .favicon_png = {},
        .shortcut = {},
        .score = score,
    };
}

static ElytraCommandBarResult result_for_command(ElytraCommand const& command, i32 score)
{
    return {
        .kind = ElytraCommandBarResultKind::Command,
        .title = command.title,
        .detail = {},
        .space_name = {},
        .completion = MUST(String::formatted("{} {}", ELYTRA_COMMAND_PREFIX, without_ellipsis(command.title))),
        .tab_id = {},
        .command_id = command.id,
        .text_to_load = {},
        .favicon_png = {},
        .shortcut = command.shortcut,
        .state = command.state,
        .score = score,
    };
}

static ElytraCommandBarResult result_for_closed_tab(ElytraCommandBarClosedTab const& tab)
{
    return {
        .kind = ElytraCommandBarResultKind::RecentlyClosed,
        .title = tab.title.is_empty() ? tab.url : tab.title,
        .detail = MUST(String::from_utf8(address_text_without_scheme(tab.url))),
        .space_name = {},
        .completion = tab.title.is_empty() ? tab.url : tab.title,
        .tab_id = {},
        .closed_tab_id = tab.id,
        .command_id = {},
        .text_to_load = {},
        .favicon_png = tab.favicon_png,
        .shortcut = {},
        .score = CLOSED_TAB_SCORE,
    };
}

struct CommandMatch {
    ElytraMatchQuality quality { ElytraMatchQuality::None };
    // The text names the command: it is one of the command's words, or one of its keywords, or starts its title.
    bool is_named { false };
};

static CommandMatch match_command(StringView needle, ElytraCommand const& command)
{
    auto title = without_ellipsis(command.title);
    // A command that asks for more, such as "Switch to Space…", gives way to the commands it leads to once the text goes
    // past its title.
    if (title.length() < command.title.bytes_as_string_view().length() && needle.length() > title.length() && needle.starts_with(title, CaseSensitivity::CaseInsensitive))
        return {};
    CommandMatch match { .quality = elytra_match_quality(needle, title) };
    for (auto const& keyword : command.keywords) {
        auto keyword_quality = elytra_match_quality(needle, keyword);
        match.quality = better(match.quality, keyword_quality);
        if (keyword_quality >= ElytraMatchQuality::Prefix)
            match.is_named = true;
    }
    if (match.quality == ElytraMatchQuality::Exact)
        match.is_named = true;
    if (any_of(words_of(title), [&](auto word) { return word.equals_ignoring_ascii_case(needle); }))
        match.is_named = true;
    // NB: A few letters that start the title, such as "rel" for Reload, name it too, while one or two may as well start
    //     a page's title.
    if (needle.length() >= 3 && title.starts_with(needle, CaseSensitivity::CaseInsensitive))
        match.is_named = true;
    return match;
}

static bool is_web_suggestion(AutocompleteSuggestion const& suggestion)
{
    switch (suggestion.source) {
    case AutocompleteSuggestionSource::Search:
    case AutocompleteSuggestionSource::ChooseSearchEngine:
    case AutocompleteSuggestionSource::RemoteURL:
        return true;
    default:
        return false;
    }
}

static ElytraCommandBarResultKind suggestion_kind(AutocompleteSuggestion const& suggestion)
{
    switch (suggestion.source) {
    case AutocompleteSuggestionSource::History:
    case AutocompleteSuggestionSource::Adaptive:
        return ElytraCommandBarResultKind::History;
    case AutocompleteSuggestionSource::Bookmark:
        return ElytraCommandBarResultKind::Bookmark;
    case AutocompleteSuggestionSource::LiteralURL:
    case AutocompleteSuggestionSource::WebUI:
    case AutocompleteSuggestionSource::RemoteURL:
        return ElytraCommandBarResultKind::Address;
    case AutocompleteSuggestionSource::Search:
    case AutocompleteSuggestionSource::ChooseSearchEngine:
        return ElytraCommandBarResultKind::Search;
    }
    VERIFY_NOT_REACHED();
}

static ElytraMatchQuality suggestion_match_quality(StringView needle, AutocompleteSuggestion const& suggestion)
{
    switch (suggestion.match_class) {
    case AutocompleteMatchClass::ExactURL:
    case AutocompleteMatchClass::ExactTitle:
    case AutocompleteMatchClass::AdaptiveExact:
        return ElytraMatchQuality::Exact;
    case AutocompleteMatchClass::URLPrefix:
    case AutocompleteMatchClass::TitlePrefix:
    case AutocompleteMatchClass::AdaptivePrefix:
        return ElytraMatchQuality::Prefix;
    case AutocompleteMatchClass::URLSubstring:
    case AutocompleteMatchClass::TitleSubstring:
        return ElytraMatchQuality::Substring;
    case AutocompleteMatchClass::None:
        break;
    }
    auto quality = elytra_match_quality(needle, address_text_without_scheme(suggestion.text));
    if (suggestion.title.has_value())
        quality = better(quality, elytra_match_quality(needle, *suggestion.title));
    return better(quality, ElytraMatchQuality::Substring);
}

static ElytraCommandBarResult result_for_suggestion(AutocompleteSuggestion const& suggestion, i32 score)
{
    auto kind = suggestion_kind(suggestion);
    auto is_page = kind != ElytraCommandBarResultKind::Search;
    auto title = suggestion.title.has_value() && !suggestion.title->is_empty() ? *suggestion.title : autocomplete_suggestion_display_text(suggestion);
    return {
        .kind = kind,
        .title = move(title),
        .detail = is_page ? MUST(String::from_utf8(address_text_without_scheme(suggestion.text))) : String {},
        .space_name = {},
        .completion = suggestion.text,
        .tab_id = {},
        .command_id = {},
        .text_to_load = suggestion.text,
        .favicon_png = suggestion.favicon_png,
        .shortcut = {},
        .score = score,
    };
}

Vector<ElytraCommandBarResult> rank_elytra_command_bar_results(ElytraCommandBarQuery const& query)
{
    auto text = query.text.trim_whitespace();
    auto commands_only = query.mode == ElytraCommandBarMode::Everything && text.starts_with(ELYTRA_COMMAND_PREFIX);
    auto needle = commands_only ? text.substring_view(ELYTRA_COMMAND_PREFIX.length()).trim_whitespace() : text;

    Vector<ElytraCommandBarResult> results;

    if (query.mode == ElytraCommandBarMode::TabsOnly) {
        for (auto const& tab : query.tabs) {
            if (needle.is_empty()) {
                results.append(result_for_tab(tab, 0));
                continue;
            }
            if (auto quality = tab_match_quality(needle, tab); quality != ElytraMatchQuality::None)
                results.append(result_for_tab(tab, quality_score(quality)));
        }
        for (auto const& tab : query.closed_tabs) {
            if (needle.is_empty() || elytra_match_quality(needle, tab.title) != ElytraMatchQuality::None || elytra_match_quality(needle, address_text_without_scheme(tab.url)) != ElytraMatchQuality::None)
                results.append(result_for_closed_tab(tab));
        }
    } else if (commands_only) {
        if (query.commands) {
            for (auto const& command : query.commands->commands()) {
                if (!command.is_enabled())
                    continue;
                if (needle.is_empty()) {
                    if (command.is_listed_without_query)
                        results.append(result_for_command(command, 0));
                    continue;
                }
                if (auto match = match_command(needle, command); match.quality != ElytraMatchQuality::None)
                    results.append(result_for_command(command, quality_score(match.quality) + (match.is_named ? FAVORED_COMMAND_BONUS : 0)));
            }
            if (needle.is_empty()) {
                quick_sort(results, [](auto const& a, auto const& b) { return a.title.bytes_as_string_view() < b.title.bytes_as_string_view(); });
            }
        }
    } else if (!needle.is_empty()) {
        // The tabs that match, and those that show a page that matches, which take that page's place.
        HashMap<String, size_t> tab_index_by_address;
        Vector<Optional<i32>> tab_scores;
        tab_scores.resize(query.tabs.size());
        for (size_t index = 0; index < query.tabs.size(); ++index) {
            auto const& tab = query.tabs[index];
            tab_index_by_address.ensure(elytra_comparable_address(tab.url), [&] { return index; });
            if (auto quality = tab_match_quality(needle, tab); quality != ElytraMatchQuality::None)
                tab_scores[index] = (tab.is_loaded ? TAB_TIER : PLACE_TIER) + quality_score(quality);
        }

        Vector<ElytraCommandBarResult> places_and_web;
        for (size_t index = 0; index < query.suggestions.size(); ++index) {
            auto const& suggestion = query.suggestions[index];
            auto is_web = is_web_suggestion(suggestion);
            auto quality = suggestion_match_quality(needle, suggestion);
            auto rank_in_list = static_cast<i32>(min(index, 99uz));

            if (!is_web || suggestion.source == AutocompleteSuggestionSource::RemoteURL) {
                if (auto tab_index = tab_index_by_address.get(elytra_comparable_address(suggestion.text)); tab_index.has_value()) {
                    auto const& tab = query.tabs[*tab_index];
                    auto score = (tab.is_loaded ? TAB_TIER : PLACE_TIER) + quality_score(quality);
                    tab_scores[*tab_index] = max(tab_scores[*tab_index].value_or(score), score);
                    continue;
                }
            }

            i32 score = 0;
            if (suggestion.source == AutocompleteSuggestionSource::LiteralURL && suggestion.is_verbatim)
                score = PLACE_TIER + 999;
            else if (is_web)
                score = WEB_TIER + (suggestion.is_verbatim ? 999 : 500 - rank_in_list);
            else
                score = PLACE_TIER + quality_score(quality) - rank_in_list;
            places_and_web.append(result_for_suggestion(suggestion, score));
        }

        for (size_t index = 0; index < query.tabs.size(); ++index) {
            if (tab_scores[index].has_value())
                results.append(result_for_tab(query.tabs[index], *tab_scores[index]));
        }

        if (query.commands) {
            for (auto const& command : query.commands->commands()) {
                if (!command.is_enabled())
                    continue;
                auto match = match_command(needle, command);
                if (match.quality == ElytraMatchQuality::None)
                    continue;
                i32 score = 0;
                if (match.is_named)
                    score = TAB_TIER + quality_score(match.quality) + FAVORED_COMMAND_BONUS;
                else if (match.quality >= ElytraMatchQuality::WordPrefix)
                    score = TAB_TIER + quality_score(match.quality) + COMMAND_PENALTY;
                else
                    score = WEAK_COMMAND_TIER + quality_score(match.quality);
                results.append(result_for_command(command, score));
            }
        }

        results.extend(move(places_and_web));
    }

    // NB: Rows that score the same keep the order they were added in: tabs, commands, places, then the web.
    Vector<size_t> order;
    for (size_t index = 0; index < results.size(); ++index)
        order.append(index);
    quick_sort(order, [&](size_t a, size_t b) {
        if (results[a].score != results[b].score)
            return results[a].score > results[b].score;
        return a < b;
    });

    Vector<ElytraCommandBarResult> ranked;
    for (auto index : order) {
        if (ranked.size() == query.limit)
            break;
        ranked.append(move(results[index]));
    }
    return ranked;
}

static double site_score(HistoryEntry const& entry, UnixDateTime now)
{
    auto days_since = [&](UnixDateTime time) { return max(0.0, static_cast<double>((now - time).to_seconds()) / 86'400.0); };
    // NB: This is how the location bar's suggestions age the score, by half every 30 days. The last day's visits count
    //     for more, so that a site found today shows among those visited for months.
    auto frequency = entry.decayed_visit_score * AK::pow(0.5, days_since(entry.score_updated_at) / 30.0);
    return frequency + (3.0 / (1.0 + days_since(entry.last_visited_time)));
}

Vector<ElytraCommandBarResult> suggest_elytra_command_bar_results(ElytraCommandBarSuggestionQuery const& query)
{
    Vector<ElytraCommandBarResult> results;

    // The tabs the user selected come first, then those opened in the background and not looked at yet. A Favorite or a
    // pinned item that hasn't loaded isn't open.
    Vector<size_t> tab_order;
    HashTable<String> open_addresses;
    for (size_t index = 0; index < query.tabs.size(); ++index) {
        auto const& tab = query.tabs[index];
        open_addresses.set(elytra_comparable_address(tab.url));
        if (tab.is_current || tab.is_blank || (tab.title.is_empty() && tab.url.is_empty()))
            continue;
        if (!tab.is_loaded && (tab.is_favorite || tab.is_pinned))
            continue;
        tab_order.append(index);
    }
    quick_sort(tab_order, [&](size_t a, size_t b) {
        auto const& a_used = query.tabs[a].last_used;
        auto const& b_used = query.tabs[b].last_used;
        if (a_used != b_used)
            return a_used.has_value() && (!b_used.has_value() || *a_used > *b_used);
        return a < b;
    });
    for (auto index : tab_order) {
        if (results.size() == query.tab_limit)
            break;
        results.append(result_for_tab(query.tabs[index], 0));
    }

    struct Site {
        double score { 0 };
        double best_page_score { 0 };
        size_t best_page { 0 };
    };
    OrderedHashMap<String, Site> sites;
    for (size_t index = 0; index < query.history.size(); ++index) {
        auto const& entry = query.history[index];
        // NB: A page that only redirected to another, or was only reloaded, has no score.
        if (!entry.url.bytes_as_string_view().starts_with("http"sv) || entry.decayed_visit_score <= 0)
            continue;
        auto address = elytra_comparable_address(entry.url);
        if (open_addresses.contains(address))
            continue;
        auto host = address.bytes_as_string_view().substring_view(0, address.bytes_as_string_view().find_any_of("/?"sv).value_or(address.bytes_as_string_view().length()));
        auto score = site_score(entry, query.now);
        auto& site = sites.ensure(MUST(String::from_utf8(host)));
        site.score += score;
        if (score > site.best_page_score) {
            site.best_page_score = score;
            site.best_page = index;
        }
    }
    Vector<Site> ranked_sites;
    for (auto const& entry : sites)
        ranked_sites.append(entry.value);
    quick_sort(ranked_sites, [](auto const& a, auto const& b) {
        return a.score != b.score ? a.score > b.score : a.best_page < b.best_page;
    });
    for (auto const& site : ranked_sites.span().trim(query.site_limit)) {
        auto const& entry = query.history[site.best_page];
        AutocompleteSuggestion suggestion;
        suggestion.source = AutocompleteSuggestionSource::History;
        suggestion.text = entry.url;
        suggestion.title = entry.title;
        suggestion.favicon_png = entry.favicon_png;
        results.append(result_for_suggestion(suggestion, 0));
    }
    return results;
}

Appearance appearance_with_interface_theme(Appearance appearance, ThemePreference theme)
{
    appearance.interface_theme = theme;
    // NB: On System, websites follow the interface theme.
    if (appearance.website_color_scheme != theme)
        appearance.website_color_scheme = ThemePreference::System;
    return appearance;
}

}
