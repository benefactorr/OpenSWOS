# OpenSWOS Career+ Unified on Android

The debug build targets ARM64 (`arm64-v8a`) and Android 8.0 or later. It uses the application ID `net.openswos.careerplus`, so it can be installed alongside OpenSWOS.

## Build

Install Git, Bash and a JDK supported by Gradle 9.7.1. JDK 25 was used for the Windows build. Put Git and Bash on `PATH`. On Windows, MSYS2's `usr/bin` provides both. Set `ANDROID_HOME` to the SDK directory and install these SDK packages with `sdkmanager` after reviewing the SDK licenses.

```sh
sdkmanager "platforms;android-36" "build-tools;36.0.0" "ndk;30.0.16248370" "cmake;4.1.2" "platform-tools"
```

Run from the repository root on Windows PowerShell.

```powershell
.\packaging\android\gradlew.bat -p packaging/android --console=plain assembleDebug
```

From a Bash host, run `scripts/build_android.sh debug` with `JAVA_HOME` and `ANDROID_HOME` set. Gradle downloads SDL 2.30.12 and compiles it with the game. The Gradle APK is at `packaging/android/app/build/outputs/apk/debug/app-debug.apk`. The Bash wrapper also copies it to `dist/OpenSWOS-Android-debug.apk`.

Gradle packages the working-tree contents of tracked runtime files under `bin/`. This includes the classic database and supporting assets under `bin/assets` and the modern database and roster overlay under `bin/data_json/worlds/2627`. The app extracts them to its internal `files/game` directory. Install a new APK to test data changes. The resulting debug APK uses the built-in shaders when glslang or SPIRV-Cross is absent, and omits rollback netplay when GGPO-X is absent.

## Smoke test on an ARM64 device

Enable USB debugging, connect the device, then install and launch with Android Platform Tools.

```sh
adb devices -l
adb install -r packaging/android/app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n net.openswos.careerplus/net.openswos.game.OpenSWOSActivity
```

1. Start a 1996/97 career and confirm the club list and squad match the classic database. Play a fixture, save, close the game, and reload the career.
2. Start a 2026/27 career from the season picker. Confirm the app relaunches into the selected season and shows modern clubs and reserve players. Save, close the game, and reload from the 2026/27 save picker.
3. Check the files using the commands below. A classic career produces a `.CAR`. A modern career produces a `.CAR`, `.CAR.r04`, and `.CAR.r04.link` with the same base name. `SWOS.ini` lives beside the `save` directory in the same app storage.
4. Play with touch and a Bluetooth controller paired in Android settings. Check stick and fire together, pause, back, and touch restoring the overlay after controller input in Auto mode. With three-button gameplay enabled, check pass, shot, and high shot. The touch overlay shows the two shot buttons to the left of Fire during eligible matches.
5. Check the log for startup, world-loading, or save errors. Repeat the save and reload checks after an APK update.

```sh
adb shell run-as net.openswos.careerplus ls -l files/SWOS.ini
adb shell run-as net.openswos.careerplus ls -l files/save/career-plus-9697
adb shell run-as net.openswos.careerplus ls -l files/save/career-plus-2627
adb shell run-as net.openswos.careerplus ls -l files/game/assets/data/TEAM.000 files/game/data_json/worlds/2627/WORLD.ini files/game/data_json/worlds/2627/modern_rosters.r02
adb shell run-as net.openswos.careerplus cat files/SWOS.log
```

`run-as` works with the debuggable APK. An uninstall or clearing app data removes internal saves and settings.

## Importing tactics on Android

Copy a `.TAC` file from your computer to Downloads on the phone. In OpenSWOS,
go to **Edit Tactics**, choose a user slot, and use **Import ? Load ? Browse
phone files** to select the file. Use **Save & Exit ? Save** to keep a reusable
copy in the current season. **Import ? Load ? Saved tactics** opens the game's
existing list for that season.

## Android Studio and in-place updates

Open the `packaging/android` folder as a Gradle project. Select the SDK location containing the versions above and a compatible Gradle JDK. Sync the project, select the `app` debug variant and use **Run** for an attached phone or AVD. Gradle stages the root `portrait-layout.json` by default. Use `python -B scripts/deploy_portrait_layout.py --build debug` to verify the staged layout byte for byte.

For an existing installation, use `adb install -r` with an APK signed by the same certificate. If Android reports `INSTALL_FAILED_UPDATE_INCOMPATIBLE`, obtain a build signed with the installed app's key. The emulator and ARM64 phone use the same native portrait code and the same packaged JSON.
