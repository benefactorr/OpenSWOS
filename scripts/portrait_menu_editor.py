"""Standalone editor for SWOS portrait menu overlays."""

import hashlib
import json
import os
import queue
import tempfile
import threading
from datetime import datetime
import re
import sys
import tkinter as tk
from copy import deepcopy
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from zipfile import BadZipFile, ZipFile

from export_menus import menu_body, parse_menu, strip_comments
from portrait_menu_assets import Assets
from portrait_menu_android import build_apk, test_emulator

ROOT = Path(__file__).resolve().parents[1]
LAYOUT = ROOT / "portrait-layout.json"
PORTRAIT_HEADER = (ROOT / "include/portrait_menu.h").read_text(encoding="utf-8")


def canvas_constant(name):
    return int(re.search(rf"\bPORTRAIT_MENU_{name}\s*=\s*(\d+)", PORTRAIT_HEADER)[1])


CANVAS_WIDTH = canvas_constant("WIDTH")
MIN_HEIGHT = canvas_constant("MIN_HEIGHT")
MAX_HEIGHT = canvas_constant("MAX_HEIGHT")
DEVICE_PREVIEWS = {"Pixel 8": (1080, 2400), "16:9 portrait": (1080, 1920),
                   "19.5:9 portrait": (1080, 2340), "20:9 portrait": (1080, 2400)}
PIXEL_8_PREVIEW_INSETS = (164, 84)
SOURCE = ROOT / "bin/data_json/menus"
PROPERTIES = {
    "x": "X", "y": "Y", "w": "Width", "h": "Height",
    "visible": "Visibility (0 = hide, 1 = follow game)",
    "align": "Alignment (0 = center, 1 = left, 2 = right)",
    "font": "Font (0 = small, 1 = large)",
    "touch_x": "Touch X offset", "touch_y": "Touch Y offset",
    "touch_w": "Touch width", "touch_h": "Touch height",
    "font_scale": "Font scale (%)", "sprite_x": "Sprite width (%)", "sprite_y": "Sprite height (%)",
    "order": "Draw order",
}
POSITION = ("x", "y", "w", "h")
SQUAD_NAMES = ("PETER SCHMEICHEL", "GARY NEVILLE", "DENIS IRWIN", "STEVE BRUCE",
               "GARY PALLISTER", "DAVID BECKHAM", "ROY KEANE", "PAUL SCHOLES",
               "RYAN GIGGS", "ERIC CANTONA", "ANDY COLE", "BRIAN MCCLAIR",
               "NICKY BUTT", "PHIL NEVILLE", "OLE GUNNAR SOLSKJAER",
               "JORDI CRUYFF", "RONNY JOHNSEN")
SQUAD_COLUMNS = {
    46: ("Status", ""), 47: ("Shirt number", "1"), 48: ("Player name", SQUAD_NAMES[0]),
    49: ("Position", "GK"), 50: ("Skills", "PAS SHO HEA"), 51: ("Skill icon 1", ""),
    52: ("Skill icon 2", ""), 53: ("Status overlay", ""), 54: ("Nationality / Total skill", "(ENG)"),
    55: ("Goals", "8"), 56: ("Alternate goals", "8"), 57: ("Value", "£1.2M"), 58: ("Club", "(MAN UTD)"),
    59: ("Competition 1 goals", "3"), 60: ("Competition 2 goals", "3"),
    61: ("Competition 3 goals", "2"), 62: ("Competition 4 goals", "0"), 63: ("Total goals", "8"),
}
SQUAD_ROWS = tuple(range(28, 45))
ROW_CALLBACKS = {
    "SquadAfterDrawCommon": "Players", "ViewSquadAfterDrawCommon": "Players",
    "DrawPlayerEntries": "Lineup", "EditTeamsPlayersBeforeDraw": "Players",
    "SelectNationalTeamAfterDrawCommon": "Players", "PlayerMarketItemBeforeDraw": "Search results",
    "TransferMarketAfterDrawCommon": "Transfer results", "CareerGameListCommon": "Fixtures",
    "TopGoalScorersBeforeDrawCommon": "Scorers", "JobOffersAfterDrawCommon": "Job offers",
    "JobOffers_DrawOldOfferLine": "Previous job offers", "OffersAfterDrawCommon": "Offers",
    "PlayerOffersAfterDrawCommon": "Offers", "ThirdPartyOfferMenuAfterDrawCommon": "Offers",
    "search_row": "Search results",
    "BuyOtherPlayersAfterDrawCommon": "Players", "TransferPlayerAfterDrawCommon": "Players",
    "history_row": "History rows", "DIYLeagueTournament16BeforeDraw": "Fixtures",
}
TRANSFER_COLUMNS = (
    ("Row color", ""), ("Number", "1"), ("Head / status", ""), ("Player name", ""),
    ("Club", "(MAN UTD)"), ("Position", "GK"), ("Skills", "PAS SHO HEA"),
    ("Spare entry", ""), ("Spare entry", ""), ("Spare entry", ""),
    ("Nationality", "(ENG)"), ("Value", "£1.2M"),
)
LINEUP_COLUMNS = (
    ("Head / status", ""), ("Shirt number", "1"), ("Player name", ""),
    ("Position", "GK"), ("Skill total", "34"), ("Value", "£1.2M"),
)
FIXTURE_COLUMNS = (
    ("Competition marker", ""), ("Competition", "PREMIER LEAGUE"), ("Round", "ROUND 1"),
    ("Home / away", "(H)"), ("Current fixture highlight", ""),
    ("Home team", "MAN UTD"), ("Home score", "2"), ("Score separator", "-"),
    ("Away score", "1"), ("Away team", "LIVERPOOL"), ("Result notes", ""),
)
ROW_COMPONENTS = {
    "squadMenu": (46, tuple(SQUAD_COLUMNS.values())),
    "playMatchMenu": (31, LINEUP_COLUMNS),
    "viewSquadMenu": (23, TRANSFER_COLUMNS),
    "transferMarketMenu": (14, TRANSFER_COLUMNS),
    "buyOtherPlayersMenu": (19, TRANSFER_COLUMNS),
    "playerTransferMenu": (17, TRANSFER_COLUMNS),
    "thirdPartyOfferMenu": (19, TRANSFER_COLUMNS),
    "playerOffersMenu": (18, TRANSFER_COLUMNS),
    "contestMenu": (33, FIXTURE_COLUMNS),
}
PREVIEW_STRINGS = {
    "_squadTeamName": "MANCHESTER UNITED",
    "_managerNameBuffer": "ALEX",
    "_managerSurnameBuffer": "FERGUSON",
    "_squadCoachName": "ALEX FERGUSON",
    "_careerMarketSortStrings": "SORT: VALUE",
}


def original_entries(definition):
    """Expand template commands and compact coordinates in UnpackMenu order."""
    origin_x, origin_y = 24, 36
    wide = True
    template = []
    in_template = False
    entries = []
    for item in definition["items"]:
        kind = item["kind"]
        if kind == "set_origin":
            origin_x, origin_y = 24 + item["x"], 36 + item["y"]
        elif kind == "coords_mode":
            wide = item["wide"]
        elif kind == "start_template":
            in_template = True
        elif kind == "reset_template":
            template = []
        elif kind == "entry":
            commands = item.get("commands", [])
            if in_template:
                template = template + commands
                in_template = False
                continue
            coords = item["coords"]
            if not wide:
                coords = {key: int(value) & 255 for key, value in coords.items()}
            entries.append(dict(x=origin_x + coords["x"], y=origin_y + coords["y"],
                                w=coords["w"], h=coords["h"], commands=template + commands))
    return entries


