import argparse
from pathlib import Path
import ctypes as C
from ctypes import wintypes as W
import json, os, shutil, subprocess, time
from tempfile import mkdtemp

root=Path.cwd()
parser = argparse.ArgumentParser(description="Verify native Windows portrait editor controls")
parser.add_argument("--output", type=Path, default=root / "build/portrait-qa/expanded")
parser.add_argument("--layout", type=Path, default=root / "portrait-layout.json")
args = parser.parse_args()
qa = args.output.resolve()
qa.mkdir(parents=True, exist_ok=True)
layout=qa/'editor-test.json'
shutil.copyfile(args.layout,layout)
for p in [Path(str(layout)+'.menu'),Path(str(layout)+'.bak')]:
    p.unlink(missing_ok=True)
baseline=json.loads(layout.read_text())
baseline["canvas"]["height"] = 800
layout.write_text(json.dumps(baseline), encoding="utf-8")
events=qa/'editor-test.events'
events.write_text("""25 key 1073741883 0
350 key 9 0
355 key 1073741903 0
360 key 1073741905 1
365 key 1073741903 256
370 key 122 64
375 key 121 64
390 key 1073741884 0
440 key 1073741883 0
600 key 9 0
605 key 1073741903 64
610 key 115 64
614 key 1073741886 0
635 quit 0 0
""")
u=C.windll.user32
u.FindWindowW.argtypes=[W.LPCWSTR,W.LPCWSTR]
u.FindWindowW.restype=W.HWND
u.GetDlgItem.argtypes=[W.HWND,C.c_int]
u.GetDlgItem.restype=W.HWND
u.SendMessageW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]
u.SendMessageW.restype=C.c_ssize_t
u.IsWindowVisible.argtypes=[W.HWND]
u.IsWindowVisible.restype=W.BOOL

def wait_for(fn,seconds=15):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        r=fn()
        if r: return r
        time.sleep(.05)
    raise RuntimeError('Wait expired')

def panel(name):
    window=u.FindWindowW('SWOSPortraitPanel',name)
    return window if window and u.IsWindowVisible(window) else 0

def choose(name, enter=False):
    hwnd=wait_for(lambda:panel('SWOS Menu Browser'))
    search=u.GetDlgItem(hwnd,140)
    listbox=u.GetDlgItem(hwnd,141)
    count=u.SendMessageW(listbox,0x18B,0,0)
    query=C.create_unicode_buffer(name)
    u.SendMessageW(search,0x0C,0,C.addressof(query))
    filtered_count = u.SendMessageW(listbox, 0x18B, 0, 0)
    matching = []
    for row in range(filtered_count):
        length = u.SendMessageW(listbox, 0x18A, row, 0)  # LB_GETTEXTLEN
        label = C.create_unicode_buffer(length + 1)
        u.SendMessageW(listbox, 0x189, row, C.addressof(label))  # LB_GETTEXT
        identifier = label.value.split("  |  ")[-1].removesuffix("  [overrides]")
        if identifier == name:
            matching.append(row)
    assert len(matching) == 1, name
    u.SendMessageW(listbox, 0x186, matching[0], 0)
    if enter:
        u.SendMessageW(search, 0x0100, 0x0D, 0)  # WM_KEYDOWN, VK_RETURN
    else:
        u.SendMessageW(hwnd,0x111,142,0)
    return count

exe=root/'build/portrait-windows-check/SWOS.exe'
with (qa/'editor-test.log').open('wb') as log:
    proc=subprocess.Popen([str(exe),f'--portrait-editor={layout}', '--portrait-menu=swosMainMenu',
                           f'--portrait-capture={qa/"editor-test.png"}'],
                          env={**os.environ,'SWOS_NO_LOG':'1','SWOS_PORTRAIT_INPUT':str(events),'SWOS_PORTRAIT_REGISTRY':str(qa/'menu-registry.tsv')},
                          stdout=log,stderr=subprocess.STDOUT)
    try:
        count=choose('clubBusinessMenu')
        print('F2 registry has',count,'rows')
        assert count>=90,count
        assert wait_for(lambda:panel('SWOS Element Inspector'))
        choose('swosMainMenu')
        assert proc.wait(timeout=22)==0
    finally:
        if proc.poll() is None: proc.terminate()
