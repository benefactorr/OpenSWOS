# Native SWOS portrait editor

From the checkout root in PowerShell, run:

```powershell
.\START_PORTRAIT_MENU_EDITOR.bat
```

The launcher uses the isolated Windows build when present, and otherwise uses `bin\SWOS.exe`. The editor uses SWOS's packed menu entries, portrait layout engine, bitmap fonts, sprites, and renderer. **F2** opens the searchable menu browser with categories, internal identifiers, and indicators for existing overrides. Double-click or press Enter to open a menu. The browser keeps the current menu selected, and the editor remembers the last open menu in a `.menu` sidecar. Specify an executable, layout, and starting menu to preview a separate file:

```powershell
$layout = (Resolve-Path .\portrait-layout.json).Path
.\build\portrait-windows-check\SWOS.exe "--portrait-editor=$layout" --portrait-menu=squadMenu
```

When invoked directly with bare `--portrait-editor`, the editor uses an existing `portrait-layout.json` in the launch directory before falling back to the executable's parent directory. An explicit path to a missing JSON starts with an empty layout.

The title marks fixture and definition previews with `[preview data]`. These previews bypass live career callbacks and never open or write a career save. The definition previews expose native entries. Runtime content that requires a game-state fixture may be missing. See [coverage](NATIVE_PORTRAIT_COVERAGE.md).

## Controls

| input | Action |
| --- | --- |
| Arrow keys | Move by 1 logical pixel. Shift moves by 5 and Ctrl by 10. |
| Alt + Arrow | Resize by 1 logical pixel. Add Shift for 5. |
| Alt + Left / Right | Go back or forward when selection is clear. Ctrl + Alt works with a selection. |
| Tab / Shift + Tab | Next or previous editable entry |
| Ctrl + A / Escape | Select all native entries / clear selection |
| Delete / Shift + Delete | Reset selected entries / reset the menu, with confirmation |
| Ctrl + Z / Ctrl + Y / Ctrl + Shift + Z | Undo / redo |
| Ctrl + S | Save the entire working layout |
| F1 / F2 / F3 | Help / menu browser / persistent element inspector |
| F4 / F5 / F6 / F7 | Toggle outlines / refresh preview / cycle canvas heights / open Align and Distribute |
| Shift + F7 | Toggle fit and 100% zoom |
| Shift + F5 | Reload from disk, with confirmation if the layout has unsaved changes |
| Page Up / Page Down or mouse wheel | Page native supported player lists |
| Click / Ctrl-click / Shift-click | Select / toggle an element / select a range by native entry order |
| Drag / Shift-drag | Move or resize selected entries |
| Right-click | Cycle overlapping entries |

F6 cycles 640, 720, 800, and 960 logical pixels. Custom height is available in F3, from 440 through 960. The complete 336-pixel-wide canvas remains visible. The zoom uses one output pixel per logical pixel when the whole canvas fits.

The inspector shows native entry IDs, types, effective geometry, font, alignment, visibility, and hitbox overrides. An asterisk marks a property override. Edit a value directly or clear a field and press **Reset cleared fields** to restore inheritance. A visibility value of 1 lets the game decide whether a dynamic entry is visible. The inspector includes grid spacing, selection alignment, and distribution.

Use Ctrl-click and Shift-click in the inspector list to select multiple entries. The first selected entry is the default reference for the six alignment commands and always supplies the dimensions for Match Width and Match Height. Select **Selection bounding box** in F7 to align against the full selection instead. Distribution needs three or more entries and evens out the gaps between the two fixed outer entries. Each command edits the selected entries in logical pixels and can be undone in one step.

For supported native player lists, select **Player list** to edit the container and row spacing. Its overrides are saved under the `list` key for that menu. Numeric keys remain native entry ordinals. Dynamically reused row slots retain their original ordinal semantics, so a row override targets a slot and follows that slot across pages.

In the standings fixture, **Player list** controls the table rectangle, row height and row gap. Header entries 24–30 and repeated column entries 31–39 can be edited independently. A column's vertical change is saved as an offset applied to each row.

## Layout files

The editor keeps unsaved changes when switching menus. Save uses an atomic replacement and keeps the previous file as `.bak`. F5 refreshes unsaved edits and reloads from disk when the editor is clean. Closing or using Shift+F5 with edits prompts first. The inspector exports and imports `<layout>.preset.json`. Importing replaces the in-memory layout and requires a save to update the working file. Existing version 1 and version 2 layouts remain readable. Use a current APK for the `list` key.

## Build and deploy

Build the Windows executable from MSYS2 with GCC, Git, make, and SDL2:

```sh
make -j8 NETPLAY=0 SHADERCC=0
```

From PowerShell, with Git on PATH and the Android SDK/NDK/CMake configured for the project:

```powershell
python -B scripts/deploy_portrait_layout.py --build both
python -B scripts/deploy_portrait_layout.py --build debug --serial emulator-5556
```

Use `--layout` for an alternate JSON. The script verifies the SHA-256 of `assets/portrait-layout-packaged.json` inside every APK before optional installation. Omit `--serial` to build without installing. In Android Studio, open `packaging/android`, select the emulator, and install the verified debug APK. On a physical phone, install the APK from `packaging/android/app/build/outputs/apk` or pass its ADB serial. To update an existing install, the package must be signed with the same key. Configure `OPENSWOS_KEYSTORE` and the associated signing variables for a distribution release.

The verified artifacts are `debug/app-debug.apk` and `release/app-release.apk` under that output directory. Both include ARM64 and x86-64 native libraries and target devices running Android 8.0 or later. The local release APK verifies with the Android Debug certificate. Emulator testing used the x86-64 debug APK. A physical ARM64 phone was unavailable for testing.

On Android, press Back at the portrait Main menu and choose **Export diagnostics** to save the screenshot, app revision, layout hash, viewport, and element geometry through the file picker.

## Emulator comparison

With a debug APK packaging an 800-pixel layout, use:

```powershell
python -B scripts/test_native_portrait_parity.py --adb "$env:ANDROID_HOME/platform-tools/adb.exe" --serial emulator-5556
python -B scripts/test_native_portrait_windows.py
```

The parity script compares full pre-scaling RGB images at 640 and 800 pixels. In each three-panel image, Windows is left, Android is centre, and the difference mask is right. Debug fixtures use isolated data. Comparison results for those fixtures cover only their recorded states.

Use `--layout <editor-save.json>` to compare a separate 800-pixel Windows editor save on the emulator. The script restores the previous app-private layout when the run ends. Use `--output` to keep this run's logs and images in a separate directory.

Use the Android SDK configured in Android Studio for the build. It needs Android platform 36, Build Tools 36.0.0, NDK 30.0.16248370, CMake 4.1.2, and Platform Tools. On Windows, the default Android Studio SDK location can be selected in PowerShell:

```powershell
$env:ANDROID_HOME = Join-Path $env:LOCALAPPDATA 'Android\Sdk'
```