def describes(entry, assets):
    appearance = dict(visible=1, align=0, font=0, color=2, background=0, frame=0,
                      text="", action="", foreground=None, back_sprite=None, callbacks=[], boxed=False)
    flags = 0
    for cmd in entry["commands"]:
        op = cmd["op"]
        if op == "invisible":
            appearance["visible"] = 0
        elif op == "colors":
            appearance.update(background=cmd.get("background_color", 0), frame=cmd.get("frame_color", 0))
            appearance["boxed"] = True
            appearance["back_sprite"] = None
        elif op == "sprite_bg":
            appearance.update(back_sprite=cmd["index"], background=0, frame=0, boxed=True)
        elif op == "bg_func":
            appearance.update(back_sprite=None, background=0, frame=0, boxed=True)
            appearance["callbacks"].append(cmd.get("func"))
        elif op in ("text", "multiline", "text_no_ptr", "number", "string_table"):
            symbol = cmd.get("str", cmd.get("table"))
            appearance["text"] = (cmd.get("literal") or assets.strings.get(symbol)
                                  or PREVIEW_STRINGS.get(symbol) or str(cmd.get("value", ""))
                                  or "—")
            appearance["foreground"] = None
            flags = int(str(cmd.get("flags", 0)), 0)
        elif op == "sprite_fg":
            appearance.update(foreground=cmd["index"], text="")
        elif op in ("onselect_fire", "input_func"):
            appearance["action"] = cmd.get("func") or ""
        elif op in ("before_draw", "after_draw", "fg_func", "sprite_copy"):
            appearance["callbacks"].append(cmd.get("func", cmd.get("sprite")))
            if op in ("fg_func", "sprite_copy"):
                appearance.update(foreground=None, text="")
    appearance.update(align=1 if flags & 0x8000 else 2 if flags & 0x4000 else 0,
                      font=int(bool(flags & 0x10)), color=flags & 15 or 2)
    return appearance


def load_catalog(assets):
    catalog = {}
    for file in sorted(SOURCE.rglob("*.json")):
        definition = json.loads(file.read_text(encoding="utf-8-sig"))
        if not isinstance(definition, dict) or "items" not in definition:
            continue
        name = file.relative_to(SOURCE).with_suffix("").as_posix()
        if name == "showPlayerMarketMenu":
            # The runtime keeps the compiled Career+ sort control for this menu.
            source = strip_comments((ROOT / "src/menu_data.c").read_text(encoding="utf-8"))
            header = re.search(r"\b_showPlayerMarketMenu\s*=\s*\{", source)
            definition = parse_menu("_showPlayerMarketMenu", menu_body(source, header.end() - 1), {})
        entries = original_entries(definition)
        for ordinal, entry in enumerate(entries):
            entry.update(describes(entry, assets), font_scale=100, sprite_x=100, sprite_y=100, order=ordinal)
        if name in ROW_COMPONENTS:
            first, columns = ROW_COMPONENTS[name]
            for offset, (label, sample) in enumerate(columns):
                entries[first + offset].update(y=0, label=label, text=sample,
                                               visible=int(label != "Spare entry"))
        if name == "squadMenu":
            for ordinal, (label, sample) in SQUAD_COLUMNS.items():
                entries[ordinal]["visible"] = int(ordinal <= 50 or ordinal in (54, 55, 57))
            for row, ordinal in enumerate(SQUAD_ROWS):
                entries[ordinal].update(label=SQUAD_NAMES[row], visible=1)
        if name == "swosMainMenu":
            entries[11].update(label="Continue competition", visible=0)
            entries[12].update(label="Save competition", visible=0)
            entries[16]["visible"] = 0  # CommonMenuExit hides Modes in Career+ Unified.
        if name == "careerMenu":
            for ordinal, label in {3: "MALE", 5: "FERGUSON", 7: "SCOTLAND", 9: "COACH"}.items():
                entries[ordinal]["text"] = label
            for label, text, x, y, width, height, color, action in (
                ("Previous nationality", "-", 14, 161, 48, 48, 13, "CareerNationalityPrevious"),
                ("Next nationality", "+", 274, 161, 48, 48, 13, "CareerNationalityNext"),
                ("Starting age label", "AGE", 14, 222, 308, 24, 9, ""),
                ("Starting age", "35", 67, 251, 202, 48, 11, "CareerManagerAgeInput"),
                ("Previous age", "-", 14, 251, 48, 48, 13, "CareerManagerAgePrevious"),
                ("Next age", "+", 274, 251, 48, 48, 13, "CareerManagerAgeNext"),
            ):
                entry = dict(x=x, y=y, w=width, h=height, commands=[
                    {"op": "colors", "frame_color": 0, "background_color": color},
                    {"op": "text", "literal": text, "flags": "0"},
                ])
                entry.update(describes(entry, assets), label=label, action=action, visible=1,
                             font_scale=100, sprite_x=100, sprite_y=100, order=len(entries))
                entries.append(entry)
        if name == "managementRecordMenu":
            entry = dict(x=34, y=43, w=240, h=9, commands=[
                {"op": "text", "literal": "AGE: 35    REPUTATION:", "flags": "0"},
                {"op": "after_draw", "func": "DrawManagementIdentity"},
            ])
            entry.update(describes(entry, assets), label="Manager age and reputation", visible=1,
                         font_scale=100, sprite_x=100, sprite_y=100, order=len(entries))
            entries.append(entry)
        if name == "contestMenu":
            panel = entries[18]
            for row, ordinal in enumerate(range(19, 33)):
                entries[ordinal].update(x=24, y=panel["y"] + 2 + row * 8, w=panel["w"], h=8,
                                        label=f"Fixture {row + 1}")
            for ordinal in (33, 34, 35, 37, 43):
                entries[ordinal]["visible"] = 0
        catalog[name] = entries
    for mode in ("world", "national", "modern"):
        catalog[f"search/{mode}"] = search_entries(assets, mode)
    catalog.update(history_entries(assets))
    return dict(sorted(catalog.items()))


def history_entries(assets):
    result = {}
    for name, file, symbol in (
        ("classicInternationalDrawMenu", "menu_data.c", "_classicInternationalDrawMenu"),
        ("pastWinnersMenu", "menu_data.c", "_pastWinnersMenu"),
        ("worldWinnersMenu", "world_winners.c", "s_winnersMenu"),
    ):
        source = strip_comments((ROOT / "src" / file).read_text(encoding="utf-8"))
        header = re.search(rf"\b{symbol}\s*=\s*\{{", source)
        body = menu_body(source, header.end() - 1)
        if name == "worldWinnersMenu":
            body = re.sub(r"WN_LINE\((\d+)\)", lambda m: (
                f"{{0, {22 + 11 * int(m[1])}, 304, 9, MENU_CMD_TEXT_PTR, 0, s_lineBuf[{m[1]}], MENU_CMD_END}}"
            ), body)
            body = re.sub(r"WN_PREV(?:\s*\+\s*(\d+))?", lambda m: str(15 + int(m[1] or 0)), body)
            body = body.replace("(int8_t)", "")
        entries = original_entries(parse_menu(symbol, body, {}))
        title = {"classicInternationalDrawMenu": "INTERNATIONAL DRAW", "pastWinnersMenu": "PAST WINNERS",
                 "worldWinnersMenu": "WORLD WINNERS"}[name]
        for ordinal, entry in enumerate(entries):
            entry.update(describes(entry, assets), font_scale=100, sprite_x=100, sprite_y=100, order=ordinal)
            if ordinal == 0:
                entry["text"] = title
            elif not entry["action"]:
                club = ("MANCHESTER UNITED", "ARSENAL", "JUVENTUS", "AJAX")[ordinal % 4]
                entry.update(text=f"{1997 - ordinal}    {club}", callbacks=["history_row"])
            else:
                action = entry["action"].lower()
                entry["text"] = ("PREV" if "prev" in action else "NEXT" if "next" in action
                                 else "EXIT" if "exit" in action else "PAST WINNERS")
        result[name] = entries
    return result


