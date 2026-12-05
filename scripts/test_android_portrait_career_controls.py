"""Exercise the portrait controls on a live Android debug build using ADB taps."""

import argparse
import re
import struct
import subprocess
import time

APP = "net.openswos.careerplus"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=("nationality", "reserves"))
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--serial")
    parser.add_argument("--reserve-count", type=int, default=8)
    args = parser.parse_args()
    adb = [args.adb] + (["-s", args.serial] if args.serial else [])
    menu = "careerMenu" if args.scenario == "nationality" else "playMatchMenu"
    pid = subprocess.check_output(adb + ["shell", "pidof", APP], text=True).split()[0]
    log = subprocess.check_output(
        adb + ["logcat", "-d", f"--pid={pid}", "-s", "SWOSPortrait"], text=True
    )
    sections = log.split("capture menu=")
    if len(sections) < 2 or not sections[-1].startswith(menu + " "):
        raise SystemExit(f"Open {menu} in a live debug APK before running this test.")
    capture = sections[-1]
    geometry = {
        int(n): tuple(map(float, box.split(",")))
        for n, box in re.findall(r"resolved entry=(\d+).*?screen=([\d.,-]+).*?visible=1 drawn=1", capture)
    }

    def tap(ordinal, fraction=0.5):
        x, y, width, height = geometry[ordinal]
        subprocess.run(adb + ["shell", "input", "tap", str(round(x + width * fraction)),
                              str(round(y + height / 2))], check=True)
        time.sleep(0.25)

    def name_pixels(ordinal):
        x, y, width, height = geometry[ordinal]
        raw = subprocess.check_output(adb + ["exec-out", "screencap"])
        sw, sh, pixel_format = struct.unpack_from("<3I", raw)
        start = len(raw) - sw * sh * 4
        assert pixel_format in (1, 2) and start in (12, 16), (sw, sh, pixel_format)
        # The center of the row excludes borders, selection frames, and the portrait.
        left, right = round(x + width * 0.2), round(x + width * 0.8)
        top, bottom = round(y + height * 0.18), round(y + height * 0.82)
        return b"".join(raw[start + (row * sw + left) * 4:start + (row * sw + right) * 4]
                        for row in range(top, bottom))

    if args.scenario == "nationality":
        initial = name_pixels(7)
        tap(12)
        assert name_pixels(7) != initial, "Previous nationality did not change the field"
        tap(13)
        assert name_pixels(7) == initial, "Next nationality did not restore the field"
        tap(13)
        assert name_pixels(7) != initial, "Next nationality did not change the field"
        tap(12)
        assert name_pixels(7) == initial, "Previous nationality did not restore the field"
    else:
        assert args.reserve_count >= 2
        initial = name_pixels(29)
        tap(30)
        assert name_pixels(29) != initial, "Next Reserve did not change the reserve"
        tap(69)
        assert name_pixels(29) == initial, "Previous Reserve did not restore the reserve"
        seen = {initial}
        for _ in range(args.reserve_count - 1):
            tap(29, 0.04)
            current = name_pixels(29)
            assert current not in seen, "Repeated a reserve before visiting the whole group"
            seen.add(current)
        tap(29, 0.04)
        assert name_pixels(29) == initial, "Portrait tap did not wrap to first reserve"
    print(f"{menu} Android tap test: PASS")


if __name__ == "__main__":
    main()
