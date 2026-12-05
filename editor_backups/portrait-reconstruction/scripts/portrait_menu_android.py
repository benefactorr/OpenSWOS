"""Windows editor workflows for installing portrait layouts and building APKs."""

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
from uuid import uuid4
from zipfile import ZipFile

PACKAGE = "net.openswos.careerplus"
ACTIVITY = PACKAGE + "/net.openswos.game.OpenSWOSActivity"
APK_ROOT = Path("packaging/android/app/build/outputs/apk")
WINDOW_FLAGS = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def sdk_candidates():
    for key in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        if os.environ.get(key):
            yield Path(os.environ[key])
    yield Path(os.environ.get("LOCALAPPDATA", Path.home())) / "Android/Sdk"
    yield Path(tempfile.gettempdir()) / "OpenSWOS-Android-sdk"


def adb_command():
    for sdk in sdk_candidates():
        path = sdk / "platform-tools/adb.exe"
        if path.is_file():
            return str(path)
    return shutil.which("adb") or shutil.which("adb.exe") or ""


def run(command, **kwargs):
    result = subprocess.run(command, check=False, capture_output=True, text=True,
                            encoding="utf-8", errors="replace", timeout=35,
                            creationflags=WINDOW_FLAGS, **kwargs)
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or result.stdout.strip() or
                           f"{Path(command[0]).name} exited with {result.returncode}")
    return result.stdout


