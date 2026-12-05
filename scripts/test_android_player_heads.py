"""Exercise native squad profile navigation over ADB on a 1080x2400 QA emulator.

Start in the loaded QA squad. The stock portrait layout must be active.
"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import time
import tkinter as tk


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", required=True)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--era", required=True, choices=["9697", "2627"])
    parser.add_argument("--reserves", required=True, type=int)
    parser.add_argument("--status-row", type=int, action="append", default=[])
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    root = tk.Tk()
    root.withdraw()
    adb = [args.adb, "-s", args.serial]

    def tap(x, y):
        subprocess.run([*adb, "shell", "input", "tap", str(x), str(y)], check=True)
        time.sleep(.15)

    def key(code):
        # Give the SDL joystick poll a held direction. ADB's keyevent
        # command can deliver both edges between two menu frames.
        subprocess.run([*adb, "shell", "input", "keycombination", "-t", "100",
                        str(code), "59"], check=True)
        time.sleep(.12)

    def screenshot():
        data = subprocess.check_output([*adb, "exec-out", "screencap", "-p"])
        return tk.PhotoImage(data=data), data

    def is_profile(image):
        # The profile title bar is a fixed light-grey box on this fixture.
        return image.get(130, 250) == image.get(950, 250) and image.get(130, 250) == (102, 102, 119)

    def frame(expected):
        for _ in range(6):
            image, data = screenshot()
            if is_profile(image) == expected:
                return image, data
            time.sleep(.12)
        (args.output / "failure.png").write_bytes(data)
        raise AssertionError(f"Expected profile={expected}")

    def selection_signature(image):
        return hashlib.sha256(root.tk.call(
            image.name, "data", "-format", "png", "-from", 100, 350, 980, 790
        )).hexdigest()

    def open_profile(x, y, label):
        tap(x, y)
        image, data = frame(True)
        (args.output / f"{label}.png").write_bytes(data)
        signature = selection_signature(image)
        tap(540, 2165)
        frame(False)
        return signature

    first_page = min(22, 16 + args.reserves)
    heads = []
    for i in range(first_page):
        x = 102 if i + 1 in args.status_row else 128
        heads.append(open_profile(x, round(412 + i * 71.75), f"row-{i+1:02}"))
    assert len(set(heads)) == first_page, "Multiple heads opened the same profile"

    reserve_y = round(412 + 16 * 71.75)
    signatures = [heads[16]]
    for i in range(1, args.reserves):
        tap(465, 2028)
        signatures.append(open_profile(128, reserve_y, f"reserve-{i+1:02}"))
    assert len(set(signatures)) == args.reserves, "NEXT failed to visit every reserve"
    tap(465, 2028)
    assert open_profile(128, reserve_y, "next-wrap") == signatures[0]
    tap(220, 2028)
    assert open_profile(128, reserve_y, "previous-wrap") == signatures[-1]
    tap(465, 2028)

    # A row click selects the player as before. LEFT enters the head,
    # RIGHT returns to the row, then LEFT/DOWN/ENTER opens the next head.
    tap(330, 412)
    frame(False)
    key(21)
    key(22)
    key(21)
    key(20)
    key(66)
    image, data = frame(True)
    (args.output / "keyboard.png").write_bytes(data)
    assert selection_signature(image) == heads[1]
    tap(540, 2165)
    frame(False)
    key(66)
    image, _ = frame(True)
    assert selection_signature(image) == heads[1], "Back did not preserve head focus"
    tap(540, 2165)
    frame(False)
    root.destroy()
    print(f"{args.era}: {first_page} visible heads, {args.reserves} reserves, PREV/NEXT wrap, LEFT/RIGHT/DOWN/ENTER, Back focus passed")


if __name__ == "__main__":
    main()
