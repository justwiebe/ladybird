# Arc-style layout for Ladybird: plan

Status: phases 1 and 2 are implemented; the rest is a draft. Out of scope by request: Boosts, Easels, Notes.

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

What's missing: Spaces, separating Favorites from Pinned from Today, pinned entries that persist and remember their home URL, sidebar folders for tabs, auto-archive, the Command Bar, Split View, Peek, Little Arc and profiles per Space.

## 3. Changes, in phases

Each phase can ship on its own behind a setting. Phases 1 to 4 are the "Arc layout". Phases 5 to 7 add the bigger features.

### Phase 1: "Arc layout" preset and the page card

- Add a `sidebar_layout` setting (`Classic`, `Arc`) to `LibWebView/Settings.{h,cpp}`. `Arc` implies vertical tabs on the left, `everything_in_sidebar`, and expand-on-hover while collapsed. Expose it in `about-pages/settings/tabs.js`.
- **Page as an inset card**: with the Arc layout, draw a margin of about 8 px around `m_stacked_widget` in the sidebar color, with rounded corners on the page. Look at `PageHost`/`PageHostMac.mm`, since native page surfaces need clipping, and at `ChromeStyle.cpp`.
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
- [x] **UI**: the Arc sidebar keeps `TabBar` (see "Widget" below). Its vertical layout has three regions in the Arc layout: the Favorites grid (the pinned tile grid, `PinnedRegion`), the pinned rows with folder rows between them (`TabBar::SidebarSections`), the divider with Clear, and the Today list.
- [x] **SessionStore**: `SessionTabs.sidebar_item_id` ties a live tab to its item, written at once like the pin. Launch restore brings pinned items back unloaded and bound to their items. A window shows every item: one that has no tab yet gets an unloaded tab for it.
- **Widget**: the plan recommended a new `UI/Qt/Sidebar/SidebarView`. Phase 2 extends `TabBar` instead. Each pinned item is a pinned tab (loaded or not), so every row but the folders' is already a `QTabBar` tab. A second widget would have to rebuild what `TabBar` does for rows: close, audio, microphone and camera buttons, loading rings, title fades, hover and selection animation, cross-window drag, the slide-out and accessibility. Folders are painted rows between the pinned tabs, and a tab in a closed folder has no rect. Drops in the Arc layout show a marker line instead of moving the other tabs aside, so the drop code stays separate from the horizontal strip's. Revisit this if split view (phase 6) needs a row that holds several tabs.
- **Every window shows the same items**: Favorites and pinned items are application-wide, as in Arc. `Application::sidebar_items_changed()` has every non-private window sync: each item gets a tab (unloaded until it is selected), the pinned tabs follow the store's order, and a tab whose item is gone stays in Today if it has loaded, or closes if not. Private windows and popups don't show items: pinning there pins the tab as before. As a consequence, every Arc window keeps pinned tabs, so Launch restore with "Restore previous session" off brings back one window per window that was open at quit.
- **Existing pinned tabs**: on switching to the Arc layout, a window's pinned tabs become Favorites, as they were tiles at the top of the sidebar, unless an item is already pinned at the tab's URL, which the tab then shows. Back in the other layouts, items' tabs stay pinned tiles. Unpinning one there deletes its item.
- **`Cmd+D`**: in the Arc layout it pins or unpins the current tab, as in Arc (View → Pin Tab). Toggle Bookmark gives up the shortcut there and stays in the Bookmarks menu and the address field's star. The other layouts keep `Cmd+D` for bookmarks.
- Deferred: dragging folders themselves; dragging a tab from another window straight into the pinned items (it lands in Today); a drop zone for the first Favorite; opening a closed folder when its tab is selected from elsewhere (as with `Cmd+1…9`); showing the pinned items of spaces other than space 1.

### Phase 3: Spaces

