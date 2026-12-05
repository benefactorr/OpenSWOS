# Android Portrait Menu Editor

Run `START_PORTRAIT_MENU_EDITOR.bat` with Python 3 and Tkinter installed. The editor opens the checkout's `portrait-layout.json` automatically and shows its full path and save state beneath the canvas.

- **SAVE** validates and atomically replaces the project. The previous file is copied to `editor_backups/portrait-layout/` whenever the saved content changes. **RELOAD FROM DISK** picks up changes made outside the editor.
- **REFRESH NATIVE PREVIEW** sends a snapshot of the current edits to the running development APK and displays the logical framebuffer returned by SWOS. Launch the app, enable Portrait mode and open the menu selected in the editor. Use **SAVE** to persist edits to the project before building in Android Studio.
- **Auto preview** requests a new native frame after a committed edit to a previously captured menu. During a drag, the selection guides show the proposed logical rectangle over the last native frame. The status bar identifies a pending refresh. **View Android frame** shows the Android screenshot from a manual refresh, including letterboxing and system UI.
- **Export capture** copies the logical PNG and geometry report into a ZIP. **Import capture** opens that ZIP for offline inspection. Select an entry to compare its proposed logical rectangle with the captured rectangle. **Touch hitboxes** shows the runtime hitboxes when the capture matches the current project.
- **BUILD APK** saves and builds both APKs. The diagnostics panel shows Gradle progress. Use **Open APK folder** to open the standalone APK's output directory. The development APK is under the sibling `debug` directory.
- **UNDO**, **REDO**, and **RESET MENU** affect the project in memory. Reset selection removes only the selected elements' overrides.

Start one emulator at a time for automatic selection. To use a physical phone or select a specific emulator, set `ANDROID_SERIAL` to its serial before launching the editor. The phone must appear as an authorized device in ADB and run the development APK. Android requires the same signing certificate for an in-place update. An isolated AVD can run a differently signed build while keeping the existing installation and its saves.

## Designing menus

Drag an element or its resize handle. Shift-click or Ctrl-click for multiple selection. The Elements tree gives access to callback-driven, overlapping and hidden entries. Enter exact geometry, font and sprite percentages, draw order, and touch offsets in Properties. The row template updates repeated entry rectangles. Row Components edits shared columns where the packed menu exposes their entries. Conditional and generated content comes from the game, and the editor uses examples for these values.

The shared canvas is 336 logical pixels wide with a configurable height of 440–960 pixels. Device previews show the aspect-fit screen boundary for Pixel 8, 16:9, 19.5:9, 20:9 and custom sizes. Android fits the canvas uniformly and excludes actual system insets from its portrait surface. The Pixel 8 preview marks the safe area measured on the test AVD. Other profiles preview aspect ratios. Zoom and snapping affect editing and leave exported geometry in logical pixels.

The desktop editor uses imported packed entries to enumerate editable controls. Its offline draft remains available before a capture. The native preview runs the same game code and data as the Android build, with the actual bitmap fonts, palette, sprite assets, interaction state and generated content. Runtime-generated entries with real ordinals appear in the Elements tree after capture. Drawing without an entry ordinal still appears in the native frame.

## Rendering and input pipeline