def search_entries(assets, mode):
    """Read the classic packed C search geometry and supply representative text."""
    source = (ROOT / f"src/{mode}_player_search.c").read_text(encoding="utf-8")
    menu = source.split("static SearchMenu s_menu=", 1)[1].split("MENU_MARK_END_MENU", 1)[0]
    pattern = re.compile(r"\{\{(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+)\},\{MENU_CMD_COLORS,(0x[\da-fA-F]+)\}"
                         r"|BTN\((-?\d+),\s*(-?\d+),\s*(-?\d+),[^\n]+"
                         r"|ROW\((\d+),(\d+),search_row\d+\)")
    title = "NATIONAL PLAYER SEARCH" if mode == "national" else "WORLD PLAYER SEARCH"
    heading = re.search(r's_colHead\[\]\s*=\s*"([^"]+)"', source)[1]
    prices = ("POSITION: ANY", "SORT: HIGH") if mode == "national" else ("POSITION: ANY", "MIN: 0", "MAX: ANY")
    captions = iter((*prices, "PREV", "NEXT", "EXIT"))
    labels = iter((title, heading, "10 MATCHES  1/1"))
    entries = []
    for match in pattern.finditer(menu):
        row = match[9] is not None
        action = ""
        if row:
            x, y, w, h, color = 8, int(match[9]), -16, 9, 0xE
            index = int(match[10])
            action = f"search_row{index}"
            who = SQUAD_NAMES[index]
            if mode != "national":
                who = f"{who[:16]} ({20 + index})"
            text = f"{who:21.21} {'MAN UTD':10} {('GK' if index == 0 else 'M'):3}  {350 + index * 100}K"
        elif match[6] is not None:
            x, y, w = map(int, match.group(6, 7, 8))
            h, color = 13, 0xE
            text = next(captions)
            action = re.search(r"(search_\w+)\)\s*,?\s*$", match[0])[1]
        else:
            x, y, w, h = map(int, match.group(1, 2, 3, 4))
            color = int(match[5], 16)
            text = next(labels)
        commands = [{"op": "colors", "frame_color": color >> 4, "background_color": color & 15},
                    {"op": "text", "literal": text,
                     "flags": "0x8000" if (row and mode != "national") or len(entries) == 1 else "0"}]
        if action:
            commands.append({"op": "onselect_fire", "func": action})
        entry = dict(x=(x & 255) + 24, y=(y & 255) + 36, w=w & 255, h=h, commands=commands)
        entry.update(describes(entry, assets), font_scale=100, sprite_x=100, sprite_y=100, order=len(entries))
        if row:
            entry.update(label=text.strip(), callbacks=["search_row"])
        entries.append(entry)
    expected = 18 if mode == "national" else 19
    if len(entries) != expected:
        raise ValueError(f"Could not import the classic {mode} search ({len(entries)} of {expected} entries)")
    return entries


def row_groups(entries):
    groups = {}
    for ordinal, entry in enumerate(entries):
        for callback in entry["callbacks"]:
            if callback in ROW_CALLBACKS:
                groups.setdefault(callback, []).append(ordinal)
    return [(ROW_CALLBACKS[callback], rows) for callback, rows in groups.items() if len(rows) > 1]


def checked_layout(data):
    if not isinstance(data, dict) or type(data.get("version")) is not int or data["version"] not in (1, 2):
        raise ValueError("Expected a supported portrait layout version")
    canvas = data.get("canvas", {})
    if (not isinstance(canvas, dict) or type(canvas.get("width")) is not int
            or type(canvas.get("height")) is not int
            or canvas["width"] != CANVAS_WIDTH or not MIN_HEIGHT <= canvas["height"] <= MAX_HEIGHT):
        raise ValueError("Canvas dimensions are outside the supported range")
    menus = data.get("menus")
    if not isinstance(menus, dict):
        raise ValueError("Expected a menus object")
    original = data.get("original", {})
    if not isinstance(original, dict) or any(
            key not in ("swosMainMenu", "careerMenu") or type(value) is not int or value != 1
            for key, value in original.items()):
        raise ValueError("Invalid original baseline settings")
    for menu, entries in menus.items():
        if not re.fullmatch(r"[A-Za-z0-9_/-]+", menu):
            raise ValueError(f"Invalid menu identifier {menu!r}")
        if not isinstance(entries, dict):
            raise ValueError("Expected an entry map for each menu")
        for ordinal, override in entries.items():
            if (not re.fullmatch(r"0|[1-9][0-9]{0,2}", ordinal) or int(ordinal) >= 512
                    or not isinstance(override, dict) or not override):
                raise ValueError("Expected a numeric entry ID and an override object")
            for key, value in override.items():
                if key not in PROPERTIES or type(value) is not int or not -960 <= value <= 960:
                    raise ValueError(f"Invalid value for {key}")
                if key in ("x", "y", "w", "h", "touch_w", "touch_h", "order") and value < 0:
                    raise ValueError(f"{key} must be nonnegative")
                if key in ("align", "font", "visible") and not 0 <= value <= (2 if key == "align" else 1):
                    raise ValueError(f"Invalid option for {key}")
                if key in ("font_scale", "sprite_x", "sprite_y") and not 25 <= value <= 400:
                    raise ValueError(f"{key} must be 25–400%")
    return data


def read_project(path):
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    if isinstance(data, dict) and data.get("version") == 1 and isinstance(data.get("canvas"), dict):
        menus = data.get("menus")
        # The older editor wrote raw unpacked coordinates even on a wider canvas.
        if data["canvas"].get("width") == 360 and isinstance(menus, dict):
            data["canvas"]["width"] = CANVAS_WIDTH
            main = menus.get("swosMainMenu")
            if isinstance(main, dict):
                for ordinal in ("15", "16"):
                    edit = main.get(ordinal)
                    if isinstance(edit, dict) and edit.get("x") == 292 and edit.get("w", 60) == 60:
                        edit["x"] = CANVAS_WIDTH - 60
        data["version"] = 2
        data["original"] = {name: 1 for name in ("swosMainMenu", "careerMenu")
                            if isinstance(menus, dict) and name in menus}
    return checked_layout(data)


