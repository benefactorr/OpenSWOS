# Android portrait mode

On Android, open **Options → Menu Orientation** to choose **Classic** or **Portrait**. Portrait is the default on fresh Android installations. The preference is saved in `SWOS.ini`. The main menu and ordinary native submenus share the portrait presentation. The activity requests landscape when the pitch renderer starts a match or replay. The next native menu restores the preference.

## Layout and input

Classic SDL screens use indexed pixels. Menus normally use 336 × 272, with a wider canvas available in widescreen mode. DOS matches can use 320 × 200. The portrait renderer uses a separate 336-pixel-wide canvas with a height derived from the Android surface aspect ratio. The 440–960 pixel range leaves predictable space for controls on unusually shaped surfaces. Android excludes cutouts and system insets from the portrait surface.

Phase 1's indexed renderer is shared across the menu system. The main menu retains its dedicated column. Simple action menus use native full-width buttons. Legacy lists and tables retain their native coordinates and row spacing. Dedicated portrait lists use fixed-height rows and leave spare space below. The existing callbacks keep their coordinate and ordinal semantics. Glyphs and sprites retain their dimensions, and hit-testing uses the same bounds as drawing. The credits photos and JSON entry images target the indexed portrait buffer.

The club and competition picker chooses one to three visual columns based on the space available, while its original ordinals still identify teams. The standings renderer retains its original row height, columns, colours and indicators.

### Player screens

Several native callbacks construct the visible player cells separately from the menu entries that handle selection. Portrait lays out those entries first, then uses their bounds to paint the callback's text, sprites and selection colours. The list uses 22 logical pixels per row with a 2-pixel gap. The header and footer determine how many rows fit. A swipe or mouse wheel changes the visible group of rows. Keyboard and controller movement bring the selected row into view. For paged editable squads, a drag from the sprite and number area swaps players, and a vertical swipe from the rest of the row scrolls.

| Screen | Native player path | Portrait treatment |
| --- | --- | --- |
| Human club and national squad, including reserves and trialists | `menus.c` / `SquadAfterDrawCommon` | Full-width rows from the existing roster, with paging and the squad action bar |
| Pre-match team selection, opposition and non-career lineups | `play_match_menu.c` / `DrawPlayerEntries` | Two-line player rows, pitch and formation controls alongside, match actions at the bottom |
| Domestic and foreign transfer listings | `transfer_market.c` / `PlayerMarketItemBeforeDraw` | Market pages of up to 25 results, with row paging and a bottom list action |
| Transfer-market club roster and purchase selection | `transfer_market.c` / `BuyOtherPlayersAfterDrawCommon` | Existing roster order and player IDs, with responsive browsing for up to 64 entries and native continuation for larger rosters |
| Sell and loan listings | `transfer_market.c` / `TransferMarketAfterDrawCommon` | Larger rows below the market controls |
| AI roster inspection, national selections and retirement replacements using the shared squad viewer | `menus.c` / `ViewSquadAfterDrawCommon` | Full-width rows, bottom exit or continue, existing selection masks and reserve rotation |
| Incoming offers and negotiation comparisons | `transfer_market.c` / `OffersAfterDrawCommon` and comparison callbacks | Larger rows with bottom actions and preserved comparison labels |
| Classic national search, modern national and world search, and classic world search | `national_player_search.c`, `modern_player_search.c`, `world_player_search.c` | Existing 25-result query pages, with visible capacity based on the viewport |
| Custom team roster and tactics squad editing | `edit_tactics.c` / `EditTeamsPlayersBeforeDraw` and `EditTacticsAfterDrawPlayerNames` | Larger player rows in the roster panel, with tactics faces aligned to their names |

The row layout preserves the original selection callbacks and their slot indices. The incoming roster and match eligibility still come from the original callbacks. In the managed pre-match lineup, the reserve slot displays one player at a time. Tap the reserve portrait or **Next Reserve** to advance, and tap **Prev Reserve** to go back. Tap the reserve name to select that player for the existing swap sequence. Browsing leaves the roster order intact. The pitch editor keeps its native player markers and pitch geometry.

Native dialogues have a bounded message area and full-width buttons near the bottom. Long messages scroll using a vertical swipe, mouse wheel or left and right controls. Android Back uses the menu's existing Back, Exit, Abort or Cancel action, or dismisses a native dialog. The post-friendly replay decision uses the portrait dialog when enabled. The replay itself is landscape.

Career setup uses visible **?** and **+** buttons beside the nationality field. Each tap steps the original list and wraps at either end. On paged player lists, tap the last visible portrait to advance, or swipe down to return to the previous page.

The Career and Season hub lays out the header, fixture area and bottom action grid separately. It draws the existing calendar entries until the available fixture area is full. The full-width Next Match action, visible grid actions and fixture arrows retain their native callbacks. A swipe or mouse wheel scrolls the fixture list.

Options, Transfers, Club Business, and the world winners browser have separate content and navigation sections. Squad controls, search page controls and team-picker footers use larger targets than their data rows. Other native screens can use the shared action column or enlarged exit control where their entries allow it. Legacy table callbacks continue to define their data geometry.

## Builds and diagnostics

Use the existing Android instructions in [MOBILE.md](MOBILE.md). The debug APK is at `packaging/android/app/build/outputs/apk/debug/app-debug.apk`. Set `menu_orientation_log = true` under `[video]` in `SWOS.ini` to record orientation requests, surface changes, canvas size, viewport, scale and menu identity.

## Coverage and limits

The [coverage matrix](ANDROID_PORTRAIT_COVERAGE.md) records compiled, JSON, runtime-generated and direct-renderer paths. Shared layout coverage identifies a code path and does not certify an individual screen's visual or input behavior. Complex screens with custom drawings or side-by-side panels still need individual visual review. The editable squad layout does not expand the separate AI-inspection or matchday roster data that those screens receive. Limited list capacities and pagination still apply to other legacy selectors and tables.

Startup art and arcade's direct renderer remain landscape. Android's file picker and pre-asset OS dialogs remain platform UI. Portrait keeps the original pixel-art presentation and does not apply the classic CRT effects or custom backdrop effects. Full OpenGL ES context-loss recovery remains outside this change.