final=json.loads(layout.read_text())
header=final['menus']['clubBusinessMenu']['0']
assert tuple(header[k] for k in ['x','y','w'])==(15,17,309), header
assert final['menus']['swosMainMenu']['0']['x']==122
assert final['menus'].get('careerMenu')==baseline['menus'].get('careerMenu')
assert Path(str(layout)+'.bak').exists()
print('Keyboard move, resize, undo/redo, live menu switches, backup and two saved menu overrides passed.')

# Replay a held drag against the actual viewport from the first process.
import re
viewport_log = (qa/'editor-test.log').read_text(errors='replace')
row = next(line for line in viewport_log.splitlines() if 'capture menu=clubBusinessMenu' in line)
vx, vy, vw, vh = map(float, re.search(r'viewport=([0-9.,]+)', row)[1].split(','))
mouse_layout = qa/'mouse-test.json'
shutil.copyfile(layout, mouse_layout)
capture = qa/'mouse-test.png'
capture.unlink(missing_ok=True)
start = (35, 27)
mid = (48, 39)
end = (67, 52)

def window_point(point):
    x, y = point
    return (int(vx+(x+.5)*vw/336), int(vy+(y+.5)*vh/800))

def logical(point):
    x, y = window_point(point)
    return int((x-vx)*336/vw), int((y-vy)*800/vh)

drag = qa/'mouse-test.events'
drag.write_text(''.join(
    f'{frame} {event} {x} {y}\n'
    for frame, event, (x,y) in [
        (100,'down',window_point(start)),(120,'move',window_point(mid)),
        (140,'move',window_point(end)),(150,'up',window_point(end)),(155,'key',(115,64)),
        (170,'key',(1073741887,0)),(180,'key',(115,64)),(195,'quit',(0,0))]
))
with (qa/'mouse-test.log').open('wb') as log:
    subprocess.run([str(exe),f'--portrait-editor={mouse_layout}','--portrait-menu=clubBusinessMenu',
                    f'--portrait-capture={capture}'],
                   env={**os.environ,'SWOS_NO_LOG':'1','SWOS_PORTRAIT_INPUT':str(drag)},
                   stdout=log,stderr=subprocess.STDOUT,timeout=20,check=True)
start_x,start_y=logical(start)
end_x,end_y=logical(end)
saved=json.loads(mouse_layout.read_text())
rect=saved['menus']['clubBusinessMenu']['0']
assert (rect['x'],rect['y'])==(header['x']+end_x-start_x,header['y']+end_y-start_y),rect
assert saved['canvas']['height']==960
native_log=(qa/'mouse-test.log').read_text(errors='replace')
frames=set(re.findall(r'resolved entry=0 .*? logical=([0-9,]+)',native_log))
assert len(frames)>=3,frames
print('Native held mouse drag rendered intermediate geometry, and F6 saved the 960-pixel canvas.')

# Shift+Tab from no selection reaches the standings list container.
standings_events = qa / "standings-test.events"
standings_events.write_text(
    "35 key 27 0\n"
    "40 key 9 1\n"
    "45 key 1073741903 0\n"
    "50 key 1073741905 1\n"
    "55 key 1073741903 257\n"
    "60 key 1073741886 0\n"
    "65 key 115 64\n"
    "70 key 1073741886 0\n"
    "80 quit 0 0\n"
)
with (qa / "standings-test.log").open("wb") as log:
    subprocess.run([str(exe), f"--portrait-editor={layout}", "--portrait-menu=diyLeagueTournamentMenu",
                    f"--portrait-capture={qa / 'standings-test.png'}"],
                   env={**os.environ, "SWOS_NO_LOG": "1", "SWOS_PORTRAIT_INPUT": str(standings_events)},
                   stdout=log, stderr=subprocess.STDOUT, timeout=20, check=True)
