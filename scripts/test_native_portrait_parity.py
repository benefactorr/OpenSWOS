"""Compare complete native portrait canvases on Windows and an Android debug emulator."""

import argparse
from contextlib import ExitStack
from pathlib import Path
import json
import os
import struct
import subprocess
from tempfile import TemporaryDirectory
import time
from zipfile import ZipFile
import zlib


def decode(path):
    data=path.read_bytes()
    assert data[:8]==b'\x89PNG\r\n\x1a\n'
    at=8
    chunks=[]
    while at<len(data):
        size,kind=struct.unpack_from('>I4s',data,at)
        chunk=data[at+8:at+8+size]
        at+=size+12
        if kind==b'IHDR':
            w,h,depth,color,_,_,interlace=struct.unpack('>IIBBBBB',chunk)
            assert depth==8 and color in (2,6) and interlace==0,(depth,color,interlace)
        if kind==b'IDAT': chunks.append(chunk)
    n=3 if color==2 else 4
    raw=zlib.decompress(b''.join(chunks))
    stride=w*n
    prev=bytearray(stride)
    rows=[]
    for y in range(h):
        at=y*(stride+1)
        filt=raw[at]
        row=bytearray(raw[at+1:at+1+stride])
        for x in range(stride):
            a=row[x-n] if x>=n else 0
            b=prev[x]
            c=prev[x-n] if x>=n else 0
            if filt==1: value=a
            elif filt==2: value=b
            elif filt==3: value=(a+b)//2
            elif filt==4:
                p=a+b-c
                pa,pb,pc=abs(p-a),abs(p-b),abs(p-c)
                value=a if pa<=pb and pa<=pc else b if pb<=pc else c
            else: value=0
            row[x]=(row[x]+value)&255
        prev=row
        if n==4:
            row=b''.join(row[x:x+3] for x in range(0,stride,4))
        rows.append(row)
    return w,h,rows

def write(path,w,h,rows):
    def chunk(kind,body):
        return struct.pack('>I',len(body))+kind+body+struct.pack('>I',zlib.crc32(kind+body))
    path.write_bytes(b'\x89PNG\r\n\x1a\n'
        +chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))
        +chunk(b'IDAT',zlib.compress(b''.join(b'\0'+row for row in rows)))
        +chunk(b'IEND',b''))


MENUS = ("swosMainMenu", "careerMenu", "squadMenu", "transferMarketMenu",
         "showPlayerMarketMenu", "contestMenu", "diyLeagueTournamentMenu", "playMatchMenu",
         "clubBusinessMenu", "optionsMenu", "search/world", "search/national", "search/modern",
         "selectNationalTeamMenu", "nationalTeamAddPlayerMenu", "classicInternationalDrawMenu",
         "pastWinnersMenu", "worldWinnersMenu")
PACKAGE = "net.openswos.careerplus"


def hash_layout(payload):
    value = 2166136261
    for byte in payload:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return f"{value:08x}"