| Stage | Source and coordinate changes |
| --- | --- |
| Definitions | Compiled packed menus in `src/menu_data.c`, shipped definitions in `bin/data_json/menus`, and C-generated menus and entries supply commands, ordinals, fonts, sprites and callbacks. The runtime registry determines the effective source. |
| Editor import | `scripts/portrait_menu_editor.py` resolves entry ordinals and interprets packed template, origin, compact-coordinate and inherited-size commands for the offline draft. It maps native diagnostics to those ordinals once a frame is available. Preview zoom and the device outline affect the canvas display only. Dragging and resizing divide canvas coordinates by zoom and apply the selected grid before assigning logical integers. |
| Export and APK | The editor atomically saves `portrait-layout.json` in the checkout. Gradle stages the exact bytes as `assets/portrait-layout-packaged.json` and verifies the finished APK against the checkout. The legacy `bin/assets` export is excluded. |
| Loader and unpack | Android reads the bundled portrait project through AssetManager and validates canvas, menu and entry fields. The base-menu loader resolves compiled, installed JSON, dynamic JSON and mod menu definitions. `UnpackMenu` expands templates, handles packed offsets and compact coordinates, and includes the classic origins in its logical entry rectangles. |
| Portrait layout | Menu initialization and automatic layout choose the native arrangement for the current state. Dedicated routines position action strips, squad rows, lineups, transfer and search pages. Menu and entry callbacks can populate content and alter geometry before resolving the final entry. A saved canvas height is fixed across devices. Automatic layout without a valid project can derive its height from the surface. |
| Manual edits and draw | A manual field is merged into the resolved entry after automatic placement and the entry's before-draw callback. The same effective entry supplies its hitbox. Repeated component columns use shared X positions and per-row Y offsets. Native visibility and pagination decide which entries exist. Text alignment, vertical centering, glyph advance, clipping and font scale happen in the bitmap renderer. Sprites use their own pixels and optional scaling. Selection frames follow the effective entry. |
| Android surface | The activity requests portrait for portrait menus. It applies system bar, cutout and mandatory gesture insets as surface padding. Native drawing writes an indexed 336-pixel-wide canvas. SDL maps the palette to RGBA and aspect-fits into the inset-adjusted surface. SDL rounds the destination rectangle to integer pixels. The GPU presenter supplies its own exact picture rectangle. |
| Touch | The SDL surface reports normalized finger coordinates. The event filter preserves those values across SDL's renderer event processing. Native input uses the inverse of the same presented rectangle, rejects letterbox touches, and checks effective logical hitboxes recorded by the draw pass. Touch offsets and dimensions are applied in logical units. |
| Preview | The debug app exports the palette-converted native canvas immediately after presentation. The editor displays those pixels at integer zoom. The optional device screenshot also includes presenter overlays and Android composition. |

A cold start takes the portrait project from the APK in both Gradle variants. In a running development app, a newly published private preview takes precedence. Layout validation failure falls back to the packaged project. Standalone APKs use the bundled project for the whole session. Android reads the base menu JSON directly from the APK, with existing explicit mod overlays retaining their precedence.

The project has two baseline choices for Main and Career. An `original` entry in version 2 selects native placement for the menu before applying manual edits. Other menus use automatic portrait placement before applying manual edits. The loader keeps existing version 1 compatibility. The editor keeps the existing one-time migration for old 360-wide projects.

## Runtime diagnostics

The Android debug Gradle variant enables `SWOS_PORTRAIT_DEV`. On native presentation it emits `SWOSPortrait` records to logcat and saves the unscaled canvas as `files/portrait-frame.png`. The desktop workflow ties the capture to a specific presented revision and verifies SHA-256 of the uploaded bytes before and after publication. The runtime's eight-digit `revision` is the FNV-1a hash of the bytes it actually loaded. The capture report includes the canvas, renderer output, display resolution, applied insets, surface origin, viewport, scale, offset and per-ordinal geometry. Rectangles use X, Y, width, height. The text rectangle bounds the glyph pixels written within the logical canvas. A zero-area touch rectangle indicates no recorded selectable hitbox. The flags on original and text rectangles indicate whether those measurements exist. An entry used as a shared template has a single diagnostic ID. Its record describes the last rendered instance, while the PNG contains every instance.

A native frame is an exact logical snapshot of the running menu state. Generated tables and direct drawing without a packed ordinal are visible in the frame and may require additional instrumentation to expose individually editable regions. The built-in device outlines are estimates. Use the captured viewport, insets and Android screenshot for measurements on a specific device.

## APK signing

Both variants build for ARM64 and x86_64. Gradle verifies menu files in the finished APK against the checkout and fails the build for missing, duplicate or mismatched menu assets. The supplied standalone variant can be sideloaded on a clean compatible phone and bundles the saved project. With no release signing configuration Gradle signs it with the Android debug certificate. To sign it for distribution, set the following environment variables before starting the editor. Keep the keystore and passwords outside the repository.

- `OPENSWOS_KEYSTORE`
- `OPENSWOS_KEYSTORE_PASSWORD`
- `OPENSWOS_KEY_ALIAS`
- `OPENSWOS_KEY_PASSWORD`

Android uses the certificate to determine whether one APK can update another. Keep the same distribution key for future releases.
