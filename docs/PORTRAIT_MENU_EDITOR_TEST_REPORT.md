# Android portrait editor verification

Testing used the x86_64 Android Studio Pixel 8 profile at 1080 × 2400 in a disposable AVD named `CareerPlus_Portrait_QA`. The existing Pixel 8 AVD retained its installation and career saves. Android rejected an in-place update on the existing AVD because its APK uses a different signing certificate.

| Check | Result | Evidence |
| --- | --- | --- |
| A. Main-menu geometry and touch | Passed for the exercised buttons | Saved new rectangles for Options, Career and Edit Tactics through the Tk editor. Captures showed all three at their edited positions and sizes. Tapped the relocated Options and Career controls and reached the expected screens. |
| B. Live updates | Passed | The editor verified file SHA-256 and confirmed that the running game presented revisions `9805a9be` and `c9891a3d` with the same process ID. |
| C. Persistence | Passed | Force-stopped and reopened the development app. It presented revision `c9891a3d` from the app-private development file. |
| D. Multiple menus | Passed for the exercised paths | A single layout project rendered edits in Career setup, the career hub, the human squad, the shared roster viewer, transfer market, pre-match lineup, the opponent view, league standings, world player search and Past Winners. The main-menu edits were still active after returning. The opponent view shares the pre-match layout. The separate AI club route through the competition browser remains outside this check. |
| E. Dynamic data and input | Partial | The 1996/97 squad showed 26 players, including RES and TRIAL entries. The 2026/27 squad showed 24 players and scrolled to rows 20–24 at a 610-pixel logical height. The world search displayed a full results page and advanced to the next query page. Checked 20-team standings, an empty history, and unavailable actions such as No Offers. Other league sizes, injuries, retirement, AI substitutions, future seasons and save-file round trips still require regression coverage. |
| F. Standalone installation | Passed on the isolated emulator | Installed the standalone APK on a clean app state and launched without uploading JSON or setting a renderer preference. The game accepted 14 main-menu entries and presented bundled revision `db12af5c`. Verified the APK signature and the included ARM64 and x86_64 libraries. A physical ARM64 phone remains untested. |
| G. Windows regression | Passed for the exercised build | Built the SDL Windows binary with optional netplay and shader compiler support disabled. The JSON menu self-test checked 43 menus and 1,581 entries with zero failures. A separate run drew the landscape main menu. |

The editor's save validation, unapplied inspector input, undo, redo and local backups were exercised with disposable projects. An invalid-width file and an out-of-range entry ordinal each produced a rejection diagnostic and a rendered packaged main menu.

Both APKs contain the exact canonical `portrait-layout.json`. Its SHA-256 is `aa6589a38b32aa6d160dfa7e4d274bd43faf2c3dbe64ea880b2cc38d43c7aefb`. The standalone build uses the Android debug certificate because a distribution key was unavailable.

## Remaining editor coverage

On a menu the editor has yet to observe in the development app, the preview starts from its imported geometry. The editor incorporates rectangles reported by the runtime for drawn entries after a test and can display a captured Android frame. Sample content and direct-rendered tables and callbacks still limit exact offline preview and granular editing. The Pixel 8 safe-area preview reflects the tested AVD. Physical device insets depend on Android and device configuration.

## Evidence in the workspace

- Main menu live revisions and diagnostics under `build/portrait-qa/editor-A.png`, `editor-B.png` and `editor-B.log`.
- Dynamic screens under `build/portrait-qa/squad.png`, `ai-squad.png`, `table-edited.png`, `world-search.png`, `search-page2.png`, `world-cup.png` and `modern-squad-610-after.png`.
- Fresh install under `build/portrait-qa/standalone-final.png` and `standalone-final.log`.
- Desktop presentation under `build/portrait-windows-check/desktop-landscape.png`.

## Rendered comparison with the current checkout

The current project SHA-256 is `84d06b8c184e48ab63f4dd5b8bc6644c049a32fc4a15b9d9e4ae07a4be52afc8`, revision `c94a602f`. Both APK variants passed the new Gradle check against all 96 local menu assets, including the portrait project. Both package ARM64 and x86_64. The previous sections record the earlier iteration and its revision.

