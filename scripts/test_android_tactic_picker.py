"""Repeat cancellation on a live diagnostic APK with Import Tactics open.

Pass the physical screen coordinates of the LOAD button. The test leaves the
game in Import Tactics and checks native diagnostics after each cancellation.
"""
import argparse
import re
import subprocess
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("x", type=int)
parser.add_argument("y", type=int)
parser.add_argument("--adb", default="adb")
parser.add_argument("--serial")
args = parser.parse_args()
adb = [args.adb] + (["-s", args.serial] if args.serial else [])

def read(*command):
    return subprocess.check_output(adb + list(command), text=True)

def observed_logs():
    return read("logcat", "-d", f"--pid={pid}", "-s", "SWOSTactics")

def wait_for_count(message, count):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        if observed_logs().count(message) >= count:
            return
        time.sleep(0.1)
    raise AssertionError(f"Expected {count} occurrences of {message!r}")

pid = read("shell", "pidof", "net.openswos.careerplus").strip()
if not re.fullmatch(r"\d+", pid):
    raise SystemExit("Open Import Tactics in the running diagnostic APK first.")

opened = "opening tactic source dialog"
cancelled = "phone picker cancelled; returned to import menu"
baseline = observed_logs()
for attempt in range(1, 6):
    read("shell", "input", "tap", str(args.x), str(args.y))
    wait_for_count(opened, baseline.count(opened) + attempt)
    read("shell", "input", "keyevent", "KEYCODE_BACK")
    wait_for_count(cancelled, baseline.count(cancelled) + attempt)
    assert read("shell", "pidof", "net.openswos.careerplus").strip() == pid
    time.sleep(0.35)  # Allow the dialog-dismiss animation and SDL focus return.
print("PASS: five tactic-picker cancellations returned to the same running game")

