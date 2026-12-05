# Native portrait menu coverage

[The generated registry](NATIVE_PORTRAIT_MENU_REGISTRY.tsv) lists 102 definitions from the game's packed registry, the extra native selectors, and installed JSON. The browser generates this list at runtime, including nested stock JSON menu paths. The Windows smoke test captured the requested menu and recorded visible native entries for all 102. Its `menu-smoke.tsv` lists the count per menu. The current registry includes 1 live startup menu, 14 populated fixtures, and 87 definition previews. Populated fixtures cover the representative content described below.

| Coverage | Native preview available |
| --- | --- |
| Main menu | Startup Main menu and live native editing |
| Squad and pre-match | Packed squad and lineup entries with isolated player fixtures. Squad has 25 fixture players. |
| Transfers | Transfer market and player-market panes with fixture rows. The player market has 25 fixture slots. |
| Player searches | World, national, and modern search definitions with 25 fixture rows |
| Career and finance | Packed career navigation and isolated finance values |
| National teams | `selectNationalTeamMenu` shows a fixture squad in its editable native row entries. `nationalTeamAddPlayerMenu` includes the player-search action. National player search has a 25-row fixture. The national squad fixture covers names and positions. |
| Standings | `diyLeagueTournamentMenu` draws eight deterministic teams through the native standings callback. The inspector exposes the list rectangle, row height and gap, headers, and repeated numeric and team-name columns. The list override also applies to a live single-group table. |
| International competitions and history | The classic international draw and past winners have ten populated native entries each. The world winners history also has fixture entries. |
| Other registered screens | Native definition previews, including options, settings, team management, competition controls, network menu definitions and other installed JSON |

A definition preview runs the real SWOS renderer against the actual menu entries. It does not run stateful initialization or game action callbacks. Representative fixture values are separate from player attributes and live save data.

## Coverage gaps

- `contestMenu` exposes the fixture panel and controls. The fixture calendar and results inside that panel still require isolated competition state.
- Multi-group standings lack a group-specific list editor, and the standings fixture excludes the fixture calendar, results and scroll state. Repeated column edits address a native column template shared by every row.
- Definition previews can omit callback-generated data and controls. This affects alternate pages of the international draw, national squad detail cells, portions of the transfer and squad browser screens, competition statistics, and online screens. These previews expose the native entries they draw.
- Runtime-only transient screens, DLC menus outside the installed JSON directory, and externally generated screens are outside the discovered registry. Native Amiga-only screens are outside the Windows and Android editor.
- Pixel equivalence is established only for the specific fixture states recorded in the comparison run. Definition previews do not establish equivalence for live career content. Physical devices, physical mouse interaction and end-to-end match play are separate checks.

See the generated registry and the latest smoke and parity results under `build/portrait-qa/continuation`.