standings_layout = json.loads(layout.read_text())
table = standings_layout["menus"]["diyLeagueTournamentMenu"]["list"]
assert {"x", "y", "w"} <= table.keys(), table
assert standings_layout["menus"]["swosMainMenu"] == final["menus"]["swosMainMenu"]
assert standings_layout["menus"]["clubBusinessMenu"] == final["menus"]["clubBusinessMenu"]
print("Standings list passed Shift+Tab, movement, Shift+Alt resize, F5 refresh, save and reload.")

group_layout = qa / "group-test.json"
shutil.copyfile(layout, group_layout)
group_events = qa / "group-test.events"
group_events.write_text(
    "35 key 97 64\n"
    "40 key 1073741903 0\n"
    "45 key 115 64\n"
    "50 key 122 64\n"
    "55 key 27 0\n"
    "60 key 1073741903 0\n"
    "65 key 115 64\n"
    "78 quit 0 0\n"
)
with (qa / "group-test.log").open("wb") as log:
    subprocess.run([str(exe), f"--portrait-editor={group_layout}", "--portrait-menu=swosMainMenu"],
                   env={**os.environ, "SWOS_NO_LOG": "1", "SWOS_PORTRAIT_INPUT": str(group_events)},
                   stdout=log, stderr=subprocess.STDOUT, timeout=20, check=True)
group_before_undo = json.loads(Path(str(group_layout) + ".bak").read_text())
main = standings_layout["menus"]["swosMainMenu"]
main_moved = group_before_undo["menus"]["swosMainMenu"]
moved = [i for i, entry in main.items() if "x" in entry and main_moved[i]["x"] == entry["x"] + 1]
assert len(moved) >= 2, moved
assert json.loads(group_layout.read_text()) == standings_layout
print("Ctrl+A moved multiple entries together. Undo restored them and Escape cleared the selection.")

# Existing-layout tests cannot reach the empty document's first allocation.
fresh = Path(mkdtemp(prefix="new-layout-", dir=qa))
save_first = fresh / "save-first.json"
save_events = fresh / "save-first.events"
save_events.write_text("25 key 9 0\n30 key 1073741903 0\n35 key 115 64\n50 quit 0 0\n")
with (fresh / "save-first.log").open("wb") as log:
    subprocess.run([str(exe), f"--portrait-editor={save_first}"],
                   env={**os.environ, "SWOS_NO_LOG": "1", "SWOS_PORTRAIT_INPUT": str(save_events)},
                   stdout=log, stderr=subprocess.STDOUT, timeout=20, check=True)
assert json.loads(save_first.read_text())["menus"]["swosMainMenu"]["0"]["x"] > 0

switch_first = fresh / "switch-first.json"
switch_events = fresh / "switch-first.events"
targets = ("careerMenu", "squadMenu", "transferMarketMenu", "diyLeagueTournamentMenu",
           "openswos/settingsMenu", "swosMainMenu", "squadMenu")
timeline = []
for i, target in enumerate(targets):
    frame = 45 + i * 75
    timeline.extend((f"{frame} key 1073741883 0", f"{frame + 38} key 9 0",
                     f"{frame + 42} key 1073741903 0"))
timeline.extend(("543 key 115 64", "570 key 1073741903 0", "575 key 115 64", "590 quit 0 0"))
switch_events.write_text("\n".join(timeline) + "\n")
switch_log = fresh / "switch-first.log"
with switch_log.open("wb") as log:
    proc = subprocess.Popen([str(exe), f"--portrait-editor={switch_first}"],
                            env={**os.environ, "SWOS_NO_LOG": "1",
                                 "SWOS_PORTRAIT_INPUT": str(switch_events)},
                            stdout=log, stderr=subprocess.STDOUT)
    try:
        for target in targets:
            choose(target, enter=True)
        assert proc.wait(timeout=22) == 0
    finally:
        if proc.poll() is None:
            proc.terminate()
assert set(targets) <= json.loads(switch_first.read_text())["menus"].keys()
assert set(targets) <= json.loads(Path(str(switch_first) + ".bak").read_text())["menus"].keys()
print("Missing layout passed save-first and repeated F2 switches before saving, including an installed JSON menu.")

