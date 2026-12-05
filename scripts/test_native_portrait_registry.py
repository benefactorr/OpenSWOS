import argparse
import os, re, shutil, subprocess
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
parser = argparse.ArgumentParser(description="Capture each registered native portrait menu")
parser.add_argument("--output", type=Path, default=Path("build/portrait-qa/expanded"))
parser.add_argument("--registry", type=Path)
args = parser.parse_args()
p = args.output.resolve()
out=p/'registry-smoke'
out.mkdir(parents=True, exist_ok=True)
exe=Path('build/portrait-windows-check/SWOS.exe').resolve()
events=out/'quit.events'
events.write_text('28 quit 0 0\n')
rows=(args.registry or p / "menu-registry.tsv").read_text().splitlines()[1:]
menus=[row.split('\t')[0] for row in rows]
GEOMETRY = re.compile(
    r"resolved entry=(\d+).*?logical=([\d,-]+).*?text=([\d,-]+):(\d)"
    r" touch=([\d,-]+) visible=1 drawn=1"
)


def rectangle(value):
    return tuple(map(int, value.split(",")))


def overlaps(a, b):
    return all(a[i] < b[i] + b[i + 2] and b[i] < a[i] + a[i + 2] for i in (0, 1))


def audit(menu, log):
    capture = log.rsplit(f"capture menu={menu} ", 1)[-1]
    size = re.search(r"canvas=(\d+),(\d+)", capture)
    if not size:
        return []
    width, height = map(int, size.groups())
    findings = []
    text_boxes, targets = [], []
    for ordinal, visual, glyphs, has_text, touch in GEOMETRY.findall(capture):
        visual, glyphs, touch = map(rectangle, (visual, glyphs, touch))
        for kind, area in (("visual", visual), ("touch", touch), ("text", glyphs)):
            x, y, w, h = area
            if w > 0 and h > 0 and (x < 0 or y < 0 or x + w > width or y + h > height):
                findings.append((menu, ordinal, f"{kind} outside canvas", str(area)))
        if has_text == "1" and glyphs[2] and glyphs[3]:
            text_boxes.append((ordinal, glyphs))
        if touch[2] > 0 and touch[3] > 0:
            targets.append((ordinal, touch))
            if min(touch[2:]) < 24:
                findings.append((menu, ordinal, "touch under 24 logical px", str(touch)))
            if touch != visual:
                findings.append((menu, ordinal, "visual and touch differ", f"{visual} / {touch}"))
    for kind, boxes in (("text", text_boxes), ("touch", targets)):
        for i, (ordinal, area) in enumerate(boxes):
            for other, other_area in boxes[i + 1:]:
                if overlaps(area, other_area):
                    findings.append((menu, ordinal, f"{kind} overlap candidate", other))
    return findings


def check(menu):
    key=menu.replace('/','-')
    json=out/f'{key}.json'
    shutil.copyfile('portrait-layout.json', json)
    canvas=out/f'{key}.png'
    canvas.unlink(missing_ok=True)
    result='PASS'
    with (out/f'{key}.log').open('wb') as stream:
        try:
            proc=subprocess.run([str(exe),f'--portrait-editor={json}',f'--portrait-menu={menu}',
                                 f'--portrait-capture={canvas}'],
                                env={**os.environ,'SWOS_NO_LOG':'1','SWOS_PORTRAIT_INPUT':str(events),
                                     'SDL_VIDEODRIVER':'dummy','SDL_AUDIODRIVER':'dummy'},
                                stdout=stream,stderr=subprocess.STDOUT,timeout=14)
            if proc.returncode or not canvas.is_file(): result='NO FRAME'
        except subprocess.TimeoutExpired:
            result='TIMEOUT'
    log=(out/f'{key}.log').read_text(errors='replace')
    if result=='PASS' and f'capture menu={menu} ' not in log:
        result='DIFFERENT MENU'
    editable = set(re.findall(r"resolved entry=(\d+).*?visible=1 drawn=1", log))
    if result == "PASS" and not editable:
        result = "NO VISIBLE ENTRIES"
    return menu, result, len(editable), audit(menu, log) if result == "PASS" else []
probe=check('swosMainMenu')
if probe[1]!='PASS':
    raise SystemExit(f'Native dummy-driver smoke unavailable: {probe}')
with ThreadPoolExecutor(max_workers=4) as pool:
    results=list(pool.map(check,menus))
p.joinpath('menu-smoke.tsv').write_text(
    'identifier\tresult\tvisible native entries\n' +
    ''.join(f'{menu}\t{result}\t{count}\n' for menu, result, count, _ in results))
findings = [item for _, _, _, rows in results for item in rows]
p.joinpath("geometry-findings.tsv").write_text(
    "identifier\tentry\tinspection candidate\tdetail\n" +
    "".join("\t".join(row) + "\n" for row in findings), encoding="utf-8"
)
print(Counter(result for _, result, _, _ in results))
print(f"{len(findings)} geometry candidates for review")
raise SystemExit(any(result != "PASS" for _, result, _, _ in results))
