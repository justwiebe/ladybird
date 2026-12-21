# Elytra layout

The Elytra layout is Ladybird's sidebar-first layout, named after a ladybird's folding wing covers. It is the default for new profiles in this fork; settings files that already hold tab settings keep their layout. Arc's sidebar inspired it. Settings and the window's Tab Layout menu call it "Elytra", and code calls it `SidebarLayout::Elytra`, which settings store as `"elytra"` (settings saved as `"arc"` before the rename are still read as Elytra). [ElytraLayoutPlan.md](ElytraLayoutPlan.md) is the plan for its phases. [QuietDesign.md](QuietDesign.md) describes its sidebar, page card and sections. This document holds what the layout adds from phase 3 on, and follows Quiet's rules unless it says otherwise.

## Sidebar chrome

Arc keeps its sidebar's edges nearly empty, and so does Elytra. The other layouts keep their buttons where they were.

- **Top row**: the sidebar's toggle comes first, right after the traffic lights on macOS (where Arc puts it), and elsewhere at the start of the row, after the window controls when they are on the left. The Ladybird button follows it, then the navigation buttons at the edge toward the page. The toggle hides the sidebar, which then slides out when the pointer reaches the window's edge, with the toggle in it to bring the sidebar back. The "Show sidebar button" setting hides the toggle here too, and the sidebar's minimum width makes room for it while it shows.
- **Footer**: the space switcher, centered with the same inset at both ends. Downloads, extensions and the update button still join it while they have something to show, as in the other layouts.
- **Left out**: the bookmarks button, as Favorites take its place, while bookmarks stay in the app menu and keep their shortcut. The all-tabs button, whose list stays on its shortcut and in the View menu (Search Tabs…), until the Command Bar takes its place. The feedback button, as Help ▸ Send Feedback has the same pages and lists the crash reports waiting for review. The Show Feedback Button setting still governs the button in the other layouts.
- With the footer this narrow, the sidebar's minimum width rarely comes from it: the switcher asks for two cells, so the footer only widens the sidebar while the download, extension and update buttons crowd it.

## Spaces

A **space** is a named set of pinned tabs, folders and Today tabs. Each window shows one space at a time. The **Favorites** grid is shared: every space shows the same Favorites.

### Model

- A space has a name, an icon (an emoji or a few characters, or else its name's first letter), a color and a place among the others. `WebView::SidebarStore` holds the spaces next to the pinned items (`SidebarSpace`, `add_space`, `move_space`, `remove_space`).
- Every store has at least one space. The first is **Personal**: space 1, no icon (so it shows "P"), and Neutral. The pinned items from before there were spaces already belong to it.
- Per-space profiles are deferred. The table has no profile column yet, since an unused column would only have to be migrated again once the design exists.
- Each window has a current space, and each tab belongs to a space. The store keeps both in tables of its own (`SidebarWindowSpaces`, `SidebarTabSpaces`), keyed by the session store's window and tab ids, so launch restore brings windows back on their spaces and tabs back into theirs. A pinned tab belongs to its item's space. A Favorite belongs to none.
- Schema: the store's own `Sidebar` row in `SchemaVersions` (version 2 adds spaces) is the Elytra-owned schema version. The Sessions schema is never bumped for Elytra data.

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
- A Today tab moves alone. A pinned tab moves with its item, so it leaves its old space in every window. The window doesn't follow the tab. If the tab was the current one, another tab of the space takes its place first.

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
- The Command Bar's Move to Space… and Switch to Space… commands come with the Command Bar (phase 4).

## Code layout

- `Libraries/LibWebView/SidebarStore.{h,cpp}`: the Favorites, pinned items, spaces, and which space each session window and tab shows.
- `Libraries/LibWebView/WebUI/ElytraSpacesSettings.{h,cpp}`: the settings page's Spaces interfaces.
- `Base/res/ladybird/about-pages/settings/spaces.js`: the Spaces card, which builds itself into the Appearance panel.
- `UI/Qt/TabBar.cpp` places the toggle in the top row and leaves the all-tabs and bookmarks buttons out of the footer, in `// Elytra:` hooks in `sidebar_toggle_stays_in_corner()`, `place_all_tabs_and_sidebar_toggle()`, `rebuild_layout_for_vertical_tabs()` and `minimum_vertical_tabs_expanded_width()`. `WindowToolbar::set_feedback_button_allowed()` keeps the feedback button out.
- `UI/Qt/Elytra/`: `ElytraSpaces` (a window's spaces: the hidden tabs, switching, moving and deleting, the swipe, the shortcuts and the menus), `ElytraSpaceSwitcher` (the row) and `ElytraTheme` (the tint). `Sources.cmake` lists them.
- Upstream files only get thin hooks, each marked `// Elytra:` (`<!-- Elytra: -->` in HTML, `# Elytra:` in CMake). See the [plan's Upstream compatibility section](ElytraLayoutPlan.md#6-upstream-compatibility).
