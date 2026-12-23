# Elytra layout

The Elytra layout is Ladybird's sidebar-first layout, named after a ladybird's folding wing covers. It is the default for new profiles in this fork; settings files that already hold tab settings keep their layout. Arc's sidebar inspired it. Settings and the window's Tab Layout menu call it "Elytra", and code calls it `SidebarLayout::Elytra`, which settings store as `"elytra"` (settings saved as `"arc"` before the rename are still read as Elytra). [ElytraLayoutPlan.md](ElytraLayoutPlan.md) is the plan for its phases. This document describes what the layout adds to [QuietDesign.md](QuietDesign.md), and follows Quiet's rules unless it says otherwise.

## The sidebar and the page card

Open, it is Quiet's "Everything in the sidebar" layout (always on the left), with the page as an inset card: 8 px of `sidebar` color around the page area on every side, 8 px page corners, and no `divider` line between the sidebar and the page, as the margin parts them. Hiding the sidebar hides all of the chrome: no toolbar row, no rail and, on macOS, no traffic lights. The page fills the window edge to edge, without the card. When the pointer comes within 6 px of the window's left edge, anywhere along it, the whole open sidebar (traffic lights, navigation buttons, address field, pinned tabs, tabs and footer) slides out over the page after the hover-expand delay. It lies over the page without moving it, with a `divider` line along its edge and, on macOS, the Popover shadow. The traffic lights show once it is all the way out. It slides away once the pointer leaves it, unless one of its menus or panels is open or its address field has the focus. ⌘L brings it out at once with the field focused. Show or hide sidebar, and the toggle in its bottom left corner, dock it beside the page or hide it again. Expand on hover is always on in this layout, so Settings doesn't show that switch with it. In full screen, the page fills the window, without the card. On macOS, the page's corners are only rounded while the page layer shows it; where Qt paints the page (while switching tabs, under overlays) and on Linux and Windows for now, they are square inside the margin. With the sidebar hidden, the window has no empty chrome to drag it by, so it moves by the sidebar that slides out.

In Settings → Appearance → Layout, Elytra takes the place of Quiet's third card, "Everything in the sidebar", and its picture draws the page as an inset card. The window's context menu offers it under Tab Layout too. Settings saved with the old Everything in the sidebar layout get Elytra.

### Sections

Below the address field, the sidebar of Elytra has three sections, as in Arc. **Favorites** are the pinned tiles' grid: 4 tiles to a row, the favicon alone in each, always filled, staying in place while they fit in half the sidebar and scrolling with the rest past that. 16 px below them come the **pinned tabs**, as tab rows of their own, and their **folders**: a row of the same height and shape, with the folder glyph where the favicon goes, the name in the title's place and a 12 px chevron at the end, pointing down while the folder is open and toward its contents' side, rotated, while it is closed. A folder's contents are indented 14 px for each level. A folder row fills with `hover` while hovered, and while a dragged tab would land in it. A 24 px row then holds the **divider**: the separator hairline, ending before **Clear**, a text button in `muted` (`text` while hovered) that shows while there are Today tabs. **Today** is the tab list below it, then new tab. Pinned tabs and Today tabs share the tab row's metrics; a pinned tab that has loaded shows its × (closing unloads it), and one that hasn't shows the unloaded ring like any tab waiting to load. A Favorite has no ×. A pinned tab that has gone to another site than the one it was pinned at shows the back glyph, 16 px on a 22 px `hover` square, in its favicon's place while the row is hovered; clicking it goes back. While a tab is dragged, a 2 px accent line marks where it lands: between rows, indented to the level it lands at, or between tiles. The other rows don't move aside for it in this layout, as folders make that motion hard to follow.

### Dragging and closing tabs