- **Model**: `Space { id, name, icon (emoji or symbol), color, order, profile_id (later) }` in `SidebarStore`. Each window has a current space. `SessionStore` tabs gain `space_id`.
- **Switching**: `TabWidget` shows only the current space's tabs. Every `Tab` stays in `m_stacked_widget`, and switching selects the space's last active tab. Add a space switcher row at the foot of the sidebar (`sidebar_footer_reserved_height` already reserves room), `Ctrl+1…9` actions in `ApplicationActions.cpp`, and a horizontal two-finger swipe on the sidebar (`WheelInput.cpp` already parses wheel phases).
- **Theming**: tint the sidebar with the space's color. This conflicts with Quiet's "color only where it means something / accent means you are here". Argue that a space's color is meaning (identity) and keep it a low-saturation tint, never the accent. Write this down in QuietDesign.md.
- **Move tab to space**: a context menu item (`ContextMenus.cpp`) and a Command Bar command.
- **Space management**: create, rename, recolor and delete from the context menu on the switcher, plus a settings section.

### Phase 4: Command Bar

- `Cmd+T` opens `UI/Qt/CommandBar.{h,cpp}`, a centered floating panel built on `Popover`. Enter in the bar opens a new tab, or switches to the matching one. Keep `new_tab_action` reachable (for example `Cmd+Option+N`) for people who want a blank tab.
- **Shared logic** in LibWebView, so you can unit-test it:
  - `CommandBarProvider` feeds the existing `AutocompleteMuxer` with two new candidate kinds: **open tabs** (rank an open tab above opening a duplicate) and **commands**.
  - `CommandRegistry`: a named list of commands, each `{ id, title, keywords, enabled(), run() }`. Fill it from the existing `QAction`s in `ApplicationActions.cpp`, plus new ones: Copy URL, Pin/Unpin, Move to Space…, Switch to Space…, New Space, Clear Today, View Archive, Toggle Sidebar, Split with…, and so on.
- `Cmd+L` opens the Command Bar seeded with the current URL, selected. With the Arc layout the sidebar address field becomes a display that opens the bar when clicked.
- Retire or fold in `AllTabsPopover`. The "one way to do a thing" principle says one search surface.

### Phase 5: Auto-archive

- Setting: `archive_today_tabs_after` (12 h default, 24 h, 7 d, 30 d, never).
- A timer per window walks Today tabs. It closes those whose last activation is older than the threshold, unless a `DiscardBlocker` applies (audio, capture, unsaved form, and so on). This is separate from discarding: discarding unloads, archiving closes.
- The archive is `SessionStore`'s closed-unit stack extended with an `Origin::Archived` and a longer retention, or a dedicated table. Add `about:archive` (copy `history.html`), searchable, with restore into the current space. Also a "View Archive" command.

### Phase 6: Split View

- A `SidebarItem` / live group of kind `Split` holds 2 to 4 tabs. The page area shows a `SplitContainer` (`QSplitter` grid) in place of a single `Tab` in `m_stacked_widget`.
- The focused pane drives `m_toolbar->bind(...)` and the address display. The sidebar row shows the split as one row with segments.
- **Risks**: reparenting `Tab` between the stack and splitters; several visible native page surfaces (`PageHostMac.mm`, `NativeWindowContainer`); find-in-page, DevTools and the accessibility tree each assume one current tab. Spike the native page hosting first.

### Phase 7: Peek and Little Arc

- **Peek**: Shift-click, or a cross-site link from a pinned tab, opens a `Tab` in a floating card over the page (reuse `PageCard`/`Popover` elevation), with Close (Esc) and "Open as tab".
- **Little Arc**: a small `BrowserWindow` mode with no sidebar and a compact header. It is used by `ExternalURLHandler` for links from other apps, with "Move to <Space>".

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
4. Spaces (model, switcher, shortcuts, move tab), then theming.
5. Command Bar (registry, open-tab provider, UI, `Cmd+T`/`Cmd+L` rebinding).
6. Auto-archive and `about:archive`.
7. Split View spike, then implementation.
8. Peek, then Little Arc.
