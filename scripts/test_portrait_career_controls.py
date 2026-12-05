"""Check native portrait control geometry across supported canvas heights."""

import json
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/portrait-qa/overhaul/native-geometry"
EXE = ROOT / "build/portrait-windows-check/SWOS.exe"
ENTRY = re.compile(
    r"resolved entry=(\d+) .*?logical=([\d,-]+).*?"
    r"touch=([\d,-]+) visible=(\d) drawn=(\d)"
)


def overlaps(a, b):
    return all(a[i] < b[i] + b[i + 2] and b[i] < a[i] + a[i + 2] for i in (0, 1))


def check(menu, height, controls, minimum):
    stem = OUT / f"{menu}-{height}"
    layout = stem.with_suffix(".json")
    project = json.loads((ROOT / "portrait-layout.json").read_text())
    project["canvas"]["height"] = height
    layout.write_text(json.dumps(project), encoding="utf-8")
    args = [str(EXE), f"--portrait-editor={layout}", f"--portrait-menu={menu}",
            f"--portrait-capture={stem.with_suffix('.png')}"]
    env = dict(os.environ, SWOS_NO_LOG="1", SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               SWOS_PORTRAIT_INPUT=str(OUT / "quit.events"))
    run = subprocess.run(args, cwd=ROOT, env=env, capture_output=True, text=True,
                         errors="replace", timeout=20)
    stem.with_suffix(".log").write_text(run.stdout + run.stderr, encoding="utf-8")
    run.check_returncode()
    _, capture = (run.stdout + run.stderr).rsplit(f"capture menu={menu} ", 1)
    assert f"canvas=336,{height} " in capture, (menu, height)
    targets = {}
    visuals = {}
    for number, visual, touch, visible, drawn in ENTRY.findall(capture):
        if visible != "1" or drawn != "1":
            continue
        visual = tuple(map(int, visual.split(",")))
        touch = tuple(map(int, touch.split(",")))
        visuals[int(number)] = visual
        if touch[2] and touch[3]:
            targets[int(number)] = visual, touch
    for ordinal in controls:
        visual, touch = targets[ordinal]
        x, y, w, h = touch
        assert visual == touch, (menu, ordinal, visual, touch)
        assert min(w, h) >= minimum and x >= 0 and y >= 0, (menu, ordinal, touch)
        assert x + w <= 336 and y + h <= height, (menu, ordinal, touch)
        conflicts = [other for other, (_, area) in targets.items()
                     if other != ordinal and overlaps(touch, area)]
        assert not conflicts, (menu, height, ordinal, conflicts)
    print(f"{menu} 336x{height}: PASS", flush=True)
    return targets, visuals


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "quit.events").write_text("28 quit 0 0\n", encoding="ascii")
    for h in (440, 640, 800, 960):
        check("careerMenu", h, (10, 11, 12, 13), 48)
        check("careerOverMenu", h, (6, 7, 8), 48)
        _, lineup = check("playMatchMenu", h, (30, 69), 42)
        last_player_bottom = max(lineup[i][1] + lineup[i][3] for i in range(13, 30) if i in lineup)
        assert lineup[30][1] == lineup[69][1] == last_player_bottom + 4
        _, cup = check("diyCupMenu", h, (3, 5, 6, 8), 44)
        for match, result in ((3, 5), (6, 8)):
            assert cup[match][1] == cup[result][1]
            assert cup[match][0] + cup[match][2] < cup[result][0]
        market, _ = check("transferMarketMenu", h, (2, 3, 4), 40)
        assert 31 not in market
        offer, visuals = check("playerOffersMenu", h, (9, 30, 31), 44)
        minus, amount, plus = (offer[i][0] for i in (30, 9, 31))
        assert minus[1] == amount[1] == plus[1]
        assert minus[0] + minus[2] < amount[0] < amount[0] + amount[2] < plus[0]
        assert visuals[4][1] + visuals[4][3] <= amount[1] < visuals[10][1]