A tab dropped above the divider is pinned there, on the Favorites' grid it becomes a Favorite, and below the divider it is unpinned, which forgets its pinned URL. Over a folder's row, the top quarter drops before the folder, the middle at the end of its contents, and the bottom quarter at the start of its contents, or after it while it is closed. A Favorite or pinned tab stays in the sidebar, as every window shows it, unless it is dropped on the page to make a [split](#making-one). A click on a folder's row opens or closes it. The tab's menu also makes it a Favorite (Add to Favorites), moves it to a folder (Move to Folder) and, once it has left its pinned URL, goes back (Back to Pinned URL) or pins it where it is (Make This Page the Pinned URL). A folder's menu renames it, makes a folder in it or deletes it with everything in it; the divider's menu makes a folder and clears Today.

A pinned tab that has loaded shows its × too, and closing it, with the × or ⌘W, unloads it and keeps its row; clicking the row again loads the URL it was pinned at.

### Motion

Opening or closing a folder of its pinned tabs, pinning and unpinning, and Clear lay the
rows out again at once: none of them slide.

Docking and hiding the sidebar swap at once: the page resizes, and the card's margin
comes or goes with the sidebar. The hidden sidebar slides out from beyond the window's left
edge at its full width, so its contents are never laid out again on the way, over the
hover-expand duration with `enter`; nothing under it moves or resizes. It goes away at once.
With reduced motion, it appears at once too.

The full motion catalog (tabs, sidebar, suggestions, swipe navigation, find, bookmarks,
zoom chip, drag and drop) is on the canvas's motion spec board.

---

### Names

| What | Say | Don't say |
| --- | --- | --- |
| The tiles at the top of Elytra | Favorites | Essentials, top sites |
| The rows above the divider | Pinned tabs | Spaces, saved tabs |
| The tabs below the divider | Today | Unpinned, Recent |
| The URL a pinned tab was pinned at | Pinned URL | home URL, start page |

## Sidebar chrome

Arc keeps its sidebar's edges nearly empty, and so does Elytra. The other layouts keep their buttons where they were.

- **Top row**: the sidebar's toggle comes first, right after the traffic lights on macOS (where Arc puts it), and elsewhere at the start of the row, after the window controls when they are on the left. The Ladybird button follows it, then the navigation buttons at the edge toward the page. The toggle hides the sidebar, which then slides out when the pointer reaches the window's edge, with the toggle in it to bring the sidebar back. The "Show sidebar button" setting hides the toggle here too, and the sidebar's minimum width makes room for it while it shows.
- **Footer**: the space switcher, centered with the same inset at both ends. Downloads, extensions and the update button still join it while they have something to show, as in the other layouts.
- **Left out**: the bookmarks button, as Favorites take its place, while bookmarks stay in the app menu and keep their shortcut. The all-tabs button, as the [Command Bar](#command-bar) searches the tabs instead, from the View menu (Search Tabs…) and its shortcut. The feedback button, as Help ▸ Send Feedback has the same pages and lists the crash reports waiting for review. The Show Feedback Button setting still governs the button in the other layouts.
- With the footer this narrow, the sidebar's minimum width rarely comes from it: the switcher asks for two cells, so the footer only widens the sidebar while the download, extension and update buttons crowd it.

## Spaces

A **space** is a named set of pinned tabs, folders and Today tabs. Each window shows one space at a time. The **Favorites** grid is shared: every space shows the same Favorites.

### Model

- A space has a name, an icon (an emoji or a few characters, or else its name's first letter), a color and a place among the others. `WebView::SidebarStore` holds the spaces next to the pinned items (`SidebarSpace`, `add_space`, `move_space`, `remove_space`).
- Every store has at least one space. The first is **Personal**: space 1, no icon (so it shows "P"), and Neutral. The pinned items from before there were spaces already belong to it.
- Per-space profiles are deferred. The table has no profile column yet, since an unused column would only have to be migrated again once the design exists.
- Each window has a current space, and each tab belongs to a space. The store keeps both in tables of its own (`SidebarWindowSpaces`, `SidebarTabSpaces`), keyed by the session store's window and tab ids, so launch restore brings windows back on their spaces and tabs back into theirs. A pinned tab belongs to its item's space. A Favorite belongs to none.
- Schema: the store's own `Sidebar` row in `SchemaVersions` is the Elytra-owned schema version. Version 2 adds spaces, version 3 the `SidebarTabItems` table, which names the item each session tab shows, and version 4 the `SidebarTabSplits` table (see [Split View](#split-view)). The Sessions schema is never bumped for Elytra data.
- Before version 3, the item a tab showed was a column of the session's tabs, `SessionTabs.sidebar_item_id`, which had taken the Sessions schema to version 15. Migrating the store to version 3 moves those items into `SidebarTabItems`, drops the column, and puts the Sessions schema back at upstream's version 14, so that upstream's own version 15 applies when it comes. A Sessions schema at version 15 with that column can only be the fork's, as upstream never adds it. The store's schema migrates before the session store's for this reason (`migrate_elytra_sidebar_schema()` in `UI/Qt/Application.cpp`).

### Switching

- Every tab stays alive when its space isn't shown. The window keeps the other spaces' tabs out of the tab strip (`ElytraSpaces`, `UI/Qt/Elytra/`), so the strip only ever holds the Favorites and the shown space's pinned and Today tabs. ⌘1…9, Ctrl+Tab, Clear and the tab bar's own code all see only the shown space, without knowing about spaces.
- Switching selects the tab that was selected last in the space, or else its first Today tab, or else a new tab. The tab it leaves gives up its place only after another tab is selected, so switching never loads a tab nobody asked for.
- A new tab joins the space the window shows. So does a tab dragged in from another window. A new window starts on the space of the window it was opened from.
- **Switcher**: a row at the foot of the sidebar, centered in the footer. It holds 26 × 26 cells 2 px apart, with each space's icon in the title font at 14 px DemiBold and a New Space (+) cell at the end. The current space sits on a tile in the selected tab's color (`toolbar`, with `active_tab_edge` under increased contrast), shows its icon at full strength, and has a 3 px dot in the space's color below it, so it is marked by shape as well as color. The other icons show at 60 %, and fill with `hover` while hovered. When the row is too narrow for every space, it shows the ones around the current space. It asks for room for only two cells, so it never widens the sidebar much.
- **Shortcuts**: on macOS, Control+1…9, as in Arc, since ⌘1…9 already selects a tab. On Windows and Linux, Ctrl+1…9 (and Alt+1…9 on Linux) selects a tab, so Ctrl+Shift+1…9 selects a space. The switcher's tooltips show the shortcut.
- **Swipe**: a two-finger swipe across the sidebar, more sideways than along it, goes to the next or previous space after 60 px of travel, once per swipe. Momentum doesn't carry it further. A swipe along the sidebar still scrolls the tabs.
- **Transition**: the tab list slides sideways over 220 ms (OutCubic), out toward the side the new space comes from. With reduced motion, the switch is instant.

### Moving tabs between spaces

- A tab's menu has **Move to Space ▸**, listing the spaces (the tab's own disabled) and New Space…. A Favorite doesn't have it, as it belongs to every space.
- Dragging a tab onto a space's icon in the switcher moves it there, and the icon shows an accent outline while the tab is over it. Only a tab of the same window, not a Favorite and not already in that space, can be dropped there. Any other tab ends its drag as it would anywhere else.
- A Today tab moves alone, or with the other panes of its split. A pinned tab moves with its item, so it leaves its old space in every window. The window doesn't follow the tab. If the tab was the current one, another tab of the space takes its place first.

### Managing spaces

- The switcher's context menu has New Space…, then, on a space, Edit Space… (name, icon and color in one dialog), Color ▸, Move Left, Move Right and Delete Space…. The + cell creates a space and switches to it.
- about:settings has a **Spaces** card in Appearance, shown while the Elytra layout is chosen. Each row has the icon, the name, the color, up and down buttons, and Delete…. The card fetches the list again whenever the page comes back into view, as spaces also change from the sidebar.
- **Deleting a space** asks for confirmation, with the number of pinned items and open tabs it takes along. It deletes the space's pinned items and folders, and closes its tabs in every window, through the normal close path, so they can be reopened from History. Windows that show the space go to its neighbor. The last space can't be deleted. Closing the tabs rather than moving them follows Arc, where a space is a context you're done with. Moving would pour one space's tabs into another without asking.

### Theming

A window tints its chrome with the color of the space it shows. This bends Quiet's color rule ("color only where it means something"), so here is the argument for why it's allowed:

- A space's color *is* meaning: it tells you which context you're in, the way the private window's violet does. It is identity, not decoration.
- The colors come from the color themes' curated base colors (Harbor, Glacier, Lagoon, Moss, Saffron, Copper, Cherry, Blossom, Lavender). Neutral leaves the chrome to the application's color theme.
- The tint only takes the hue. Each surface keeps its lightness, and the tint is weaker than a color theme's: saturation 0.18 on light surfaces and 0.11 on dark ones, where a saturated violet would look like a private window. Only `strip`, `sidebar`, `separator` and `divider` are tinted. The selected tab and the address field keep their neutral `toolbar` and field colors, so they still stand out, and text and icons stay neutral, so contrast stays where Quiet's contrast rules put it.
- It is never the accent. The accent still marks only focus, selection and progress.
- With increased contrast, the chrome stays neutral, as it does for color themes. The switcher still shows the space by its tile, dot and icon.
- Private windows and popups have no spaces, so they are never tinted.

### Known limits

- The tabs of spaces that aren't shown are left out of the window's reports to the Hub, so extensions don't see them, and the Hub never discards them.
- Closing a window doesn't ask the pages of the spaces that aren't shown about unsaved changes (beforeunload). Their tabs are kept for reopening along with the window.
- Once per run, after launch restore, the store forgets the session's windows and tabs it no longer sees. Windows and tabs closed in an earlier run, reopened from Recently Closed or a startup recovery card, join the current space.

## Command Bar

The Command Bar is the one field of the layout where you type: it opens pages, finds tabs and runs commands. Arc's Command Bar inspired it.

### Opening it

- **⌘T** (Ctrl+T), and the sidebar's New Tab row, open it empty. Return opens what it found in a new tab, or switches to the tab that already shows it.
- **⌥⌘N** (Ctrl+Alt+N) is File ▸ New Tab, for a blank tab, as ⌘T no longer gives one. No other shortcut of the browser's uses it. File ▸ Command Bar… sits below New Tab.
- **⌘L** (Ctrl+L, Alt+D), File ▸ Open Location…, and a click on the sidebar's address field open it on the current tab's address, all selected. Return then loads in that tab rather than a new one. The address field stays a display of the domain. Where the other layouts give the field the keyboard (a new blank tab, launch, F6), the bar opens on the tab's address too: empty for a blank tab, where Return loads in that tab. If the window isn't active yet, as at launch, the bar opens once it is, within three seconds. Closing the bar gives the focus back to where it was, and doesn't open it again. Moving through the window with Tab still stops at the field, which edits in place then, as a popover that opened for passing it would get in the way.
- **View ▸ Search Tabs…** (⇧⌘A) opens it on the window's tabs, with those closed recently below them, so there is one search surface. The other layouts keep the all-tabs list.
- Esc, a click outside it, or running a row closes it.

### Surface

- A popover card (`pop`, `edge` ring, 12 px radius, Popover elevation) centered over the page, its top a sixth of the way down the page and at least 32 px from its top. It is 640 px wide, the width of a Ladybird page's content column, and narrower in a narrow window, with 24 px of room on each side and at least 320 px. It opens and closes as popovers do, growing out of its top center.
- The card is the field: 44 px tall, 16 px text, with no fill or ring of its own. The card shows nothing else while there are no rows, so it is never an empty list.
- Below the field, a `sep-soft` divider inset 8 px, then the rows with 6 px of padding above and below. Rows are those of the address field's suggestions: 34 px, with a 6 px radius, 9 of them before the list scrolls, which only the tabs-only list is long enough to do. A section's title is a 28 px line in 12 px `muted` above its first row ("Recently Closed").
- A row has a 16 px icon, the title in 13 px `text`, the address after it in 12 px `muted`, elided in the middle, and a hint at its end in 12 px:
  - The icon says what the row is: the favicon of a tab or page, a globe or a star for a page or a bookmark without one, a magnifier for a search, and a `›` prompt in `muted` for a command, the prompt that asks for commands.
  - A text elides only when it is wider than the room it can have: a third of the row for the hint, and two thirds of the rest for a title with an address after it.
  - The hint is "Switch to Tab" for a tab, with its space when the window has more than one ("Switch to Tab · Work"), "Favorite" or "Pinned" for one that hasn't loaded, "Bookmark" for a bookmark, "Reopen" for a closed tab, and, in `shortcut`, a command's shortcut and what its setting is set to ("On", "Off", or "Current" for the choice in use). Pages and searches have none, as the address field's suggestions don't.
- The selected row has the `press` fill. The colors are the panel tokens, so the bar follows the light and dark appearances and increased contrast as the other popovers do. Space tints never reach it.

### Rows

- **Order**: the window's tabs first, from every space; then history, bookmarks, and Favorites and pinned items that haven't loaded; then the web (the search, and the search engine's suggestions). Within each group, rows rank by how well they match: the whole title or address, its start, the start of each of its words, then anywhere in it.
- **One tab per page**: a page that a tab already shows becomes that tab's row, so Return goes to the tab rather than opening the page again. Addresses are compared without their scheme, "www.", fragment and trailing slash.
- **Commands** rank with the tabs. A command that the text names (one of its words, one of its keywords, or three letters or more that start its title) comes just before a tab that matches as well, and any other just after. One that only matches inside a word comes after the places. **>** lists the commands alone, every one in order of its title until more is typed.
- **Before anything is typed**, the bar suggests up to 4 of the window's other open tabs, the one used last first, then up to 4 sites from the browsing history, by how often and how recently they were visited, with one page for each. Blank tabs, and pinned items that haven't loaded, aren't suggested, nor is a page that a tab shows. Which tabs were used last is kept in memory only. A bar that edits an address suggests them only while its field is empty, and selects none, so Return doesn't leave the tab. A private window suggests only its own tabs.
- **Recently closed**: the tabs-only mode ends with the last 10 closed tabs and windows, from the session store, as in the all-tabs list. Return reopens one. A private window lists only what was closed in private windows.
- At most 8 rows, and every tab in the tabs-only mode.
- The top row is selected, so Return runs it. The search engine's suggestions arrive after the tabs and commands, and a row the user moved to stays selected as they do. With no row, Return loads the text as typed.

### Keyboard and pointer

- ↑ and ↓ move the selection, Return runs the selected row, and Tab completes the field to it: a page's address, a tab's title, or a command after ">". Esc closes the bar.
- The pointer selects the row it is over, and a click runs it.
- The card and the field are named "Command Bar" for assistive technology, and the list "Results". The field's description is the selected row, with its hint.

### Commands

- The bar fills its commands as it opens: each of the application's actions that the window has, under the name its menu gives it and with its shortcut (New Tab, Reload, Find in Page…, Zoom In, Settings, …), the Inspect menu's, View History and Clear Browsing Data…. A command that is disabled at the time doesn't show.
- The layout's own: **Copy URL**, **Pin Tab** (or Unpin Tab), **Add to Favorites** (or Remove from Favorites), **Move Tab to Space…**, **Switch to Space…**, **New Space…**, **Clear Today**, **Toggle Sidebar** and **Close Tab**. The last three, and Pin Tab, are the actions of the same name, with their shortcuts.
- Move Tab to Space… and Switch to Space… ask which space in the bar itself: running one puts "> Switch to Space: " in the field, which lists a command for each other space. Typing a space's name finds those commands at once. Split with… asks for a tab in the same way.

### Settings

- **Appearance**: **Switch to Dark Mode** (or Light), which goes by how the windows look now, and **Appearance: Dark**, **Appearance: Light** and **Appearance: System**. "dark", "light", "theme", "appearance" and "mode" find them first. In a dark window, "dark" finds Appearance: Dark, marked "Current", and not the switch to light, so that Return never does the opposite of what was typed.
- They set the interface theme, and websites end up matching it. Websites follow the interface theme while their own color scheme is on System. If it was set to something other than the chosen theme, it goes back to System (`appearance_with_interface_theme()`), as a dark window with light pages isn't what "dark mode" asks for. Giving websites a color scheme of their own stays in the View menu and the settings page.
- **Switches**, each with its state: Force Dark Mode on This Site, Force Dark Mode on All Sites, Block Ads and Trackers, Block Ads and Trackers on This Site, Always Show Scrollbars, Show Home Button and Show Bookmarks Bar. In a private window, forcing dark on a site lasts for the private session, and blocking on a site isn't offered, as the settings would keep the site.
- **Sections**: Settings: Appearance, Search, Startup and Browsing, Memory, Privacy and Security, Permissions, Content Blocking, Feedback and Advanced each open that section of about:settings, in the tab that already shows the settings if there is one. Settings that are risky to flip by accident, such as DNS, clearing data and crash reports, are only reached this way.
- A change goes the way of every settings change of the UI: `WebView::Settings` tells every window, and sends the change to the Hub, which owns the settings, saves them and tells the pages.

### Known limits

- With Tab, the address field still takes the keyboard and edits in place.
- Extensions are told that ⌘T is the browser's, but not ⌥⌘N.

## Peek

A Peek shows a link's page in a card over the current page, which is dimmed, to look at and dismiss without making a tab.

### Opening it

- **Shift-click** on a link, or Shift+Return on a focused one. Without the layout, Shift-click follows the link in place, as it does upstream. A link to a new tab opens in the Peek too, and so does a page that a script opens for a Shift-click, unless it asks for a popup window. The other modified clicks and the middle click are unchanged.
- **From a Pinned tab or a Favorite**, a link of its page to a different site than the item's home URL. Sites differ when their registrable domains do; hosts without one, such as IP addresses, are compared as they are. Only links the user follows count: not redirects, forms, navigations by scripts, back and forward, the address field, or links in frames. A cross-site link to a new tab still opens a tab.
- A pinned tab that has left its home site follows links in place, until it is back on it.
- Links to parts of the same page, and links that the page's scripts handle themselves, never open a Peek.

### The card

- The page behind is covered by black at 35%, with the page card's corners. The card is centered over it with a radius of 12px, the popovers' shadow, 24 to 96px of room at the sides and 16 to 40px above and below, and is 1280px wide at most. It follows the page as the window or the sidebar resizes.
- Its header (36px) has Close at the left, the page's host and title in the middle, and Open as Tab at the right. The host always shows, as the page chooses its title.

### Closing and keeping it

- **Esc** goes to the page first (which may use it, or leave fullscreen or pointer lock), then stops loading or closes the find bar, and closes the Peek only once none of them took it. Clicking the dimmed page, Ctrl/Cmd+W and the Command Bar's "Close Peek" close it too. All of these let the page ask to stay (`beforeunload`).
- **Ctrl/Cmd+Return**, when the page leaves it alone, the header's button and "Open Peek as Tab" move the live page, without loading it again, to a tab right after the one it was opened from, or first among Today's tabs if that one is pinned, and select it.

### What it belongs to

- A Peek belongs to the tab it was opened from, its owner, which has one at most: a new one takes its place. Switching to another tab or space hides it, and coming back shows it. It closes when its owner closes, unloads or moves to another window, when the window closes, and when the window leaves the Elytra layout.
- It is in no list of tabs, and in neither the session nor the closed tabs, until it becomes a tab. Its pages are in the history as usual. In a private window it is private.
- While it shows, it is the window's **front tab**: the toolbar, the address field, back, forward, reload, find, zoom, bookmarking and the Command Bar's page commands act on it. The Command Bar opens above it and closes before it.
- The page behind ignores the pointer while the Peek shows, so its links don't highlight.
- In a Peek, Shift-click follows the link in place, and links to new tabs open tabs, so Peeks never stack.

### Known limits

- Extensions don't see Peeks as tabs, and their shortcuts act on the owner.
- A page can't go fullscreen in a Peek. Open it as a tab first.
- Popup windows have no Peek.

## Mini window

A mini window shows one page, such as a link from another app, in a small window without a sidebar, to read and close, or to move into a space.

### Opening it

- **A link from another app** opens in a mini window of its own, in front, on macOS (the open-URL event) and where another app starts the browser again with a URL (Linux and Windows). So a URL on the command line of a second launch counts as one, as nothing tells them apart. On macOS, a link that starts the browser opens in one too, in front of the restored windows, if any. This goes for a single http, https or file URL. Several at once, `--new-window`, and a URL on the command line that starts the browser open as they do upstream. It is never private.
- **Open links from other apps in a mini window**, in the Mini window section of the settings page's Appearance panel, turns this off. It is on by default. The Command Bar has the same switch. The other layouts never do this.
- **⌥⇧⌘N** (Ctrl+Alt+Shift+N), File ▸ New Mini Window and the Command Bar open an empty one, with the Command Bar open on its address. ⌥⌘N is New Tab's in this layout already (see [Command Bar](#command-bar)). It is private if the active window is.
- It opens centered on the screen with the pointer, at the size the last one had when it closed: 960×720 px at first, and 440×320 px at least. Another one in the same place is offset by 26 px. The size of a private, maximized or full-screen one isn't kept.

### The window

- The header is the toolbar, in one row: the window controls, Back, Forward, Reload, the address field, the buttons of extensions and downloads, and **Open in <Space>** in the primary color. So site information, permission prompts, downloads and extensions' popups work as in any window. There is no tab strip and no bookmarks bar.
- The button names the space that the last used window with tabs shows, elided at 140 px. Beside it, a menu has the other spaces, if there are any. In a private mini window, and once another layout is chosen, it is **Open as Tab**.
- **Ctrl/Cmd+Return**, as in a Peek, does what the button does. The Command Bar has a command for each space.
- **Esc**, once the page, the find bar and a load have left it alone, and Ctrl/Cmd+W close the window. Both let the page ask to stay.
- **Ctrl/Cmd+L** opens the Command Bar over the mini window, on its address. **Ctrl/Cmd+T** and Search Tabs… bring the last used window with tabs to the front, and open the Command Bar there.

### Moving into a space

- The live page moves, without loading again, to the end of the space's Today tabs in the last used window with tabs of the same privacy. That window switches to the space, selects the tab and comes to the front, and the mini window closes. If there is no such window, one opens on the space, without a blank tab.

### What it is not

- It never has a second tab. Links to new tabs, New Tab, and everything else that opens a tab from it go to the last used window with tabs, or to a new one. That window comes to the front, unless the tab opens in the background. Popups open as popups.
- It has no Favorites, pinned items, Peek or Split View, and no tab can be moved or dropped into it.
- It is not in the session: it isn't restored at the next launch, and isn't among the recently closed tabs and windows. Its size doesn't change that of other windows. Its visits are in the history, unless it is private.
- To extensions it is a window of the type "popup".

### How it works

- It is a `BrowserWindow` of the kind `IsPopupWindow::Mini`, which has an `ElytraMiniWindow`. As the kind isn't `No`, everything that is only for windows with tabs leaves it out by itself.

### Known limits

- On Linux and Windows, a link that starts the browser opens in a window with tabs.
- A closed mini window can't be reopened, other than from the history.
- An extension that asks to move a tab into a mini window is told that it did, though the tab stays.
- Without a menu bar, on Linux and Windows, it has no Ladybird menu. Shortcuts and the Command Bar still reach its commands.

## Split View

A split shows two to four tabs of a window together, and is one row of the sidebar.

### Making one

- The Command Bar's **Split with…** asks for one of the space's open tabs, as Switch to Space… asks for a space. **Split with New Tab…** (Ctrl/Cmd+Shift+\) opens the bar to choose what goes in the new pane: an open tab, or an address or search, which opens a tab. Dismissing the bar changes nothing.
- A tab's menu has **Open in Split View**, which shows it beside the current tab. The current tab's own menu has **Add Split Pane…** instead, which asks as Split with New Tab… does.
- A link's menu has **Open Link in Split View**. The link opens as one in a new tab does, with the page as its source, and `ElytraSplits` takes its navigation when it arrives from the Hub.
- A tab dragged from the sidebar onto the left or right half of the page lands as the first or last pane. The half it lands on is marked. As a press selects a tab, the page comes back to the tab that was selected before the drag. Dropped outside the window, it gets one of its own. The hidden sidebar stays out until the drop, and takes the drops on itself.
- A tab dropped on the middle half of another tab's row splits with it, as the pane after it. The row fills with the accent color, with an accent outline, while the tab is over it. Nearer the row's top or bottom, the tab lands between the rows. A Favorite's tile takes it in the middle half of both its width and its height, and nearer its edges the tab lands beside the tile. On a split's row, it becomes the pane after the segment it is dropped on, up to four panes.
- A new pane goes after the current one, gets the average size, and takes the focus. A tab that is in another split leaves that one.
- Favorites and pinned tabs can be panes like any tab, in all of these ways. One that hasn't loaded does so. See [Pinned panes](#pinned-panes).

### The panes

- Each pane is a page card, 8px from the next, with 8px corners on macOS. With the sidebar hidden, the panes keep that margin around them.
- The gap between two panes resizes them. A pane is at least 240px wide, or 160px high in a stack, unless the window has no room for that. A double click makes all panes equally large. **Stack Panes** and **Place Panes Side by Side** change the direction.
- The pane with the focus has a 2px outline in the accent color. It is the window's current tab, so everything that acts on the current tab acts on it. A click in another pane focuses that one and reaches its page. Ctrl/Cmd+Alt+\ goes to the next pane, with Shift to the previous one. The shortcuts for the next and previous tab go through the panes too.
- Every pane that shows is visible to its page, and is never discarded, nor unloaded by the user. Extensions see one active tab, the pane with the focus.
- A page that goes full screen fills the window alone, and comes back to its split. A Peek covers only the pane it was opened from. It hides while another pane has the focus.

### In the sidebar

- The split's row has a segment for each pane, with its favicon and title. A click on a segment selects the split with that pane focused, and the focused segment looks like a selected tab. A segment shows its close button only while hovered.
- Selecting another tab hides the split, and selecting any of its panes brings it back whole. Panes that wait to load do so when their split is selected.
- Dragging a segment along the sidebar moves the whole row. Dragging it out of the sidebar takes that pane to a window of its own. New tabs and dropped tabs never land between panes.

### Pinned panes

- A Favorite or pinned tab that is a pane keeps its tile or row, with its folder and space. Its favicon has a mark there, two panes in outline, on its bottom left corner. The split's row is among Today's tabs as ever, with a segment for the pinned tab too. A click on either focuses the pane.
- The split's row is where its Today tabs are. A split of only pinned tabs has its row at the top of Today.
- The split never changes the item. Closing the pane, with the × of its segment or its row or with ⌘W, unloads it, as closing a pinned tab does, and the split goes on without it. Separating the split leaves the tab loaded, in its row.
- Dragging its segment along Today moves the split's row, and never unpins it. Dragging its tile or row moves the item, as without a split. Pinning or unpinning a pane keeps it in its split.
- **Clear** closes the split's Today tabs, and separates the splits of only pinned tabs, whose tabs stay loaded.
- A split belongs to one space. As a pane moves to another space, the split's Today tabs follow it, and its pinned tabs stay in their space and leave the split. A Favorite is in the split only while its space shows. In the other spaces the Favorite shows alone, and making a split with it there takes it out of the first one.
- A split belongs to one window. The item's tab in another window is a tab of its own, which can be in a split there. Unpinned in one window, the item goes from both, and tabs that have loaded stay in their splits, among Today's tabs.

### Leaving one

- **Separate Split**, in the Command Bar and the tabs' menus, makes every pane a tab of its own. Closing a pane leaves the others and gives the next one the focus. With one pane left, it is a tab again.
- Moving a pane to another space moves the split. Leaving the Elytra layout separates every split, for good.

### Restoring

The store's `SidebarTabSplits` table (schema version 4) has the split, place and share of the size of each session tab that is a pane, and whether the panes are stacked. A restored window puts its splits back together from it. Private windows have splits too, but store nothing. A closed tab that is reopened doesn't return to its split.

Pinned panes needed nothing more: every tab of a window has a session tab, even one that shows an item that hasn't loaded, and `SidebarTabItems` names its item. If the last session's Today tabs aren't restored, a split that had one pinned pane is gone, and one with more goes on with those.

### How it works

- Panes are ordinary tabs, and stay in the window's stack of pages. While a split shows, `ElytraSplits` turns the stack's layout off and places the panes itself. `Tab::set_stays_shown()` keeps the stack from hiding them, so no page is told that it is hidden as the focus moves.
- The panes that aren't pinned are next to each other in the strip. The pinned ones stay among the pinned tabs, which upstream keeps first in the strip, in the order of the sidebar's items. So the strip and the store know nothing of the split, and no item can be lost to one. Only the sidebar shows the panes in the split's order: `ElytraSidebarSections` paints a pinned tab's segment itself, and finds it for the pointer, as the tab bar has one place for each tab. Moving the item's row into the split's row instead would have left the other windows' sidebars without it, or in disagreement, and has no answer for a Favorite's tile, or for two pinned panes with places of their own.
- Each pane has a page host of its own, as a Peek does. The window's page host shows nothing meanwhile and hides its layer, as the gaps and the outline are painted by Qt, under it.

### Known limits

- Whole splits can't be pinned, as they can in Arc.
- The segment of a pinned tab has no buttons for its sound, microphone and camera. They show in its tile or row, or nowhere while its folder is closed. In a private window the segment has no close button, as its pinned tabs have none.
- Only macOS rounds the panes' corners.
- Popup windows have no splits.

## Code layout

- `Libraries/LibWebView/SidebarStore.{h,cpp}`: the Favorites, pinned items, spaces, and which space and item each session window and tab shows.
- `Libraries/LibWebView/ElytraPeek.{h,cpp}`: which links open in a Peek (`ElytraPeekPolicy`, one for each view in the Hub), and taking the navigation of such a link from its page (`open_navigation_in_elytra_peek()`).
- `Libraries/LibWebView/ElytraCommandBar.{h,cpp}`: the Command Bar's commands (`ElytraCommandRegistry`) and how its rows are ranked and merged (`rank_elytra_command_bar_results()`), or suggested before anything is typed (`suggest_elytra_command_bar_results()`).
- `Libraries/LibWebView/ElytraSettings.{h,cpp}`: the `SidebarLayout` setting, its JSON key, the sidebar settings that the Elytra layout implies, and the mini window's settings.
- `Libraries/LibWebView/WebUI/ElytraSpacesSettings.{h,cpp}`: the settings page's Spaces interfaces.
- `Libraries/LibWebView/Elytra.cmake` lists those sources, apart from upstream's list.
- `Base/res/ladybird/about-pages/settings/spaces.js`: the Spaces card, which builds itself into the Appearance panel. `settings/mini-window.js` does the same for the Mini window card. `settings/section-links.js` goes to a section by its fragment while the page is already open.
- `UI/Qt/Elytra/`, listed in `Sources.cmake`:
  - `ElytraSidebar`, owned by `BrowserWindow`: keeps the window's tabs in step with the sidebar store. Pinning, unpinning and unloading items, Favorites, folders and their menus, Clear, the back arrow to the pinned URL, the tab menu's entries, launch restore of the tabs' items, the Pin Tab action (Ctrl/Cmd+D) and the bookmark shortcut's hand-over. It also opens the sidebar store beside the session.
  - `ElytraSidebarSections`, owned by `TabBar`: lays out and paints the sidebar's Favorites grid, pinned rows, folder rows, divider and Today tabs, and takes their presses, hovers, drops and tooltips. `SidebarDropTarget` is where a dragged tab lands.
  - `ElytraSidebarChrome`, owned by `TabWidget`: the page card, the hidden sidebar and its slide-out from the window's edge (with its shadow and the traffic lights), the toggle at the start of the top row, and the footer that holds only the space switcher.
  - `ElytraTabBarMetrics.h`: the tab bar's metrics that the two above draw with, which `TabBar.cpp` fills in (`elytra_tab_bar_metrics()`), so they follow upstream's changes to them.
  - `ElytraPeek` (the window's Peeks: each is a `Tab` outside the tab strip, in a card that is a native child widget above the page on macOS, with a page host of its own).
  - `ElytraMiniWindow`, owned by the `BrowserWindow` that is a mini window: its button and menu, its keys, moving its page into a space, its size and place, links from other apps, and which window with tabs was used last.
  - `ElytraSplits`, owned by `BrowserWindow`: the window's splits, their panes' places, page hosts and focus, the dividers, the drop on the page's edges, and keeping them in the sidebar store. `ElytraSidebarSections` lays out and paints their rows.
  - `ElytraCommandBar` (the Command Bar, which the window doesn't know of: it is one of the window's children, made the first time it opens), `ElytraCommands` (the commands it fills its registry with) and `ElytraSettingsCommands` (those for the settings).
  - `ElytraSpaces` (a window's spaces: the hidden tabs, switching, moving and deleting, the swipe, the shortcuts and the menus), `ElytraSpaceSwitcher` (the row) and `ElytraTheme` (the tint).
- Tests: `Tests/LibWebView/TestSidebarStore.cpp`, `Tests/LibWebView/TestElytraTabSettings.cpp`, `Tests/LibWebView/TestElytraCommandBar.cpp`, `Tests/UI/Qt/TestElytraSessionSchema.cpp` (in `TestUIQt`) and `Tests/UI/Qt/TestElytraUI.cpp` (its own browser test, like `TestBrowserUI`), listed in each directory's `ElytraTests.cmake`.
- Upstream files only get thin hooks, each marked `// Elytra:` (`<!-- Elytra: -->` in HTML, `/* Elytra: */` in CSS, `# Elytra:` in CMake). See the [plan's Upstream compatibility section](ElytraLayoutPlan.md#6-upstream-compatibility).

## Hook points

`git grep -n "Elytra:"` lists every hook. By file:

- `UI/Qt/TabBar.h`, `TabBar.cpp`:
  - `TabBar` owns `ElytraSidebarSections` (a member, its accessor and a friend declaration) and calls into it where the sections take the place of its own vertical layout: the cache's invalidation (`tabInserted()`, `tabRemoved()`, `tabLayoutChange()`, `refresh_tab_layout()`, `did_replace_tab()`), `pinned_region()`, `vertical_tab_rect()`, `tab_index_at()`, `vertical_size_hint()`, `max_scroll_offset()`, `ensure_tab_visible()`, `update_tab_button_geometry()`, `tooltip_at()`, `paintEvent()`, `contextMenuEvent()`, the mouse events, the drop preview, `update_strip_drag()` and `end_strip_drag()`. `TabBar::dragged_tab()` is the tab being dragged, which a space can take.
  - `TabWidget` owns `ElytraSidebarChrome` (a member, its accessor and a friend declaration) and calls into it from `set_tab_bar_visible()`, `set_vertical_tabs_expanded()`, `rebuild_layout()`, `eventFilter()`, `can_expand_vertical_tabs_on_hover()`, `cursor_is_over_vertical_tabs()`, `vertical_tabs_layout_width()`, `minimum_vertical_tabs_expanded_width()`, `sidebar_toggle_stays_in_corner()`, `place_all_tabs_and_sidebar_toggle()`, `float_sidebar_buttons_while_toggling()`, `rebuild_layout_for_vertical_tabs()`, `paint_vertical_tabs_column()`, `add_page_to_page_column()`, `current_vertical_tabs_width()`, `update_vertical_tabs_resize_handle()`, `update_vertical_tabs_content_separator()`, `vertical_tabs_chrome_rect()`, `update_tab_layout()`, `update_vertical_tabs_overlay_geometry()`, `update_vertical_tabs_content_overlay()` and `update_vertical_tabs_hover_expanded()`.
  - For Split View: a friend declaration in `TabWidget`, the splits' rows in `paintEvent()`, the segments' close buttons in `update_tab_button_geometry()`, the drag over the page in `update_strip_drag()` and `end_strip_drag()`, the card of a pinned tab that is dragged by its segment in `tab_drag_card_rect()`, and `size_page_like()` leaving panes alone.
  - For the mini window: `should_show_window_controls_in_tab_toolbar()`, `update_bookmarks_bar_visibility()` and `update_tab_chrome_visibility()`.
  - `elytra_tab_bar_metrics()` at the end of `TabBar.cpp`.
- `UI/Qt/BrowserWindow.h`, `BrowserWindow.cpp`: the members and accessors of `ElytraSidebar` and `ElytraSpaces`, a friend declaration, their construction, the Tab Layout menu's Elytra choice, `update_tabs_display()` (the layout before whether the sidebar is open, and the sync), `restore_tabs()` and `create_restored_tab()` (the tabs' items), `close_tab()` (unloading a pinned item, and the other spaces' tabs keeping the window open), `move_tab_to_window()`, `pin_tab()`, `unpin_tab()`, `pinned_state_changed()` (the Pin Tab action's text), `sync_session_tab_order()` (the other spaces' tabs), and the close buttons of pinned items in `initialize_tab_buttons()` and `update_tab_close_button()`. For Peek: the member and accessor of `ElytraPeek`, `front_tab()`, Peeks in `for_each_tab()`, Peeks closing with the layout in `update_tabs_display()`, a tab's view coming and going in `initialize_tab_view()` and `uninitialize_tab()`, and pointer lock, `move_focus_between_chrome_and_page()` and `show_find_in_page()` acting on the front tab. For Split View: the member, accessor and friend declaration of `ElytraSplits`, its construction, `update_tabs_display()`, `set_current_tab()` (the pane that loses the focus stays visible, and has a page host of its own), a tab leaving in `close_tab()` and `uninitialize_tab()`, `discard_tab()`, `constrain_insertion_index()` and `pinned_state_changed()`. For the mini window: `IsPopupWindow::Mini`, the member, accessors and friend declaration of `ElytraMiniWindow`, its construction, staying out of the session, `update_tabs_display()` and `toggle_sidebar()` returning early, the three functions that create tabs sending them elsewhere, `move_tab_to_window()` refusing it as a target, the report to the Hub, and its size in `closeEvent()`.
- `UI/Qt/Tab.h`, `Tab.cpp`: the item a tab shows (`sidebar_item_id()`), the tab menu's entries (`ElytraSidebar::add_to_tab_context_menu()`), revealing the hidden sidebar for the address field in `focus_location_editor()`, that function opening the Command Bar instead, and a click on the address field opening the Command Bar, in `eventFilter()`. A Peek closing in `request_close()` and the view's `on_close`. A pane staying shown (`set_stays_shown()` and `setVisible()`), and neither asking for attention nor being unloaded (`may_be_discarded()`) while it does.
- `UI/Qt/Application.h`, `Application.cpp`: the sidebar store (a member, `sidebar_store()` and `sidebar_items_changed()`, which `ElytraSidebar.cpp` defines), opened in `create_session_store()` before the session store migrates, the members of the Pin Tab and Command Bar actions, and a friend declaration for `open_elytra_settings_section()`. `active_tab()` is the front tab, and `window_of_view()` finds Peeks. `open_navigation_in_new_tab()` lets `ElytraSplits` take the link of Open Link in Split View. For the mini window: the member of its action, `count_of_links_that_started_the_browser()`, `set_active_window()` keeping track of the last used window, and `non_private_window_if_any()`, `configuration_for_new_window()` and `reopen_recently_closed_tab()` passing over mini windows.
- `UI/Qt/main.cpp`: links from other apps, in `on_open_file` and `on_new_tab`, and the link that starts the browser.
- `UI/Qt/ContextMenus.cpp`: Open Link in Split View.
- `UI/Qt/ApplicationActions.cpp`: the Pin Tab action in the View menu and the window's actions, its creation and update, and Ctrl/Cmd+W unloading a pinned item. The Command Bar action in the File menu and the window's actions, its creation, and its shortcut and New Tab's, set once the shortcuts are and in `update_vertical_tabs_action()`. Open Location… and Search Tabs… opening the Command Bar. The New Mini Window action in the File menu and the window's actions, and its creation.
- `UI/Qt/Bookmarks.cpp`: Toggle Bookmark giving up Ctrl/Cmd+D in the Elytra layout.
- `UI/Qt/WindowToolbar.{h,cpp}`: `set_feedback_button_allowed()` and `location_edit_has_focus()`.
- `UI/Qt/PageHost.h`, `PageHostMac.mm`: the page layer's rounded corners (`set_corner_radius()`), and hiding it (`set_page_layer_hidden()`).
- `UI/Qt/MacWindow.{h,mm}`: `set_appkit_window_controls_hidden()`.
- `UI/Qt/WebContentView.h`: `leave_page_host_of_its_own()`, for a Peek that becomes a tab.
- `UI/Qt/RemoteView.{h,cpp}`, `HubConnection.{h,cpp}`: `set_elytra_peek_policy()`, sent again when the Hub's view is opened again, and the two callbacks that open a Peek.
- `Services/Hub/`: the messages for these in `HubServer.ipc`, `HubClient.ipc` and `Rust/src/commands.rs`, and `View.cpp`, which sends a link's page to the UI to open in a Peek. The commands are fork-owned names, so upstream's stay as they are.
- `Libraries/LibWebView/ViewImplementation.{h,cpp}`: the view's `ElytraPeekPolicy` and `on_open_in_elytra_peek`, and telling the policy of each press in `enqueue_input_event()`. `WebContentPage.cpp`: `did_request_navigation_start()` lets `open_navigation_in_elytra_peek()` take a link's navigation before it starts. LibWeb and WebContent have no hooks.
- `UI/Qt/Theme.cpp`: the space tint in `chrome_palette()` and `chrome()`.
- `Libraries/LibWebView/Settings.{h,cpp}`: the `sidebar_layout` and `elytra_mini_window` fields of `TabSettings` and calls into `ElytraSettings` where the tab settings are reset, parsed, serialized and set. `Forward.h` declares `SidebarStore`. `Application.cpp` starts tests in upstream's default tab layout. `WebUI/SettingsUI.cpp` registers the Spaces interfaces.
- `Base/res/ladybird/about-pages/`: the Elytra choice in `settings.html`, `welcome.html`, `settings/tabs.js` and `welcome.js`, the `mini-window.js`, `section-links.js` and `spaces.js` scripts in `settings.html`, and the choice's preview in `ladybird.css`.
- CMake: one include each in `UI/Qt/CMakeLists.txt`, `Libraries/LibWebView/CMakeLists.txt`, `Tests/UI/Qt/CMakeLists.txt` and `Tests/LibWebView/CMakeLists.txt`, and `mini-window.js`, `section-links.js` and `spaces.js` in `UI/cmake/ResourceFiles.cmake`.