class Editor:
    def __init__(self, root, assets, catalog):
        self.root, self.assets, self.catalog = root, assets, catalog
        self.data = {"version": 2, "canvas": {"width": CANVAS_WIDTH, "height": 600}, "menus": {}}
        self.saved = deepcopy(self.data)
        self.file = LAYOUT
        self.busy = False
        self.device = tk.StringVar(value="Pixel 8")
        self.custom_device = (1080, 2400)
        self.runtime_geometry = {}
        self.native_frames = {}
        self.auto_preview = tk.BooleanVar(value=True)
        self.preview_timer = None
        self.runtime_frame = None
        self.build_output = None
        build_info = (self.assets.source / "build_info.c").read_text(encoding="utf-8")
        self.build_caption = re.search(r'Build_ScreenText\(void\)\s*\{\s*return "([^"]+)";', build_info)
        self.menu = "swosMainMenu"
        self.selected = set()
        self.undo, self.redo = [], []
        self.clipboard = None
        self.gesture = None
        self.images = {}
        self.backdrop_key = self.backdrop_image = None
        self.zoom = tk.IntVar(value=2)
        self.grid = tk.IntVar(value=4)
        self.hitboxes = tk.BooleanVar()
        self.guides = tk.BooleanVar(value=True)
        self.search = tk.StringVar()
        self.status = tk.StringVar()
        self.build()
        self.search.trace_add("write", lambda *_: self.filter_menus())
        self.filter_menus()
        self.refresh()
        if self.file.exists():
            self.open()

    def build(self):
        self.root.title("SWOS Portrait Menu Editor")
        self.root.geometry("1260x820")
        self.root.protocol("WM_DELETE_WINDOW", lambda: self.root.destroy() if self.confirm_discard() else None)
        bar = ttk.Frame(self.root, padding=5)
        bar.pack(fill="x")
        self.workflow_buttons = []
        for label, fn in (("SAVE", self.save), ("REFRESH NATIVE PREVIEW", self.test),
                          ("RELOAD FROM DISK", self.open), ("UNDO", lambda: self.history(self.undo, self.redo)),
                          ("REDO", lambda: self.history(self.redo, self.undo)), ("RESET MENU", self.reset),
                          ("BUILD APK", self.build_android)):
            button = ttk.Button(bar, text=label, command=fn)
            button.pack(side="left", padx=2)
            self.workflow_buttons.append(button)
        options = ttk.Frame(self.root, padding=(5, 0, 5, 5))
        options.pack(fill="x")
        for label, fn in (("Copy", self.copy), ("Paste", self.paste), ("Canvas height", self.size)):
            ttk.Button(options, text=label, command=fn).pack(side="left", padx=2)
        device = ttk.Combobox(options, textvariable=self.device, state="readonly", width=16,
                              values=(*DEVICE_PREVIEWS, "Custom"))
        device.pack(side="left", padx=5)
        device.bind("<<ComboboxSelected>>", self.select_device)
        self.apk_button = ttk.Button(options, text="Open APK folder", state="disabled",
                                     command=lambda: os.startfile(self.build_output.parent))
        self.apk_button.pack(side="right", padx=3)
        self.frame_button = ttk.Button(options, text="View Android frame", state="disabled",
                                       command=self.show_android_frame)
        self.frame_button.pack(side="right", padx=3)
        ttk.Button(options, text="Import capture", command=self.import_capture).pack(side="right", padx=3)
        ttk.Button(options, text="Export capture", command=self.export_capture).pack(side="right", padx=3)
        for label, variable, start, end in (("Zoom", self.zoom, 1, 5), ("Grid", self.grid, 0, 32)):
            ttk.Label(options, text=label).pack(side="left", padx=(9, 2))
            spin = ttk.Spinbox(options, from_=start, to=end, width=3, textvariable=variable, command=self.render)
            spin.pack(side="left")
            spin.bind("<Return>", lambda _: self.render())
        ttk.Checkbutton(options, text="Touch hitboxes", variable=self.hitboxes, command=self.render).pack(side="left", padx=10)
        ttk.Checkbutton(options, text="Guides", variable=self.guides, command=self.render).pack(side="left")
        ttk.Checkbutton(options, text="Auto preview", variable=self.auto_preview).pack(side="left")
        ttk.Label(self.root, textvariable=self.status, padding=5).pack(side="bottom", fill="x")
        diagnostics = ttk.LabelFrame(self.root, text="Android diagnostics", padding=3)
        diagnostics.pack(side="bottom", fill="x")
        self.diagnostics = tk.Text(diagnostics, height=6, wrap="word", state="disabled")
        self.diagnostics.pack(fill="x")
        panes = ttk.Panedwindow(self.root, orient="horizontal")
        panes.pack(fill="both", expand=True)
        browser, center, inspector = [ttk.Frame(panes, padding=5) for _ in range(3)]
        for pane, weight in zip((browser, center, inspector), (0, 1, 0)):
            panes.add(pane, weight=weight)
        ttk.Label(browser, text="Menus").pack(anchor="w")
        ttk.Entry(browser, textvariable=self.search).pack(fill="x")
        self.menus = tk.Listbox(browser, width=32, exportselection=False)
        self.menus.pack(fill="both", expand=True)
        self.menus.bind("<<ListboxSelect>>", self.choose_menu)
        self.canvas = tk.Canvas(center, bg="#24262a", highlightthickness=0)
        xbar = ttk.Scrollbar(center, orient="horizontal", command=self.canvas.xview)
        ybar = ttk.Scrollbar(center, command=self.canvas.yview)
        self.canvas.configure(xscrollcommand=xbar.set, yscrollcommand=ybar.set)
        center.rowconfigure(0, weight=1)
        center.columnconfigure(0, weight=1)
        self.canvas.grid(row=0, column=0, sticky="nsew")
        xbar.grid(row=1, column=0, sticky="ew")
        ybar.grid(row=0, column=1, sticky="ns")
        self.canvas.bind("<ButtonPress-1>", self.press)
        self.canvas.bind("<B1-Motion>", self.drag)
        self.canvas.bind("<ButtonRelease-1>", self.release)
        self.canvas.bind("<MouseWheel>", lambda e: self.canvas.yview_scroll(-int(e.delta / 120) * 3, "units"))
        ttk.Label(inspector, text="Elements").pack(anchor="w")
        tree_box = ttk.Frame(inspector)
        tree_box.pack(fill="both", expand=True)
        self.tree = ttk.Treeview(tree_box, show="tree", height=12, selectmode="extended")
        scroll = ttk.Scrollbar(tree_box, command=self.tree.yview)
        self.tree.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.tree.pack(side="left", fill="both", expand=True)
        self.tree.bind("<<TreeviewSelect>>", self.tree_selection)
        self.properties = ttk.LabelFrame(inspector, text="Properties", padding=5)
        self.properties.pack(fill="x")
        self.fields = {}
        for row, (key, label) in enumerate(PROPERTIES.items()):
            ttk.Label(self.properties, text=label).grid(row=row, column=0, sticky="w")
            field = ttk.Entry(self.properties, width=8)
            field.grid(row=row, column=1, sticky="e")
            field.bind("<Return>", lambda _: self.apply_properties())
            field.bind("<KeyRelease>", lambda _: self.update_status())
            self.fields[key] = field
        ttk.Button(self.properties, text="Apply", command=self.apply_properties).grid(row=len(PROPERTIES), column=1)
        ttk.Button(self.properties, text="Reset selection", command=lambda: self.reset(True)).grid(row=len(PROPERTIES), column=0)
        self.row_box = ttk.LabelFrame(inspector, text="Row template", padding=5)
        self.row_group = ttk.Combobox(self.row_box, state="readonly", width=20)
        self.row_group.grid(row=0, column=0, columnspan=2, sticky="ew")
        self.row_group.bind("<<ComboboxSelected>>", lambda _: self.refresh_properties())
        self.row_fields = {}
        for row, (key, label) in enumerate((("x", "X"), ("y", "Y"), ("w", "Width"), ("h", "Row height"),
                                             ("gap", "Row spacing"), ("count", "Visible rows")), start=1):
            ttk.Label(self.row_box, text=label).grid(row=row, column=0, sticky="w")
            field = ttk.Entry(self.row_box, width=8)
            field.grid(row=row, column=1)
            field.bind("<Return>", lambda _: self.apply_rows())
            field.bind("<KeyRelease>", lambda _: self.update_status())
            self.row_fields[key] = field
        ttk.Button(self.row_box, text="Apply to rows", command=self.apply_rows).grid(row=7, column=0, columnspan=2)
        alignment = ttk.Frame(inspector)
        alignment.pack(fill="x")
        for label, key, end in (("Left", "x", False), ("Right", "x", True),
                                ("Top", "y", False), ("Bottom", "y", True)):
            ttk.Button(alignment, text=label, width=7, command=lambda k=key, e=end: self.align(k, e)).pack(side="left")
        for key, fn in (("<Control-s>", self.save), ("<Control-o>", self.open),
                        ("<Control-z>", lambda: self.history(self.undo, self.redo)),
                        ("<Control-y>", lambda: self.history(self.redo, self.undo))):
            self.root.bind(key, lambda _, f=fn: (f(), "break")[1])
        for key, fn in (("<Control-c>", self.copy), ("<Control-v>", self.paste)):
            self.canvas.bind(key, lambda _, f=fn: (f(), "break")[1])
            self.tree.bind(key, lambda _, f=fn: (f(), "break")[1])

    @property
    def entries(self):
        return [self.baseline_entry(i) for i in range(len(self.catalog[self.menu]))]

    def baseline_entry(self, ordinal):
        entry = self.catalog[self.menu][ordinal]
        geometry = self.runtime_geometry.get(self.baseline_key(), {})
        first, columns = ROW_COMPONENTS.get(self.menu, (0, ()))
        return entry if first <= ordinal < first + len(columns) else entry | geometry.get(ordinal, {})

    def baseline_key(self):
        original = self.menu in self.data.get("original", {}) and self.data["menus"].get(self.menu)
        return self.menu, self.data["canvas"]["height"], "original" if original else "automatic"

    def override(self, ordinal):
        return self.data["menus"].get(self.menu, {}).get(str(ordinal), {})

    def element(self, ordinal):
        native = self.baseline_entry(ordinal)
        entry = native | self.override(ordinal)
        entry["visible"] = int(bool(native["visible"] and entry["visible"]))
        return entry

    def set_value(self, ordinal, key, value):
        current = self.data["menus"].get(self.menu)
        if current is None:
            if value is None:
                return
            current = self.data["menus"].setdefault(self.menu, {})
        entry = current.setdefault(str(ordinal), {})
        if value is None:
            entry.pop(key, None)
        else:
            entry[key] = value
        if not entry:
            current.pop(str(ordinal))

    def filter_menus(self):
        query = self.search.get().casefold()
        self.menus.delete(0, tk.END)
        for name in self.catalog:
            if query in name.casefold():
                index = self.menus.size()
                self.menus.insert(tk.END, name)
                if name == self.menu:
                    self.menus.selection_set(index)

    def choose_menu(self, _event):
        if self.menus.curselection():
            self.menu = self.menus.get(self.menus.curselection()[0])
            self.selected.clear()
            self.refresh()

    def refresh(self):
        self.tree.delete(*self.tree.get_children())
        self.groups = row_groups(self.entries)
        first, columns = ROW_COMPONENTS.get(self.menu, (0, ()))
        self.components = range(first, first + len(columns))
        self.component_rows = [i for _, rows in self.groups for i in rows if i not in self.components]
        parents = {}
        for index, (name, rows) in enumerate(self.groups):
            tag = f"group:{index}"
            self.tree.insert("", "end", iid=tag, text=name, open=True)
            parents.update({i: tag for i in rows})
        if self.components:
            self.tree.insert("", "end", iid="columns", text="Row components", open=True)
            parents.update({i: "columns" for i in self.components})
        if self.groups:
            self.row_group.configure(values=[f"{name} ({len(rows)})" for name, rows in self.groups])
            self.row_group.current(0)
            self.row_box.pack(fill="x", before=self.properties)
        else:
            self.row_box.pack_forget()
        for i, entry in enumerate(self.entries):
            label = entry.get("label") or entry["text"].strip() or entry["action"]
            label = label or next((c for c in entry["callbacks"] if c), "") or (
                f"Sprite {entry['foreground']}" if entry["foreground"] is not None else "Entry")
            kind = " · dynamic" if any(entry["callbacks"]) or i in self.components else ""
            if not entry["visible"]:
                kind += " · conditional/hidden"
            self.tree.insert(parents.get(i, ""), "end", iid=str(i), text=f"{i:02d}  {label[:26]}{kind}")
        self.tree.selection_set(tuple(str(i) for i in self.selected))
        self.refresh_properties()
        self.render()

    def refresh_properties(self):
        for key, field in self.fields.items():
            field.delete(0, tk.END)
            values = {self.element(i).get(key) for i in self.selected}
            if len(values) == 1 and None not in values:
                field.insert(0, str(next(iter(values))))
        if self.groups:
            rows = self.groups[max(0, self.row_group.current())][1]
            row, next_row = (self.element(i) for i in rows[:2])
            values = {key: row[key] for key in POSITION}
            values.update(gap=next_row["y"] - row["y"] - row["h"],
                          count=sum(self.element(i)["visible"] for i in rows))
            for key, field in self.row_fields.items():
                field.delete(0, tk.END)
                field.insert(0, str(values[key]))
        self.shown_fields = {key: field.get() for key, field in self.fields.items()}
        self.shown_rows = {key: field.get() for key, field in self.row_fields.items()}
        self.update_status()

    def pending_properties(self):
        return {key: field.get() for key, field in self.fields.items()
                if field.get() != self.shown_fields[key]}

    def pending_rows(self):
        if not self.groups:
            return {}
        values = {key: field.get() for key, field in self.row_fields.items()}
        return values if values != self.shown_rows else {}

    def update_status(self):
        dirty = self.data != self.saved or self.pending_properties() or self.pending_rows()
        state = "Unsaved changes" if dirty else "Saved"
        key = self.baseline_key()
        native = self.native_frames.get(self.menu)
        baseline = (("native frame" if self.native_current(native) else "native frame ? refresh for pending edits")
                    if native and native[0]["canvas"] == f'{self.data["canvas"]["width"]},{key[1]}'
                    else "runtime geometry" if key in self.runtime_geometry
                    else "original baseline" if key[2] == "original"
                    else "imported draft")
        detail = ""
        if native and len(self.selected) == 1:
            ordinal = next(iter(self.selected))
            observed = next((e for e in native[0]["entries"] if e["entry"] == str(ordinal)), None)
            if observed and observed["drawn"] == "1":
                proposed = ",".join(str(self.element(ordinal)[field]) for field in POSITION)
                detail = f' | Entry {ordinal} logical {proposed}, captured {observed["logical"]}'
        self.status.set(f"{state} | {self.file} | {self.menu} | {baseline}{detail}")

    def tree_selection(self, _event):
        selected = {int(i) for i in self.tree.selection() if i.isdigit()}
        for item in self.tree.selection():
            if not item.isdigit():
                selected.update(int(i) for i in self.tree.get_children(item))
        if selected != self.selected:
            self.selected = selected
            self.refresh_properties()
            self.render()

    def factor(self):
        try:
            return min(5, max(1, self.zoom.get()))
        except tk.TclError:
            return 1

    def image(self, data, scale):
        if data is None:
            return None
        key = (data, scale)
        if key not in self.images:
            image = tk.PhotoImage(data=data)
            self.images[key] = image.zoom(scale) if scale > 1 else image
        return self.images[key]

    def paint_entry(self, entry, scale, tag):
        lx, ly, lw, lh = (entry[key] for key in POSITION)
        x, y, w, h = (value * scale for value in (lx, ly, lw, lh))

        def fill(left, top, width, height, color):
            if width > 0 and height > 0:
                self.canvas.create_rectangle(left, top, left + width, top + height,
                                             fill=self.assets.color(color), outline="", tags=tag)

        def border(left, top, width, height, near, far):
            fill(left, top, width, scale, near)
            fill(left, top, scale, height, near)
            fill(left, top + height - scale, width, scale, far)
            fill(left + width - scale, top, scale, height, far)

        if entry["background"] and w > 0 and h > 0:
            fill(x, y, w, h, entry["background"])
            if h > 8 * scale:
                near, far = self.assets.frame[entry["background"] * 2:entry["background"] * 2 + 2]
                border(x, y, w, h, near, far)
            if entry["frame"] and w > 2 * scale and h > 2 * scale:
                border(x + scale, y + scale, w - 2 * scale, h - 2 * scale, entry["frame"], entry["frame"])
        for index, anchor in ((entry["back_sprite"], "nw"), (entry["foreground"], "center")):
            if index is not None:
                graphic = self.image(self.assets.sprite(index, entry["sprite_x"], entry["sprite_y"]), scale)
                if graphic:
                    gx = lx if anchor == "nw" else lx + lw // 2 - (graphic.width() // scale) // 2
                    gy = ly if anchor == "nw" else ly + lh // 2 - (graphic.height() // scale) // 2
                    self.canvas.create_image(gx * scale, gy * scale, image=graphic, anchor="nw", tags=tag)
        text = entry["text"]
        if text:
            text = text.replace("\n", " ").replace("\x00", "")
            graphic = self.image(self.assets.text(text, bool(entry["font"]), entry["color"], entry["font_scale"]), scale)
            if graphic:
                align = entry["align"]
                inset = 2 if entry.get("boxed") or entry["background"] else 0
                tw = graphic.width() // scale
                font_height = ((8 if entry["font"] else 6) * entry["font_scale"] + 50) // 100
                difference = lh - font_height
                ty = ly + ({1: 1, 3: 2}.get(difference, difference // 2))
                tx = (lx + lw // 2 - (tw + 1) // 2, lx + inset, lx + lw - inset - tw)[align]
                self.canvas.create_image(tx * scale, ty * scale, image=graphic, anchor="nw", tags=tag)

    def row_components(self, row, ordinal):
        row_entry = self.element(ordinal)
        squad = self.menu == "squadMenu"
        fixture = self.menu == "contestMenu"
        shift = row_entry["x"] - self.entries[ordinal]["x"] if squad else 0
        y = row_entry["y"]
        if fixture:
            panel = self.element(18)
            if not panel["visible"]:
                return
            shift = panel["x"] - 24 + row_entry["x"] - 24
            if "y" not in self.override(ordinal):
                y += panel["y"] - self.entries[18]["y"]
            if y + 16 > panel["y"] + panel["h"] - 2:
                return
        for component in self.components:
            entry = self.element(component)
            entry["x"] += shift
            entry["y"] += y
            if squad and "h" not in self.override(component):
                entry["h"] = row_entry["h"]
            if entry["label"] == "Player name":
                entry["text"] = SQUAD_NAMES[row % len(SQUAD_NAMES)]
            elif entry["label"] in ("Number", "Shirt number"):
                entry["text"] = str(row + 1)
            elif entry["label"] == "Position":
                entry["text"] = ("GK", "RB", "LB", "D", "D", "RW", "M", "M", "LW", "A", "A")[row % 11]
            elif entry["label"] in ("Status", "Head / status"):
                entry["foreground"] = 0xBA + row % 3
            if squad and component in (46, 47, 48):
                entry["background"] = 14 if row == 0 else 13 if row < 11 else 11
            if fixture and component == 42:
                entry["text"] = ("LIVERPOOL", "ARSENAL", "NEWCASTLE", "CHELSEA", "ASTON VILLA")[row % 5]
            yield component, entry

    def project_digest(self):
        return hashlib.sha256((json.dumps(self.data, indent=2) + "\n").encode("utf-8")).hexdigest()

    def native_current(self, frame):
        return frame is not None and frame[0]["sha256"] == self.project_digest()

    def accept_capture(self, capture):
        meta, png = capture
        menu = meta["menu"]
        width, height = map(int, meta["canvas"].split(","))
        image = tk.PhotoImage(data=png)
        if menu not in self.catalog or (width, height) != (image.width(), image.height()):
            raise ValueError("Capture menu or logical canvas does not match its image.")
        for entry in meta["entries"]:
            int(entry["entry"])
            for field in ("base", "logical", "touch"):
                if len(tuple(map(int, entry[field].split(",")))) != 4:
                    raise ValueError(f"Invalid {field} bounds in capture.")
        key = menu, height, meta["baseline"]
        baseline = self.runtime_geometry.setdefault(key, {})
        catalog = self.catalog[menu]
        for entry in sorted(meta["entries"], key=lambda item: int(item["entry"])):
            ordinal = int(entry["entry"])
            if ordinal == len(catalog):
                generated = dict(commands=[], label=f"Generated entry {ordinal}", order=ordinal,
                                 font_scale=100, sprite_x=100, sprite_y=100)
                generated.update(describes(generated, self.assets))
                generated.update(zip(POSITION, (0, 0, 0, 0)), visible=0)
                catalog.append(generated)
            if entry["drawn"] == "1":
                base = baseline.setdefault(ordinal, {})
                base.update(zip(POSITION, map(int, entry["base"].split(","))))
                if "visible:0" not in entry["override"].split(","):
                    base["visible"] = int(entry["visible"])
                if ordinal < len(catalog) and not catalog[ordinal]["commands"]:
                    base.setdefault("font", int(entry["font"]))
                    base["action"] = "Runtime" if entry["touch"] != "0,0,0,0" else ""
        self.native_frames[menu] = capture
        self.report(f'Native frame ? {menu} ? {meta["canvas"]} ? SHA-256 {meta["sha256"]}')

    def import_capture(self):
        path = filedialog.askopenfilename(filetypes=[("Portrait capture", "*.zip")], parent=self.root)
        if not path:
            return
        try:
            with ZipFile(path) as archive:
                self.accept_capture((json.loads(archive.read("geometry.json")), archive.read("canvas.png")))
        except (BadZipFile, OSError, TypeError, ValueError, KeyError, tk.TclError) as error:
            messagebox.showerror("Import portrait capture", str(error), parent=self.root)
            return
        self.refresh()

    def export_capture(self):
        capture = self.native_frames.get(self.menu)
        if not capture:
            self.report("Refresh the native preview to capture the selected menu.")
            return
        path = filedialog.asksaveasfilename(defaultextension=".zip", parent=self.root,
                                            initialfile=f"{self.menu}-capture.zip")
        if path:
            try:
                with ZipFile(path, "w") as archive:
                    archive.writestr("geometry.json", json.dumps(capture[0], indent=2))
                    archive.writestr("canvas.png", capture[1])
            except OSError as error:
                messagebox.showerror("Export portrait capture", str(error), parent=self.root)

    def render(self):
        self.canvas.delete("all")
        self.images.clear()
        width, height = (self.data["canvas"][k] for k in ("width", "height"))
        scale = self.factor()
        alternate = self.menu == "highlightsMenu"
        key = (width, height, alternate, scale)
        if key != self.backdrop_key:
            self.backdrop_key = key
            self.backdrop_image = self.image(self.assets.backdrop(width, height, alternate), scale)
        capture = self.native_frames.get(self.menu)
        native = capture if capture and capture[0]["canvas"] == f"{width},{height}" else None
        image = self.image(native[1], scale) if native else self.backdrop_image
        self.canvas.create_image(0, 0, image=image, anchor="nw")
        touch = {int(e["entry"]): tuple(map(int, e["touch"].split(",")))
                 for e in native[0]["entries"]} if self.native_current(native) else {}
        dw, dh = DEVICE_PREVIEWS.get(self.device.get(), self.custom_device)
        top, bottom = PIXEL_8_PREVIEW_INSETS if self.device.get() == "Pixel 8" else (0, 0)
        safe_h = dh - top - bottom
        fit = min(dw / width, safe_h / height)
        margin_x = round((dw / fit - width) * scale / 2)
        margin_y = round((safe_h / fit - height) * scale / 2)
        safe = (-margin_x, -margin_y, width * scale + margin_x, height * scale + margin_y)
        bounds = (safe[0] - 1, safe[1] - round(top * scale / fit) - 1, safe[2] + 1,
                  safe[3] + round(bottom * scale / fit) + 1)
        self.canvas.configure(scrollregion=bounds)
        self.canvas.create_rectangle(*bounds, outline="#aab4c0", width=2)
        if top or bottom:
            self.canvas.create_rectangle(*safe, outline="#aab4c0", dash=(3, 3))
        self.canvas.create_rectangle(0, 0, width * scale, height * scale, outline="#6b798b")
        outlines = []
        for ordinal in sorted(range(len(self.catalog[self.menu])), key=lambda i: self.element(i)["order"]):
            entry = self.element(ordinal)
            if ordinal in self.components:
                continue
            self.paint(ordinal, entry, scale, outlines, native=bool(native), touch=touch.get(ordinal))
            if not native and self.components and ordinal in self.component_rows and entry["visible"]:
                row = self.component_rows.index(ordinal)
                for component, cell in self.row_components(row, ordinal):
                    self.paint(component, cell, scale, outlines, handle=row == 0)
        if not native and self.menu == "swosMainMenu" and self.build_caption:
            classic = self.baseline_key()[2] == "original"
            caption = self.image(self.assets.text(self.build_caption[1], False, 7), scale)
            if caption:
                x, y = (4, 256) if classic else (14, height - 15)
                self.canvas.create_image(x * scale, y * scale, image=caption, anchor="nw")
        for points in outlines:
            self.canvas.create_rectangle(*points, outline="#42ddff", dash=(4, 2), width=1)
        if outlines and self.guides.get():
            left = min(rect[0] for rect in outlines)
            top = min(rect[1] for rect in outlines)
            self.canvas.create_line(left, 0, left, height * scale, fill="#42ddff", dash=(2, 6))
            self.canvas.create_line(0, top, width * scale, top, fill="#42ddff", dash=(2, 6))

    def paint(self, ordinal, entry, scale, outlines, handle=True, native=False, touch=None):
        x, y, w, h = (entry[key] * scale for key in POSITION)
        tag = f"entry:{ordinal}"
        if entry["visible"]:
            if not native:
                self.paint_entry(entry, scale, tag)
            if self.hitboxes.get() and touch and touch[2] and touch[3]:
                tx, ty, tw, th = touch
                self.canvas.create_rectangle(tx * scale, ty * scale, (tx + tw) * scale, (ty + th) * scale,
                                             outline="#ffdd4a", dash=(3, 3), tags=tag)
            elif self.hitboxes.get() and touch is None and entry["action"]:
                left = x + entry.get("touch_x", 0) * scale
                top = y + entry.get("touch_y", 0) * scale
                right = left + entry.get("touch_w", entry["w"]) * scale
                bottom = top + entry.get("touch_h", entry["h"]) * scale
                self.canvas.create_rectangle(left, top, right, bottom, outline="#ffdd4a", dash=(3, 3), tags=tag)
        if ordinal in self.selected:
            outlines.append((x, y, x + w, y + h))
            if handle:
                self.canvas.create_rectangle(x + w - 5, y + h - 5, x + w + 4, y + h + 4,
                                             fill="#42ddff", tags=(tag, "resize"))
        elif entry["visible"] and not self.gesture:
            self.canvas.create_rectangle(x, y, x + w, y + h, outline="", tags=tag)

    def point(self, event):
        return self.canvas.canvasx(event.x) / self.factor(), self.canvas.canvasy(event.y) / self.factor()

    def press(self, event):
        self.canvas.focus_set()
        x, y = self.point(event)
        px, py = x * self.factor(), y * self.factor()
        for item in reversed(self.canvas.find_overlapping(px, py, px, py)):
            tags = self.canvas.gettags(item)
            tag = next((t for t in tags if t.startswith("entry:")), None)
            if tag is None:
                continue
            ordinal = int(tag.split(":")[1])
            if event.state & 5:
                self.selected.symmetric_difference_update({ordinal})
            elif ordinal not in self.selected:
                self.selected = {ordinal}
            if ordinal in self.selected:
                self.gesture = (self.point(event), deepcopy(self.data),
                                {i: self.element(i) for i in self.selected}, "resize" in tags)
            break
        else:
            # Transparent entries have no painted pixels to hit-test in Tk.
            hits = [i for i in range(len(self.entries)) if self.contains(i, x, y)]
            if hits:
                ordinal = min(hits, key=lambda i: self.element(i)["w"] * self.element(i)["h"])
                self.selected = {ordinal}
                self.gesture = (self.point(event), deepcopy(self.data), {ordinal: self.element(ordinal)}, False)
            else:
                self.selected.clear()
        self.tree.selection_set(tuple(str(i) for i in self.selected))
        self.refresh_properties()
        self.render()

    def contains(self, ordinal, x, y):
        entry = self.element(ordinal)
        return (entry["visible"] and entry["x"] <= x < entry["x"] + entry["w"]
                and entry["y"] <= y < entry["y"] + entry["h"])

    def drag(self, event):
        if not self.gesture:
            return
        (x, y), before, origins, resizing = self.gesture
        tx, ty = self.point(event)
        try:
            grid = max(1, self.grid.get())
        except tk.TclError:
            grid = 1
        dx, dy = (round(delta / grid) * grid for delta in (tx - x, ty - y))
        keys = ("w", "h") if resizing else ("x", "y")
        for ordinal, entry in origins.items():
            for key, delta in zip(keys, (dx, dy)):
                origin = entry[key]
                proposed = min(960, max(0, origin + delta))
                if not delta or proposed == origin:
                    previous = before["menus"].get(self.menu, {}).get(str(ordinal), {})
                    self.set_value(ordinal, key, previous.get(key))
                else:
                    self.set_value(ordinal, key, proposed)
        self.render()

    def release(self, _event):
        if self.gesture:
            self.commit(self.gesture[1])
            self.gesture = None

    def commit(self, previous):
        if previous != self.data:
            self.undo.append(previous)
            del self.undo[:-100]
            self.redo.clear()
            self.queue_native_preview()
        self.refresh_properties()
        self.render()

    def history(self, source, destination):
        if source:
            destination.append(self.data)
            self.data = source.pop()
            self.queue_native_preview()
            self.refresh_properties()
            self.render()

    def apply_properties(self):
        previous = deepcopy(self.data)
        try:
            values = {key: int(value) if value.strip() else None
                      for key, value in self.pending_properties().items()}
            for ordinal in self.selected:
                for key, value in values.items():
                    self.set_value(ordinal, key, value)
            checked_layout(self.data)
        except (TypeError, ValueError) as error:
            self.data = previous
            messagebox.showerror("Invalid properties", str(error))
            return False
        self.commit(previous)
        return True

    def apply_rows(self, values=None):
        previous = deepcopy(self.data)
        rows = self.groups[max(0, self.row_group.current())][1]
        try:
            if values is None:
                values = {key: field.get() for key, field in self.row_fields.items()}
            v = {key: int(value) for key, value in values.items()}
            if not 0 <= v["count"] <= len(rows) or v["h"] < 1 or v["gap"] < 0:
                raise ValueError(f"Use 0–{len(rows)} rows, a positive height and nonnegative spacing")
            for row, ordinal in enumerate(rows):
                for key, value in zip((*POSITION, "visible"), (v["x"], v["y"] + row * (v["h"] + v["gap"]),
                                                                 v["w"], v["h"], int(row < v["count"]))):
                    self.set_value(ordinal, key, value)
            checked_layout(self.data)
        except (TypeError, ValueError) as error:
            self.data = previous
            messagebox.showerror("Invalid row template", str(error))
            return False
        self.commit(previous)
        return True

    def align(self, key, end):
        if len(self.selected) < 2:
            return
        previous = deepcopy(self.data)
        extent = "w" if key == "x" else "h"
        entries = {i: self.element(i) for i in self.selected}
        edge = (max if end else min)(e[key] + (e[extent] if end else 0) for e in entries.values())
        for ordinal, entry in entries.items():
            self.set_value(ordinal, key, edge - (entry[extent] if end else 0))
        self.commit(previous)

    def reset(self, selection=False):
        previous = deepcopy(self.data)
        if selection:
            for ordinal in self.selected:
                for key in PROPERTIES:
                    self.set_value(ordinal, key, None)
        else:
            self.data["menus"].pop(self.menu, None)
            self.data.get("original", {}).pop(self.menu, None)
        self.commit(previous)

    def copy(self):
        if self.selected:
            self.clipboard = [{key: self.element(i).get(key) for key in PROPERTIES} for i in sorted(self.selected)]

    def paste(self):
        if not self.clipboard or len(self.clipboard) not in (1, len(self.selected)):
            return
        previous = deepcopy(self.data)
        for index, ordinal in enumerate(sorted(self.selected)):
            for key, value in self.clipboard[index % len(self.clipboard)].items():
                self.set_value(ordinal, key, value)
        self.commit(previous)

    def size(self):
        from tkinter.simpledialog import askinteger

        height = askinteger("Portrait canvas", "Height in logical pixels", minvalue=MIN_HEIGHT, maxvalue=MAX_HEIGHT,
                            initialvalue=self.data["canvas"]["height"], parent=self.root)
        if height is not None:
            previous = deepcopy(self.data)
            self.data["canvas"]["height"] = height
            self.commit(previous)

    def select_device(self, _event):
        if self.device.get() == "Custom":
            from tkinter.simpledialog import askinteger
            width = askinteger("Device preview", "Physical width", minvalue=240, maxvalue=5000, parent=self.root)
            height = width and askinteger("Device preview", "Physical height", minvalue=width,
                                          maxvalue=10000, parent=self.root)
            if width and height:
                self.custom_device = width, height
        self.render()

    def confirm_discard(self):
        clean = self.data == self.saved and not self.pending_properties() and not self.pending_rows()
        return clean or messagebox.askyesno("Unsaved layout", "Discard unsaved changes?")

    def open(self):
        if self.busy or not self.confirm_discard():
            return
        try:
            self.data = read_project(self.file)
        except (OSError, TypeError, ValueError) as error:
            messagebox.showerror("Reload portrait layout", str(error))
            return
        self.saved = deepcopy(self.data)
        self.undo.clear()
        self.redo.clear()
        self.refresh()

    def save(self):
        if self.busy:
            return False
        rows = self.pending_rows()
        if self.pending_properties() and not self.apply_properties():
            return False
        if rows and not self.apply_rows(rows):
            return False
        try:
            checked_layout(self.data)
            payload = (json.dumps(self.data, indent=2) + "\n").encode("utf-8")
            old = self.file.read_bytes() if self.file.exists() else None
            if old != payload:
                if old is not None:
                    backups = ROOT / "editor_backups/portrait-layout"
                    backups.mkdir(parents=True, exist_ok=True)
                    name = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
                    (backups / f"{name}.json").write_bytes(old)
                temporary = None
                try:
                    with tempfile.NamedTemporaryFile(dir=self.file.parent, delete=False) as output:
                        temporary = Path(output.name)
                        output.write(payload)
                        output.flush()
                        os.fsync(output.fileno())
                    temporary.replace(self.file)
                finally:
                    if temporary is not None:
                        temporary.unlink(missing_ok=True)
        except (OSError, TypeError, ValueError) as error:
            messagebox.showerror("Save portrait layout", str(error))
            return False
        self.saved = deepcopy(self.data)
        self.refresh_properties()
        return True

    def report(self, line):
        self.diagnostics.configure(state="normal")
        self.diagnostics.insert("end", line + "\n")
        self.diagnostics.see("end")
        self.diagnostics.configure(state="disabled")

    def show_android_frame(self):
        preview = tk.Toplevel(self.root)
        preview.title("Android runtime frame")
        image = tk.PhotoImage(data=self.runtime_frame)
        divisor = max(1, (image.height() + 699) // 700)
        label = ttk.Label(preview)
        label.image = image.subsample(divisor, divisor)
        label.configure(image=label.image)
        label.pack()

    def start_workflow(self, action, build=False, save_project=True):
        if self.busy or (save_project and not self.save()):
            return
        self.busy = True
        for button in self.workflow_buttons:
            button.configure(state="disabled")
        events = queue.Queue()
        snapshot = deepcopy(self.data)

        def worker():
            try:
                events.put(("done", action(lambda line: events.put(("log", line)),
                                           lambda png: events.put(("frame", png)),
                                           lambda capture: events.put(("native", capture)))))
            except Exception as error:
                events.put(("error", str(error)))

        def poll():
            for _ in range(100):
                try:
                    kind, value = events.get_nowait()
                except queue.Empty:
                    break
                if kind == "native":
                    try:
                        self.accept_capture(value)
                    except (TypeError, ValueError, KeyError, tk.TclError) as error:
                        self.report(f"Native capture failed ? {error}")
                    continue
                if kind == "frame":
                    self.runtime_frame = value
                    self.frame_button.configure(state="normal")
                    continue
                if kind == "log":
                    geometry = re.search(
                        r"geometry menu=(\S+) height=(\d+) baseline=(\w+) entry=(\d+) "
                        r"x=(-?\d+) y=(-?\d+) w=(\d+) h=(\d+)", value)
                    if geometry:
                        menu, height, baseline, ordinal, *rect = geometry.groups()
                        key = (menu, int(height), baseline)
                        native = dict(zip(POSITION, map(int, rect)))
                        look = re.search(r" boxed=(\d+) background=(\d+) frame=(\d+) align=(\d+) "
                                         r"font=(\d+) color=(\d+) bgSprite=(-?\d+) fgSprite=(-?\d+) visible=(\d+)", value)
                        if look:
                            boxed, bg, frame, align, font, color, back_sprite, sprite, visible = map(int, look.groups())
                            native.update(boxed=bool(boxed), background=bg, frame=frame, align=align,
                                          font=font, color=color or 2, visible=visible,
                                          back_sprite=back_sprite if back_sprite >= 0 else None,
                                          foreground=sprite if sprite >= 0 else None)
                            if sprite >= 0:
                                native["text"] = ""
                        self.runtime_geometry.setdefault(key, {})[int(ordinal)] = native
                    else:
                        label = re.search(r"label menu=(\S+) height=(\d+) baseline=(\w+) entry=(\d+) "
                                          r"hex=([0-9a-f]*)", value)
                        if label:
                            menu, height, baseline, ordinal, encoded = label.groups()
                            entries = self.runtime_geometry.get((menu, int(height), baseline), {})
                            if int(ordinal) in entries:
                                entries[int(ordinal)]["text"] = bytes.fromhex(encoded).decode("cp1252", errors="replace")
                        else:
                            self.report(value)
                    continue
                self.busy = False
                for button in self.workflow_buttons:
                    button.configure(state="normal")
                if kind == "error":
                    self.report(f"Failed ? {value}")
                elif build:
                    self.build_output = value
                    self.apk_button.configure(state="normal")
                else:
                    self.report(value)
                    if self.pending_properties() or self.pending_rows():
                        self.update_status()
                        self.render()
                    else:
                        self.refresh()
                    if self.data != snapshot:
                        self.queue_native_preview()
                return
            self.root.after(75, poll)

        threading.Thread(target=worker, daemon=True).start()
        self.root.after(75, poll)

    def queue_native_preview(self):
        if not (self.auto_preview.get() and self.menu in self.native_frames):
            return
        if self.preview_timer:
            self.root.after_cancel(self.preview_timer)
        self.preview_timer = self.root.after(450, self.auto_refresh)

    def auto_refresh(self):
        self.preview_timer = None
        if (self.auto_preview.get() and self.menu in self.native_frames and not self.gesture and
                not self.native_current(self.native_frames[self.menu])):
            self.refresh_native()

    def refresh_native(self, physical_frame=False):
        menu = self.menu
        snapshot = (json.dumps(self.data, indent=2) + "\n").encode("utf-8")

        def preview(report, capture, native):
            with tempfile.TemporaryDirectory(prefix="swos-editor-") as folder:
                path = Path(folder) / "portrait-layout.json"
                path.write_bytes(snapshot)
                return test_emulator(path, report, capture if physical_frame else None, menu, native)

        self.start_workflow(preview, save_project=False)

    def test(self):
        rows = self.pending_rows()
        if self.pending_properties() and not self.apply_properties():
            return
        if rows and not self.apply_rows(rows):
            return
        self.refresh_native(physical_frame=True)

    def build_android(self):
        self.start_workflow(lambda report, _capture, _native: build_apk(ROOT, report), build=True)


def main():
    assets = Assets(ROOT)
    catalog = load_catalog(assets)
    if "--check" in sys.argv:
        read_project(LAYOUT)
        for name in ("swosMainMenu", "careerMenu", "squadMenu"):
            print(f"{name}: {len(catalog[name])} original entries")
        print(f"{len(catalog)} menus, {len(assets.sprites)} original sprite slots")
        for entries in catalog.values():
            for entry in entries:
                assets.text(entry["text"].replace("\x00", ""), bool(entry["font"]), entry["color"])
        return
    root = tk.Tk()
    Editor(root, assets, catalog)
    root.mainloop()


if __name__ == "__main__":
    main()
