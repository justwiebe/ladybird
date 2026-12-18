# Arc-style layout for Ladybird: plan

Status: draft, nothing implemented yet. Out of scope by request: Boosts, Easels, Notes.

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

### Phase 2: Favorites, Pinned and Today sections, plus folders

- **Model**: add `LibWebView/SidebarStore.{h,cpp}` (SQLite, like `BookmarkStore`) holding a tree of `SidebarItem { id, space_id (null = Favorite), parent_folder_id, kind (Tab|Folder|Split), title, home_url, icon, order }`. A pinned item exists whether or not a live `Tab` backs it.
- **Behavior**:
  - Closing a pinned item unloads its `Tab` (the same path as discarding) and keeps the row.
  - If you've navigated off a pinned item's site, the row offers "Back to pinned URL".
  - Pinning (drag across the divider or `Cmd+D`) creates an item. Unpinning deletes it and leaves the live tab in Today.
- **UI**: `TabBar` paints one flat list today. Split its vertical layout into three regions: Favorites grid (reuse the pinned tile grid), Pinned tree with collapsible folders, and Today list with a "Clear" button at its header. Expect most of the work in `TabBar.cpp` (`vertical_tab_rect`, `PinnedRegion`, drag/drop). Consider replacing the vertical mode with a dedicated `SidebarView` widget rather than stretching `QTabBar`. `QTabBar` has no tree concept, and folders plus splits will fight it. **Recommended**: keep `TabBar` for the horizontal layout and add a new `UI/Qt/Sidebar/` (`SidebarView`, `SidebarModel`, `SidebarItemDelegate`) for the Arc layout.
- **SessionStore**: tie a live tab to its `SidebarItem` (`sidebar_item_id`) so Launch restore brings pinned items back unloaded.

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
2. `SidebarStore` and `SidebarView` with Favorites, Pinned and Today, no folders.
3. Folders, drag/drop, persisting pinned home URLs.
4. Spaces (model, switcher, shortcuts, move tab), then theming.
5. Command Bar (registry, open-tab provider, UI, `Cmd+T`/`Cmd+L` rebinding).
6. Auto-archive and `about:archive`.
7. Split View spike, then implementation.
8. Peek, then Little Arc.
