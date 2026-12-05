"""Build and optionally install an APK, verifying the embedded layout bytes."""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
from zipfile import ZipFile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--layout", default="portrait-layout.json", type=Path)
    parser.add_argument("--build", choices=("debug", "release", "both"), default="both")
    parser.add_argument("--serial", help="Install on this explicit adb serial")
    parser.add_argument("--offline", action="store_true")
    parser.add_argument("--sdl-source", type=Path, help="Path to a local SDL2 source checkout")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    layout = args.layout.resolve(strict=True)
    before = hashlib.sha256(layout.read_bytes()).hexdigest()
    variants = ("debug", "release") if args.build == "both" else (args.build,)
    suffix = ".exe" if os.name == "nt" else ""
    java_home = os.environ.get("JAVA_HOME")
    java = Path(java_home) / "bin" / f"java{suffix}" if java_home else "java"
    gradle = [str(java), "-jar", "packaging/android/gradle/wrapper/gradle-wrapper.jar",
              "-p", "packaging/android", "--console=plain", f"-PportraitLayout={layout}"]
    if args.offline:
        gradle.append("--offline")
    if args.sdl_source:
        source = args.sdl_source.resolve(strict=True)
        gradle.append(f"-PswosSdl2Source={source.relative_to(root) if source.is_relative_to(root) else source}")
    gradle.extend("assemble" + variant.capitalize() for variant in variants)
    subprocess.run(gradle, cwd=root, check=True)

    artifacts = {}
    for variant in variants:
        apk = root / f"packaging/android/app/build/outputs/apk/{variant}/app-{variant}.apk"
        with ZipFile(apk) as archive:
            embedded = archive.read("assets/portrait-layout-packaged.json")
        if hashlib.sha256(embedded).hexdigest() != before or layout.read_bytes() != embedded:
            raise RuntimeError(f"Layout changed during the build or is stale in {apk}")
        print(f"{variant}: {apk}", flush=True)
        print(f"Layout SHA-256: {before}", flush=True)
        artifacts[variant] = apk

    if args.serial:
        sdk = os.environ.get("ANDROID_HOME")
        if not sdk and os.environ.get("LOCALAPPDATA"):
            sdk = str(Path(os.environ["LOCALAPPDATA"]) / "Android" / "Sdk")
        adb = Path(sdk) / "platform-tools" / f"adb{suffix}" if sdk else None
        apk = artifacts.get("debug") or artifacts["release"]
        subprocess.run([str(adb) if adb and adb.is_file() else "adb", "-s", args.serial,
                        "install", "-r", str(apk)], check=True)


if __name__ == "__main__":
    main()
