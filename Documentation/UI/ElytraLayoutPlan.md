# Elytra layout for Ladybird: plan

Status: phases 1 to 4, 6 and 7 are implemented; phase 5 is deferred at the user's request; the rest is a draft. Out of scope by request: Boosts, Easels, Notes. The layout is now called **Elytra** (a ladybird's folding wing covers), as Arc is another company's trademark: code, files and docs use that name, and Arc only names the inspiration. Settings saved before the rename store the layout as `"arc"`, which is still read as Elytra. Read the Upstream compatibility section before starting a phase.

## 1. What Arc does (the parts we want)

| Arc feature | What it is |
|---|---|
| Sidebar instead of a tab strip | One collapsible column on the left: address/site info at the top, then Favorites, then Pinned tabs, then today's tabs, with Spaces at the bottom. `Cmd+S` hides it; with it hidden, moving the pointer to the left edge slides it over the page. The page is drawn as an inset card with rounded corners. |
| Favorites | A grid of icon tiles at the top of the sidebar. They are the same in every Space. |
| Pinned tabs | Belong to one Space and persist. Closing one unloads it but keeps the entry; it remembers its "home" URL, and you can go back to it. They can be grouped in folders, nested. Drag a tab above the divider (or `Cmd+D`) to pin it. |
| Today tabs | Everything that isn't pinned. A "Clear" button closes them all. They auto-archive. |
| Auto-archive | Unpinned tabs you haven't looked at for 12 h (configurable: 12 h, 24 h, 7 d, 30 d) close themselves and go into an Archive you can search and restore from. |
| Spaces | Named workspaces, each with its own icon or emoji, color/gradient theme, pinned tabs and today tabs. Switch with the icons at the foot of the sidebar, `Ctrl+1…9`, or a two-finger swipe across the sidebar. Tabs can be moved between Spaces. |
| Profiles per Space | A Space can use its own profile (cookies, logins, history), so Work never sees Personal's sessions. |
| Command Bar | `Cmd+T` opens a centered, Spotlight-like palette. It searches the web, history and open tabs (so you go to the tab you already have instead of opening it again), and runs browser commands ("Copy URL", "Pin tab", "Move to Space…", "View Archive", "New Space", …). `Cmd+L` opens it on the current URL. |
| Split View | Up to four tabs side by side in one window. The split shows as one row in the sidebar and can be pinned, so it reopens as a split. |
| Peek | Shift-click a link (or follow a link off a pinned tab's site) and it opens in a floating card over the current page. Close it with Esc, or promote it to a tab. |
| Little Arc | A small, minimal window for links opened from other apps. It can be closed or moved into a Space as a tab. |

Sources: [Arc 2023 release notes](https://resources.arc.net/hc/en-us/articles/20498377604887), [How-To Geek](https://www.howtogeek.com/888738/ways-arc-transforms-your-web-browser-experience/), [SlashGear](https://www.slashgear.com/1634601/best-arc-browser-features/), [Zapier review](https://www.zapier.com/blog/arc-browser-review), [allthings.how](https://allthings.how/how-to-use-the-arc-browser), [TidBITS](https://tidbits.com/2023/05/01/arc-will-change-the-way-you-work-on-the-web/).

## 2. What this tree already has

Much of Arc's sidebar is already in `UI/Qt`:

- **Vertical tabs** (`TabLayout::VerticalCollapsed/VerticalExpanded` in `UI/Qt/TabBar.h`), on the left or right, resizable, with a persisted width (`Settings::vertical_tabs_expanded_width`).
- **"Everything in sidebar"** (`Settings::everything_in_sidebar`): nav buttons and the address field move into the sidebar and the toolbar row goes away. This is Arc's sidebar header.
- **Expand on hover** (`vertical_tabs_expand_on_hover`) with a delay and an animation. This is close to Arc's hidden-sidebar slide-out.
- **Pinned tabs** as a tile grid when expanded, one icon column when collapsed. This looks like Arc's Favorites.
- **Bookmarks can live in the sidebar** (`bookmarks_are_in_sidebar()`), with folders (`BookmarkStore`).
- **Toggle sidebar** action (`Ctrl/Cmd+Shift+S`, `ApplicationActions.cpp:404`).
- **Tab search** (`AllTabsPopover`, `Ctrl+Shift+A`) and a full **omnibox** pipeline (`LibWebView/Omnibox`, `AutocompleteMuxer`, `AutocompleteRanker`).
- **Tab discarding** after N hidden minutes (`discard_hidden_tabs_after_minutes`) and `DiscardBlockers`, which an archive policy can reuse.
- **SessionStore** (SQLite) with windows, tab order, pinned state and a recently-closed stack.
- **WebUI pages** (`Base/res/ladybird/about-pages/`: history, bookmarks, settings/tabs.js) to copy for `about:archive` and Space settings.

What's missing: Spaces, separating Favorites from Pinned from Today, pinned entries that persist and remember their home URL, sidebar folders for tabs, auto-archive, the Command Bar, Split View, Peek, a mini window like Little Arc, and profiles per Space.

## 3. Changes, in phases

Each phase can ship on its own behind a setting. Phases 1 to 4 are the "Elytra layout". Phases 5 to 7 add the bigger features.

### Phase 1: "Elytra layout" preset and the page card

- Add a `sidebar_layout` setting (`Classic`, `Elytra`) to `LibWebView/Settings.{h,cpp}`. `Elytra` implies vertical tabs on the left, `everything_in_sidebar`, and expand-on-hover while collapsed. Expose it in `about-pages/settings/tabs.js`.
- **Page as an inset card**: with the Elytra layout, draw a margin of about 8 px around `m_stacked_widget` in the sidebar color, with rounded corners on the page. Look at `PageHost`/`PageHostMac.mm`, since native page surfaces need clipping, and at `ChromeStyle.cpp`.
- **Hide the sidebar fully**: today it collapses to a 52 px rail. Add a hidden state (0 px) whose slide-out you trigger from the left edge. This reuses the hover-expand machinery in `TabWidget` (`update_vertical_tabs_hover_layout`).
- Update `Documentation/UI/QuietDesign.md` in the same change (its rule: the doc and the canvas never drift apart).

### Phase 2: Favorites, Pinned and Today sections, plus folders (done)

- [x] **Model**: `LibWebView/SidebarStore.{h,cpp}` holds a tree of `SidebarItem { id, space_id (none = Favorite), parent_folder_id, kind (Tab|Folder|Split), title, home_url, icon, order, collapsed }` in memory and writes every change through to SQLite, in the Sessions database. Until there are spaces, every pinned item has space 1 (`DEFAULT_SIDEBAR_SPACE_ID`). `Split` is reserved. A pinned item exists whether or not a live `Tab` backs it. Tests: `Tests/LibWebView/TestSidebarStore.cpp`.
- [x] **Behavior**:
  - Closing a pinned item (×, `Cmd+W`, a page closing itself) unloads its `Tab` and keeps the row. The tab becomes a deferred tab whose first load is the pinned URL, so clicking it loads the pinned URL. It doesn't go through the Hub's discard path, which refuses pinned tabs and keeps the history.
  - A pinned tab that has left its pinned URL's site shows a back arrow in its favicon's place on hover. Its menu has "Back to Pinned URL" and "Make This Page the Pinned URL".
  - Pinning (drag across the divider, the tab's menu, or `Cmd+D`) creates an item. Unpinning (drag below the divider, the menu, `Cmd+D`) deletes it and leaves the live tab in Today.
  - Folders: created, renamed and deleted from the context menus (tab: Move to Folder → New Folder…; folder; divider), nestable, collapse state persisted. Tabs are dragged in and out, or moved with Move to Folder. Deleting a folder deletes what's in it: its tabs that loaded stay, in Today, and the rest close.
  - Favorites: drag onto the grid, or Add to Favorites in the tab's menu. With no Favorites yet, the menu is the way in, as the empty grid has no height to drop on.
  - Today: the divider's Clear button closes every Today tab. If the current tab is in Today, a pinned tab takes over first, or a new tab if there is none.
- [x] **UI**: the Elytra sidebar keeps `TabBar` (see "Widget" below). Its vertical layout has three regions in the Elytra layout: the Favorites grid (the pinned tile grid, `PinnedRegion`), the pinned rows with folder rows between them (`ElytraSidebarSections`, which the tab bar owns), the divider with Clear, and the Today list.
- [x] **Restore**: the sidebar store's `SidebarTabItems` table ties a session tab to its item, written at once like the pin. Launch restore brings pinned items back unloaded and bound to their items. A window shows every item: one that has no tab yet gets an unloaded tab for it. (Phase 2 kept this in a `SessionTabs.sidebar_item_id` column at Sessions schema version 15. The store's schema version 3 moves it out; see [ElytraLayout.md](ElytraLayout.md#model).)
- **Widget**: the plan recommended a new `UI/Qt/Sidebar/SidebarView`. Phase 2 extends `TabBar` instead. Each pinned item is a pinned tab (loaded or not), so every row but the folders' is already a `QTabBar` tab. A second widget would have to rebuild what `TabBar` does for rows: close, audio, microphone and camera buttons, loading rings, title fades, hover and selection animation, cross-window drag, the slide-out and accessibility. Folders are painted rows between the pinned tabs, and a tab in a closed folder has no rect. Drops in the Elytra layout show a marker line instead of moving the other tabs aside, so the drop code stays separate from the horizontal strip's. Revisit this if split view (phase 6) needs a row that holds several tabs.
- **Every window shows the same items**: Favorites and pinned items are application-wide, as in Arc. `Application::sidebar_items_changed()` has every non-private window's `ElytraSidebar` sync: each item gets a tab (unloaded until it is selected), the pinned tabs follow the store's order, and a tab whose item is gone stays in Today if it has loaded, or closes if not. Private windows and popups don't show items: pinning there pins the tab as before. As a consequence, every Arc window keeps pinned tabs, so Launch restore with "Restore previous session" off brings back one window per window that was open at quit.
- **Existing pinned tabs**: on switching to the Elytra layout, a window's pinned tabs become Favorites, as they were tiles at the top of the sidebar, unless an item is already pinned at the tab's URL, which the tab then shows. Back in the other layouts, items' tabs stay pinned tiles. Unpinning one there deletes its item.
- **`Cmd+D`**: in the Elytra layout it pins or unpins the current tab, as in Arc (View → Pin Tab). Toggle Bookmark gives up the shortcut there and stays in the Bookmarks menu and the address field's star. The other layouts keep `Cmd+D` for bookmarks.
- Deferred: dragging folders themselves; dragging a tab from another window straight into the pinned items (it lands in Today); a drop zone for the first Favorite; opening a closed folder when its tab is selected from elsewhere (as with `Cmd+1…9`); showing the pinned items of spaces other than space 1.

### Phase 3: Spaces (done)

The design, metrics and reasoning are in [ElytraLayout.md](ElytraLayout.md#spaces). The code is in `UI/Qt/Elytra/`, `LibWebView/SidebarStore` and `LibWebView/WebUI/ElytraSpacesSettings`.

- [x] **Model**: `SidebarSpace { id, name, icon, color, order }` in `SidebarStore`, in the store's own tables and its own `Sidebar` schema version (version 2). Every store has at least one space. The first is "Personal" (space 1), which the phase 2 items already belonged to. The color is one of the color themes' names, and Neutral follows the application's theme. The profile column is left out until per-space profiles are designed. Tests: `Tests/LibWebView/TestSidebarStore.cpp` (create, rename, reorder, delete with items, per-space items, session keys, migration from version 1).
- [x] **Per-window space**: kept in `SidebarWindowSpaces`, and each tab's space in `SidebarTabSpaces`, both keyed by the session store's ids rather than added as columns on the Sessions tables. Launch restore brings windows back on their spaces.
- [x] **Switching**: `ElytraSpaces` keeps the tabs of the spaces that aren't shown alive, but out of the tab strip. The strip, and so `TabBar` and `BrowserWindow`, only ever sees the Favorites and the shown space's tabs, which keeps the changes to those files to a few hooks. Switching selects the space's last selected tab, or its first Today tab, or a new tab. There is a switcher row centered in the sidebar's footer, Control+1…9 on macOS (⌘1…9 stays with tabs) and Ctrl+Shift+1…9 elsewhere (Ctrl+1…9 and Linux's Alt+1…9 stay with tabs), and a two-finger swipe across the tab list with a 220 ms slide, or an instant switch with reduced motion.
- [x] **Theming**: the chrome's `strip`, `sidebar`, `separator` and `divider` take the space's hue at low saturation, keeping their lightness. The accent, text, selected tab and address field don't change, and the chrome stays neutral with increased contrast. `ElytraTheme` carries the tint in the window's chrome palette, through two hooks in `Theme.cpp`.
- [x] **Move tab to space**: the tab menu's Move to Space ▸, and dropping a tab on a space's icon in the switcher. A pinned tab moves with its item in every window. The Command Bar has Move Tab to Space… too (phase 4).
- [x] **Space management**: the switcher's context menu (New, Edit, Color, Move Left/Right, Delete) and a Spaces card in about:settings (Appearance). Deleting asks first, deletes the space's pinned items and closes its tabs in every window (they can be reopened from History), and its windows go to the neighboring space. The last space stays.
- Tests: the store tests above, and `TestElytraUI` cases for switching, moving tabs and deleting a space.
- Deferred: per-space profiles; showing the other spaces' tabs to extensions (they're left out of the Hub's window reports); beforeunload for those tabs when their window closes; live updates of an open settings page (it fetches the list again when it comes back into view); keyboard focus in the switcher row.

### Phase 4: Command Bar (done)

The design, metrics and reasoning are in [ElytraLayout.md](ElytraLayout.md#command-bar). The code is in `UI/Qt/Elytra/ElytraCommandBar`, `UI/Qt/Elytra/ElytraCommands` and `LibWebView/ElytraCommandBar`.

- [x] **The bar**: `Cmd+T` opens `ElytraCommandBar`, a `Popover` centered over the page. Return switches to the tab that matches, or opens a new tab. New Tab, for a blank tab, moves to `Cmd+Option+N` (Ctrl+Alt+N), which no other shortcut of the browser's uses. The other layouts keep `Cmd+T` for New Tab.
- [x] **Shared logic** in LibWebView (`ElytraCommandBar.{h,cpp}`), with unit tests in `Tests/LibWebView/TestElytraCommandBar.cpp`:
  - `ElytraCommandRegistry`: commands of `{ id, title, keywords, shortcut, enabled(), run() }`.
  - `rank_elytra_command_bar_results()` merges the window's tabs, the commands and the location bar's suggestions into one ranked list, where a page that a tab shows becomes that tab. The plan had a `CommandBarProvider` feed `AutocompleteMuxer` with two new kinds of suggestion. That would have changed upstream's autocomplete types and muxer, so the bar takes the suggestions as upstream's `SuggestionProvider` makes them (history, bookmarks, the search engine) and merges them itself.
- [x] **Commands**: the registry is filled from the application's actions that the window has, as the menus name them, plus the Inspect menu, View History and Clear Browsing Data…, without editing them. The Elytra commands are Copy URL, Pin/Unpin Tab, Add to (or Remove from) Favorites, Move Tab to Space…, Switch to Space…, New Space…, Clear Today, Toggle Sidebar and Close Tab. Split View added its own in phase 6. View Archive comes with phase 5.
- [x] **`Cmd+L`** opens the bar on the current URL, selected, and Return loads in the current tab. A click on the sidebar's address field does the same, and the field stays a display of the domain.
- [x] **One search surface**: in the Elytra layout, View ▸ Search Tabs… (`Cmd+Shift+A`) opens the bar on the window's tabs alone. `AllTabsPopover` is unchanged, and the other layouts keep it.
- Tests: the unit tests above, and `TestElytraUI` cases for `Cmd+T` and switching to a tab, `Cmd+L` and the address field, running commands and the tabs-only mode, and the other layouts' `Cmd+T`.
- [x] **Settings**: dark, light and system appearance, a few switches, and the sections of about:settings are commands. See [ElytraLayout.md](ElytraLayout.md#settings).
- [x] **Follow-ups**: the sidebar's New Tab row opens the bar; recently used tabs and often visited sites show while the field is empty; the tabs-only mode ends with the recently closed tabs; and what gives the address field the keyboard (a new blank tab, launch, F6) opens the bar.
- Deferred: the address field opening the bar when Tab moves the focus to it; telling extensions that `Cmd+Option+N` is taken.

### Phase 5: Auto-archive (deferred)

Deferred at the user's request. The design stays here for when it is picked up again.

- Setting: `archive_today_tabs_after` (12 h default, 24 h, 7 d, 30 d, never).
- A timer per window walks Today tabs. It closes those whose last activation is older than the threshold, unless a `DiscardBlocker` applies (audio, capture, unsaved form, and so on). This is separate from discarding: discarding unloads, archiving closes.
- The archive is `SessionStore`'s closed-unit stack extended with an `Origin::Archived` and a longer retention, or a dedicated table. Add `about:archive` (copy `history.html`), searchable, with restore into the current space. Also a "View Archive" command.

### Phase 6: Split View (done)

- See [ElytraLayout.md](ElytraLayout.md#split-view). The spike found that neither a `SplitContainer` nor reparenting is needed: the panes are ordinary tabs next to each other in the strip, which stay in `m_stacked_widget` and are placed there side by side. So the current tab is the focused pane, and find in page, DevTools and the rest needed no changes. Each pane's page has a page host of its own, as Peek proved.
- The splits are kept by session tab in the sidebar store's schema version 4, not as items of the kind `Split`.
- **Follow-up**: Favorites and pinned tabs can be panes. They keep their places in the strip and the sidebar, and have a segment in the split's row besides, so neither the store's items nor its schema changed. See [Pinned panes](ElytraLayout.md#pinned-panes).
- **Open**: pinning a whole split, which would use `SidebarItemKind::Split`. It isn't a small step: the item needs children with home URLs of their own (a migration), a tab for each child in every window, a tile and a row that hold several tabs, and rules for unloading, unpinning and opening it in two windows at once. Also open: rearranging panes by dragging their segments; and a split coming back when a closed pane is reopened.

### Phase 7: Peek and the mini window (done)

- **Peek**: done, see [ElytraLayout.md](ElytraLayout.md#peek). A `Tab` outside the tab strip, in a card that is a native child widget above the page, so that both pages are live in one window. The Command Bar's popup window wasn't needed.
- **Mini window**: done, see [ElytraLayout.md](ElytraLayout.md#mini-window). A `BrowserWindow` of its own kind, whose toolbar is its header. Links from other apps reach it from `main.cpp`, as `ExternalURLHandler` is for links that leave the browser.

### Deferred: profiles per Space

`WebView::Application::profile()` is one static profile per browser process, and RequestServer/WebContent assume one cookie jar and storage root. Per-Space profiles mean partitioning `CookieJar`, `StorageJar`, `HistoryStore`, `IndexedDBStore` and the service worker cache by a profile key across the IPC boundary. That is engine work, so do it after the UI ships. Interim option: a Space can be marked "private" and use a temporary profile window.

## 4. Testing

- **LibWebView unit tests** for `SidebarStore` (tree moves, pin/unpin, space delete), the archive policy (time and blockers), and command/open-tab ranking. Use the scripted-provider pattern from `Omnibox` tests.
- **Python headless tests** in `Tests/LibWebView` for session restore of spaces and pinned items.
- **Manual checks** on macOS (native traffic lights in the sidebar header, page card clipping) and on Linux/Windows (client-side decorations).

## 5. Suggested order of PRs

1. Settings and preset, hidden sidebar state, page card.
2. ~~`SidebarStore` and `SidebarView` with Favorites, Pinned and Today, no folders.~~ Done, in `TabBar` rather than a `SidebarView`.
3. ~~Folders, drag/drop, persisting pinned home URLs.~~ Done.
4. ~~Spaces (model, switcher, shortcuts, move tab), then theming.~~ Done.
5. ~~Command Bar (registry, open-tab provider, UI, `Cmd+T`/`Cmd+L` rebinding).~~ Done.
6. Auto-archive and `about:archive`. Deferred at the user's request.
7. ~~Split View spike, then implementation.~~ Done.
8. ~~Peek, then the mini window.~~ Done.

## 6. Upstream compatibility

This fork keeps merging upstream Ladybird, which changes `UI/Qt/TabBar.cpp` about twice a day and `BrowserWindow.cpp` nearly as often. Code added inside those files conflicts constantly, so every phase from 3 on follows these rules:

- **New files for Elytra code**: Qt code goes under `UI/Qt/Elytra/` (listed in `UI/Qt/Elytra/Sources.cmake`), and shared logic goes in LibWebView, in files of its own (such as `SidebarStore` and `WebUI/ElytraSpacesSettings`). Name new classes, files and namespaces after Elytra, never Arc.
- **Thin hooks only in upstream files**: a member, an include, or a one-line call at a well-defined point. Prefer composition, signals, observers and event filters to editing upstream functions. Mark each hook `// Elytra:` (`# Elytra:` in CMake, `<!-- Elytra: -->` in HTML, `/* Elytra: */` in CSS) so merges can find them with `git grep -n "Elytra:"`.
- **Elytra-owned schema**: Elytra data lives in its own tables with its own version row (`SidebarStore`'s `Sidebar` row in `SchemaVersions`) and its own migrations. Never bump the Sessions schema for it, and never add columns to upstream tables. Key Elytra rows by upstream ids (session window and tab ids) instead.
- **Elytra docs in [ElytraLayout.md](ElytraLayout.md)**: don't edit QuietDesign.md's paragraphs for Elytra. At most, add a one-line pointer there.
- **Settings that merge cleanly**: a settings section builds itself from its own script (as `settings/spaces.js` does) and its own WebUI handler file, so the upstream page and `SettingsUI.cpp` get one hook line each.
- **Sync with upstream often**: `git remote add upstream https://github.com/LadybirdBrowser/ladybird.git`, then `git fetch upstream && git merge upstream/master`. Merge, don't rebase, as master is pushed.
- **Tests in files of their own**: Elytra's tests go in `TestElytra*.cpp` files (or `TestSidebarStore.cpp`), listed in the test directory's `ElytraTests.cmake`, never in upstream's test files.

A cleanup after phase 3 moved phases 1 and 2 out of upstream's files as well. Every hook in an upstream file is listed in [ElytraLayout.md's Hook points](ElytraLayout.md#hook-points). The upstream classes own the Elytra parts that extend them (`TabBar` owns `ElytraSidebarSections`, `TabWidget` owns `ElytraSidebarChrome`, `BrowserWindow` owns `ElytraSidebar` and `ElytraSpaces`), declare them friends, and call into them at the points where the Elytra layout differs. A friend declaration reaches the class's internals without changing upstream's functions. A hook returns an `Optional` or a `bool` where the Elytra layout replaces upstream's answer, and upstream's own code runs when it returns none.

Some hooks stay inline, with a condition on the Elytra layout, because they change upstream's own expressions rather than add a step:

- `TabWidget`: whether the all-tabs button shows, whether the toggle stays in the corner, the bookmarks and all-tabs buttons' parents in `place_all_tabs_and_sidebar_toggle()`, the resize handle and content separator conditions, and the zero-width check in `update_vertical_tabs_overlay_geometry()`.
- `TabBar`: the `else if` after the sections' paint in `paintEvent()`, and the drag's two conditions in `update_strip_drag()`.
- `BrowserWindow`: the Tab Layout menu's Elytra choice, which takes the place of "In the Sidebar", the layout's order in `update_tabs_display()`, and the deferred restore of pinned items in `restore_tabs()`. `update_tab_close_button()` also keeps a tab's close button when it already has the right one, as it is updated on every sync.
- The about pages' Elytra choice, which takes the place of "Everything in the sidebar".

### Known debt

- `TabBar.cpp` still holds about 55 hooks, for the sections and the chrome, as the sections replace much of the tab bar's vertical layout. Each is a line or two, so a conflict there is small. Should upstream rework the vertical tab bar's layout, `ElytraSidebarSections` may be better as a widget of its own (see "Widget" in phase 2).
- `PageHost::set_corner_radius()` and `set_appkit_window_controls_hidden()` extend upstream's macOS page host and window code, which can't be reached from outside. They are small and general.