def compare(windows, android, image, expected_size=None):
    width, height, left = decode(windows)
    other_width, other_height, middle = decode(android)
    if (width, height) != (other_width, other_height):
        raise AssertionError((windows, (width, height), android, (other_width, other_height)))
    if expected_size is not None and (width, height) != expected_size:
        raise AssertionError(f"{windows}: expected {expected_size}, got {(width, height)}")
    differing = 0
    sheet = []
    for row_a, row_b in zip(left, middle):
        mask = bytearray()
        for offset in range(0, width * 3, 3):
            different = row_a[offset:offset + 3] != row_b[offset:offset + 3]
            differing += different
            mask.extend(b"\xffD]" if different else b"\x14\x14\x14")
        sheet.append(row_a + row_b + mask)
    write(image, width * 3, height, sheet)
    return differing, width * height


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--windows", default="build/portrait-windows-check/SWOS.exe", type=Path)
    parser.add_argument("--apk", default="packaging/android/app/build/outputs/apk/debug/app-debug.apk", type=Path)
    parser.add_argument("--layout", type=Path, help="Deploy this editor-saved 800-pixel layout for the test")
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--serial", required=True)
    parser.add_argument("--output", default="build/portrait-qa/expanded", type=Path)
    parser.add_argument("--menus", nargs="+", default=MENUS)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)

    def adb(*tokens):
        return subprocess.check_output([args.adb, "-s", args.serial, *tokens], timeout=45)

    def private_file(path, name):
        source = f"/data/local/tmp/swos-portrait-parity-{os.getpid()}"
        adb("push", str(path), source)
        try:
            adb("shell", "run-as", PACKAGE, "cp", source, "files/" + name + ".portrait-qa")
            adb("shell", "run-as", PACKAGE, "mv", "files/" + name + ".portrait-qa", "files/" + name)
        finally:
            adb("shell", "rm", "-f", source)

    def capture_android(menu, payload, target):
        wanted = f"capture menu={menu} revision={hash_layout(payload)} "
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            logs = adb("logcat", "-d", "-s", "SWOSPortrait:I").decode(errors="replace")
            if any(wanted in line and " frame=1 " in line for line in logs.splitlines()):
                if target is not None:
                    target.with_suffix(".log").write_text(logs, encoding="utf-8")
                    target.write_bytes(adb("exec-out", "run-as", PACKAGE, "cat", "files/portrait-frame.png"))
                return
            time.sleep(.25)
        raise RuntimeError(f"Missing native Android capture {wanted}: {logs[-1500:]}")

    with ZipFile(args.apk) as apk:
        packaged = apk.read("assets/portrait-layout-packaged.json")
    original = args.layout.read_bytes() if args.layout else packaged
    narrow = json.loads(original)
    if (narrow["canvas"]["width"], narrow["canvas"]["height"]) != (336, 800):
        raise ValueError("Package a 336 x 800 baseline before running this test")
    narrow["canvas"]["height"] = 640
    for menu in ("squadMenu", "showPlayerMarketMenu", "search/world", "search/national", "search/modern"):
        narrow["menus"].setdefault(menu, {})["list"] = {
            "x": 15, "w": 303, "row_height": 20, "row_gap": 1
        }
    layouts = {800: original, 640: (json.dumps(narrow, indent=2) + "\n").encode()}
    for h, payload in layouts.items():
        (out / f"layout-{h}.json").write_bytes(payload)
    print(adb("install", "-r", str(args.apk.resolve())).decode().strip(), flush=True)
    adb("shell", "am", "force-stop", PACKAGE)
    with TemporaryDirectory() as backup, ExitStack() as restore:
        for name in ("portrait-layout.json", "portrait-preview-menu.txt"):
            exists = subprocess.run(
                [args.adb, "-s", args.serial, "shell", "run-as", PACKAGE, "sh", "-c",
                 f"'test -f files/{name}'"], timeout=45, capture_output=True,
            )
            if exists.returncode == 0:
                saved = Path(backup) / name
                saved.write_bytes(adb("exec-out", "run-as", PACKAGE, "cat", "files/" + name))
                restore.callback(private_file, saved, name)
            elif exists.returncode == 1 and not exists.stderr:
                restore.callback(adb, "shell", "run-as", PACKAGE, "rm", "-f", "files/" + name)
            else:
                exists.check_returncode()
        restore.callback(adb, "shell", "am", "force-stop", PACKAGE)
        return run_matrix(args, out, layouts, packaged, adb, private_file, capture_android)


def run_matrix(args, out, layouts, packaged, adb, private_file, capture_android):
    script = out / "quit.events"
    script.write_text("75 quit 0 0\n")
    request = out / "fixture-request.txt"
    reports = []
    for menu in args.menus:
        request.write_text(menu + "\n", encoding="ascii")
        adb("shell", "am", "force-stop", PACKAGE)
        adb("logcat", "-c")
        adb("shell", "run-as", PACKAGE, "rm", "-f", "files/portrait-layout.json")
        private_file(request, "portrait-preview-menu.txt")
        adb("shell", "am", "start", "-n", PACKAGE + "/net.openswos.game.OpenSWOSActivity")
        if args.layout and layouts[800] != packaged:
            # Android prefers packaged bytes at launch and accepts private
            # overrides when they change in the running debug app.
            capture_android(menu, packaged, None)
            adb("logcat", "-c")
            private_file(out / "layout-800.json", "portrait-layout.json")
        for h, payload in layouts.items():
            slug = menu.replace("/", "-")
            key = f"{slug}-{h}"
            path = out / f"layout-{h}.json"
            android = out / f"{key}-android.png"
            windows = out / f"{key}-windows.png"
            if h == 640:
                adb("logcat", "-c")
                private_file(path, "portrait-layout.json")
            capture_android(menu, payload, android)
            if args.layout and h == 800:
                (out / f"{key}-device.png").write_bytes(adb("exec-out", "screencap", "-p"))
            with (out / f"{key}-windows.log").open("wb") as log:
                windows.unlink(missing_ok=True)
                subprocess.run([str(args.windows.resolve()), f"--portrait-editor={path}",
                                f"--portrait-menu={menu}", f"--portrait-capture={windows}"],
                               env={**os.environ, "SWOS_NO_LOG": "1", "SWOS_PORTRAIT_INPUT": str(script),
                                    "SWOS_PORTRAIT_STABLE_FRAME": "1",
                                    "SWOS_PORTRAIT_REGISTRY": str(out / "menu-registry.tsv")},
                               stdout=log, stderr=subprocess.STDOUT, timeout=20, check=True)
            difference, total = compare(windows, android, out / f"{key}-comparison.png", (336, h))
            line = f"{menu} 336x{h} {difference}/{total} RGB pixels differ"
            reports.append((difference, line))
            print(line, flush=True)
            (out / "parity.txt").write_text("\n".join(line for _, line in reports) + "\n")
    return int(any(difference for difference, _ in reports))


if __name__ == "__main__":
    raise SystemExit(main())