def revision(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return f"{value:08x}"


def test_emulator(path, report, capture=None, menu=None, native_capture=None):
    adb = adb_command()
    if not adb:
        raise RuntimeError("Android platform-tools (ADB) was not found.")
    devices = run([adb, "devices"]).splitlines()
    emulators = [row.split()[0] for row in devices if re.fullmatch(r"emulator-\d+\s+device\s*", row)]
    preferred = os.environ.get("ANDROID_SERIAL")
    if preferred:
        emulators = [row.split()[0] for row in devices if row.split()[:2] == [preferred, "device"]]
    elif len(emulators) > 1:
        compatible = []
        for serial in emulators:
            try:
                run([adb, "-s", serial, "shell", "run-as", PACKAGE, "test", "-f",
                     "files/game/portrait-layout-packaged.json"])
            except RuntimeError:
                continue
            compatible.append(serial)
        emulators = compatible
    if len(emulators) != 1:
        raise RuntimeError(f"Found {len(emulators)} eligible emulators. Run the development APK once "
                           "on the target AVD or select it with ANDROID_SERIAL.")
    serial = emulators[0]

    def device(*args):
        return run([adb, "-s", serial, *args])

    if "package:" not in device("shell", "pm", "path", PACKAGE):
        raise RuntimeError(f"{PACKAGE} is missing from {serial}. Install the development APK first.")
    try:
        private = device("shell", "run-as", PACKAGE, "pwd").strip()
    except RuntimeError as error:
        raise RuntimeError(f"The installed app must be the debuggable development APK. {error}") from error

    if not device("shell", "pidof", PACKAGE).strip():
        raise RuntimeError("Launch the development APK and open the menu before refreshing.")
    payload = path.read_bytes()
    expected = hashlib.sha256(payload).hexdigest()
    expected_revision = revision(payload)
    token = uuid4().hex
    remote = f"/data/local/tmp/swos-portrait-{token}.json"
    staged = f"files/.portrait-layout-{token}.json"
    report(f"{serial} · {private}/files/portrait-layout.json")
    with tempfile.TemporaryDirectory(prefix="swos-portrait-") as directory:
        snapshot = Path(directory) / "portrait-layout.json"
        snapshot.write_bytes(payload)
        try:
            device("push", str(snapshot), remote)
            device("shell", "run-as", PACKAGE, "cp", remote, staged)
            actual = device("shell", "run-as", PACKAGE, "sha256sum", staged).split()[0]
            if actual.lower() != expected:
                raise RuntimeError(f"SHA-256 mismatch. Local {expected}, Android {actual}.")
            start = float(device("shell", "date", "+%s.%N").strip())
            device("shell", "run-as", PACKAGE, "mv", staged, "files/portrait-layout.json")
            installed = device("shell", "run-as", PACKAGE, "sha256sum", "files/portrait-layout.json").split()[0]
            if installed.lower() != expected:
                raise RuntimeError(f"Published layout SHA-256 is {installed}, expected {expected}.")
        finally:
            for cleanup in (("shell", "rm", "-f", remote),
                            ("shell", "run-as", PACKAGE, "rm", "-f", staged)):
                try:
                    device(*cleanup)
                except RuntimeError as error:
                    report(f"Temporary file cleanup: {error}")
    report(f"SHA-256 verified · {expected}")
    seen = set()
    records = []
    metadata = None
    deadline = time.monotonic() + 18
    while time.monotonic() < deadline:
        for line in device("logcat", "-d", "-v", "epoch", "-s", "SWOSPortrait:I", "*:S").splitlines():
            stamp = re.match(r"\s*(\d+\.\d+)", line)
            if not stamp or float(stamp[1]) < start - 0.001 or line in seen:
                continue
            seen.add(line)
            if "SWOSPortrait:" in line:
                payload_line = line.split("SWOSPortrait:", 1)[-1].strip()
                if payload_line.startswith("capture "):
                    metadata = dict(item.split("=", 1) for item in payload_line.split()[1:])
                    records = []
                elif payload_line.startswith("resolved ") and metadata:
                    records.append(dict(item.split("=", 1) for item in payload_line.split()[1:]))
                report(line.strip())
            if (f"presented revision={expected_revision} " in line and
                    line.endswith("/files/portrait-layout.json")):
                presented_menu = re.search(r"\bmenu=(\S+)", line)[1]
                if menu and menu != presented_menu:
                    raise RuntimeError(f"Android is displaying {presented_menu}. Open {menu} on Android and refresh.")
                if native_capture:
                    if not (metadata and metadata["menu"] == presented_menu and
                            metadata["revision"] == expected_revision and metadata.get("frame") == "1"):
                        raise RuntimeError("The development APK did not provide matching native geometry.")
                    frame = subprocess.run(
                        [adb, "-s", serial, "exec-out", "run-as", PACKAGE, "cat", "files/portrait-frame.png"],
                        capture_output=True, timeout=10, creationflags=WINDOW_FLAGS)
                    if frame.returncode or not frame.stdout.startswith(b"\x89PNG"):
                        raise RuntimeError("The development APK did not export its native canvas.")
                    metadata.update(sha256=expected, entries=records, serial=serial,
                                    baseline=re.search(r"\bbaseline=(\S+)", line)[1],
                                    source=line.split(" source=", 1)[-1])
                    native_capture((metadata, frame.stdout))
                if capture:
                    screenshot = subprocess.run([adb, "-s", serial, "exec-out", "screencap", "-p"],
                                                capture_output=True, timeout=10, creationflags=WINDOW_FLAGS)
                    if screenshot.returncode == 0 and screenshot.stdout.startswith(b"\x89PNG"):
                        capture(screenshot.stdout)
                if "custom=1" in line:
                    return f"Android presented edited layout {expected_revision} · {line.split('menu=', 1)[-1]}"
                return (f"Android loaded revision {expected_revision}. The current menu uses its "
                        "automatic layout. Open an edited menu to see its changes.")
        time.sleep(0.45)
    raise RuntimeError("Transfer verified, but Android did not confirm presentation. Check that the "
                       "updated development APK is installed and a portrait menu is visible.")


def build_apk(root, report):
    expected_layout = (root / "portrait-layout.json").read_bytes()
    env = os.environ.copy()
    studio_jbr = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Android/Android Studio/jbr"
    if not env.get("JAVA_HOME") and studio_jbr.is_dir():
        env["JAVA_HOME"] = str(studio_jbr)
    sdk = next((p for p in sdk_candidates() if (p / "ndk/30.0.16248370").is_dir()), None)
    if sdk is not None:
        env.update(ANDROID_HOME=str(sdk), ANDROID_SDK_ROOT=str(sdk))
    if not shutil.which("git") and Path("C:/msys64/usr/bin/git.exe").is_file():
        env["PATH"] = "C:/msys64/usr/bin" + os.pathsep + env.get("PATH", "")
    prior_cache = Path(tempfile.gettempdir()) / "OpenSWOS-Android-gradle"
    if prior_cache.is_dir():
        env.setdefault("GRADLE_USER_HOME", str(prior_cache))
    signing = ("OPENSWOS_KEYSTORE", "OPENSWOS_KEYSTORE_PASSWORD", "OPENSWOS_KEY_ALIAS", "OPENSWOS_KEY_PASSWORD")
    configured = [bool(env.get(key)) for key in signing]
    if any(configured) and not all(configured):
        raise RuntimeError("Set all four OPENSWOS signing environment variables to build a release APK.")
    # Both variants bundle the saved layout. Debug remains available for emulator iteration.
    tasks = ["assembleDebug", "assembleRelease"]
    report("Building development and standalone APKs." if all(configured) else
           "Building development and standalone APKs with the Android debug certificate. "
           "Set the OPENSWOS signing variables to use your release certificate.")
    with subprocess.Popen([str(root / "packaging/android/gradlew.bat"), "-p", "packaging/android",
                           "--console=plain", *tasks], cwd=root, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, encoding="utf-8", errors="replace",
                          creationflags=WINDOW_FLAGS) as process:
        for line in process.stdout:
            report(line.rstrip())
        if process.wait():
            raise RuntimeError("Gradle failed. See the build output above.")
    release = root / APK_ROOT / "release/app-release.apk"
    debug = root / APK_ROOT / "debug/app-debug.apk"
    if not release.is_file() or not debug.is_file():
        raise RuntimeError("Gradle completed but the expected APKs were not found.")
    for apk in (debug, release):
        with ZipFile(apk) as archive:
            if archive.read("assets/portrait-layout-packaged.json") != expected_layout:
                raise RuntimeError(f"{apk.name} bundled a different portrait layout revision.")
            files = set(archive.namelist())
            if any(f"lib/{abi}/libmain.so" not in files for abi in ("arm64-v8a", "x86_64")):
                raise RuntimeError(f"{apk.name} is missing an expected native architecture.")
    report(f"Development APK · {debug}")
    report(f"Standalone APK · {release}")
    return release


if __name__ == "__main__":
    import sys

    try:
        root = Path(__file__).resolve().parents[1]
        layout = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "portrait-layout.json"
        print(test_emulator(layout, print))
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