- Compared actual Windows editor canvas captures with actual Android screenshots for Main, Options and Career setup. After mapping the phone viewport back to its 336 × 800 logical coordinates, 19,947 out of 19,947 sampled interior pixels matched across seven controls. The 11,648-pixel Main logo region and immediate backdrop also matched exactly. Interior samples included text, spacing and fills. The comparison excluded game selection frames at the button edges.
- The earlier Main comparison showed Multiplayer and Modes in the editor while the emulator hid them. The updated runtime reports hidden entries, and an editor visibility value of 1 follows that report. The editor also reproduces the main-menu build caption in the tested presentation.
- Captured 1080 × 2400, 1080 × 2340 and 720 × 1280 Android frames on the isolated AVD. The letterboxed Options control opened from its visible rectangle at 720 × 1280. The relocated Credits control opened the JSON-defined Credits menu at 1080 × 2400.
- Installed the standalone APK while an intentionally stale copy of its packaged layout filename was present in private storage. The app presented the canonical revision from `apk:assets/portrait-layout-packaged.json` and reported the main definition from `apk:assets/data_json/menus/swosMainMenu.json`. Restored the development APK and the AVD's original display size.
- Rebuilt Windows SDL and checked 43 JSON menus and 1,581 entries with zero failures. Windows rendering and menu dispatch retain their existing paths.

### Source and remaining differences

The editor saves the root `portrait-layout.json`. Gradle stages that file as `assets/portrait-layout-packaged.json` and stages the current checkout's `bin/data_json/menus` under `assets/data_json/menus`. It excludes the legacy layout export under `bin/assets`. Android installs its static menu JSON into packed menu buffers and resolves JSON-only menus on demand. The transfer-market player search's TYPE/SORT menu retains its compiled Career+ definition. Search and history also have C-generated menus. Layout and draw callbacks still determine dynamic geometry for squads, fixtures, conditional controls and paginated lists.

Android debug reports now provide appearance and labels as well as geometry. The editor applies them for the observed menu and canvas height. Unobserved menus still start from imported geometry and representative data. The live selection frame, changing game state, and some direct callback drawing still differ from the editable preview. The full-frame comparison is limited to the tested scenes and sampled regions. A physical ARM64 handset and its exact insets remain untested.

Paired captures are under `build/portrait-qa/parity-*-editor.png` and `build/portrait-qa/parity-*-android.png`. The screen-size and stale-file checks are under the same directory.

## Native framebuffer and effective hitbox verification

The isolated Pixel 8 AVD ran the development APK. The Tk editor saved a disposable project with three deliberately different Main rectangles. The test set bitmap font IDs explicitly and moved Edit Tactics' touch origin another three logical pixels to the right.

| Entry | Resolved logical rectangle | Font ID | Logical hitbox |
| --- | --- | --- | --- |
| Edit Tactics | 27, 508, 115, 37 | 1 | 30, 508, 110, 37 |
| Friendly | 174, 559, 123, 41 | 0 | 174, 559, 123, 41 |
| Load Old Competition | 77, 635, 169, 49 | 0 | 77, 635, 169, 49 |

- The exported fields, Android diagnostics and editor model agreed. The Tk canvas used the exported native PNG. All 1,422 sampled interior pixels matched the emulator screenshot at each of 1080 ? 2400 with the original baseline and 720 ? 1280 with the automatic baseline. Both used a 336 ? 800 canvas. The three rectangles stayed fixed when the automatic baseline produced different positions. The relocated Edit Tactics hitbox opened the expected menu.
- Live switching from automatic to original restored the unedited logo from `0,8,336,76` to `112,12,128,76`. A cold start with a stale preview file selected the packaged project.
- After the Main comparison, a classic Arsenal career exercised Career setup, Squad, Transfers, pre-match and the 20-team Premier League table. Each provided a native PNG and diagnostics. The editor exported and re-imported the squad capture, exposed generated ordinal 72, and saved the expected movement and resize after exercising 3? zoom. The match path switched to a 2400 ? 1080 landscape display.
- Both APK variants built for ARM64 and x86_64. Gradle verified 96 menu assets in each APK. The bundled project matched the checkout byte-for-byte with SHA-256 `9dd9a19f6e4f50bd9571ef76e6354cb4dac295de56b37b8f1d2c5e18f847e462`. The isolated Windows SDL build passed the menu self-test for 43 menus and 1,581 entries.

Evidence is under `build/portrait-qa/native-*`. A physical phone was absent from ADB. Hardware-specific insets and the phone's presenter still require the same comparison on the handset. The exercised career path is a smoke test of the viewport, drawing and input changes.
