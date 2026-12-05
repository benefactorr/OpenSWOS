"""Read the installed SWOS bitmap assets for the portrait editor."""

import ast
import base64
import re
import struct
import zlib
from functools import lru_cache

from swos_team_file import rnc_unpack


def planar(data, width, height):
    stride = width // 8
    depth = len(data) // (stride * height)
    return tuple(
        bytes(sum(((data[row + p * stride + x // 8] >> (7 - x % 8)) & 1) << p
                  for p in range(depth)) for x in range(width))
        for row in range(0, len(data), stride * depth)
    )


def png(rows):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    width = len(rows[0]) // 4
    return base64.b64encode(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, len(rows), 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(b"".join(b"\0" + row for row in rows)))
        + chunk(b"IEND", b"")
    )


def words(path):
    source = re.sub(r"/\*.*?\*/", "", path.read_text(encoding="utf-8"), flags=re.S)
    return [int(token, 0) for token in re.findall(r"\b(?:0x[0-9a-fA-F]+|[0-9]+)\b", source)]


class Assets:
    def __init__(self, root):
        self.source = root / "src"
        self.directory = root / "bin/assets/grafs_aga"
        globals_source = (self.source / "swos_globals.c").read_text(encoding="utf-8")
        palette = re.search(r"_menuPalette\[256\]\s*=\s*\{(.*?)\}", globals_source, re.S)[1]
        self.palette = [bytes([((int(c, 16) >> shift) & 15) * 17 for shift in (8, 4, 0)] + [255])
                        for c in re.findall(r"0x[0-9A-Fa-f]+", palette)]
        frame = re.search(r"_outerFrameColorsTable\[32\]\s*=\s*\{(.*?)\}", globals_source, re.S)[1]
        self.frame = [int(n) for n in re.findall(r"\d+", frame)]
        conv = globals_source.split("CharTable _smallCharsTable = {", 1)[1].split("};", 1)[0]
        conv = re.sub(r"/\*.*?\*/", "", conv, flags=re.S).split("{", 1)[1]
        self.conversion = [int(n) for n in re.findall(r"\d+", conv)]
        self.extensions = {int(ch): (int(small), int(big)) for ch, small, big in
                           re.findall(r"SB\((\d+),\s*(\d+),\s*(\d+)\)",
                                      (self.source / "font_ext_conv.inc").read_text())}
        self.sprites = {}
        for file in ("intro_menu_image_script_cmds.inc", "font_ext_script.inc"):
            self.read_script(file, ["CHARSET"], loaded=True)
        self.read_script("menu_bg_image_script_cmds.inc", ["MENUS", "MENUS2"])
        self.strings = {}
        for file in ("swos_amiga_strings.c", "strings_data.c"):
            source = (self.source / file).read_text(encoding="utf-8")
            for name, value in re.findall(r'\b(\w+)\s*\[\]\s*=\s*("(?:[^"\\]|\\.)*")\s*;', source):
                try:
                    self.strings[name] = ast.literal_eval(value)
                except (SyntaxError, ValueError):
                    continue

    @lru_cache(maxsize=12)
    def bank(self, name):
        background = name.startswith("MENUBG")
        data = rnc_unpack((self.directory / (name + ".RAW")).read_bytes())
        return planar(data, 352 if background else 320, 272 if background else 256)

    def read_script(self, file, banks, loaded=False):
        stream = iter(words(self.source / file))
        bank = iter(banks)
        sheet = next(bank) if loaded else None
        for command in stream:
            if command == 0xFFFF:
                break
            kind = command >> 12
            if kind == 7:
                next(stream)
                next(stream)
                sheet = next(bank)
                continue
            if kind in (1, 2, 3, 5, 10):
                x, y = next(stream), next(stream)
            elif kind in (12, 13, 14):
                x, y = divmod(next(stream), 256)
            else:
                raise ValueError(f"Unsupported image opcode {command:#x} in {file}")
            width, height = divmod(next(stream), 256)
            if kind in (2, 3, 10, 13, 14):
                next(stream)
            if kind in (3, 14):
                next(stream)
            self.sprites[command & 4095] = tuple(row[x:x + width] for row in self.bank(sheet)[y:y + height])

    def color(self, index):
        return "#" + self.palette[index][:3].hex()

    @lru_cache(maxsize=12)
    def backdrop(self, width, height, alternate=False):
        sheet = self.bank("MENUBG2" if alternate else "MENUBG")
        source_width, source_height = 336, 272
        scale, span = (height, source_height) if height * source_width > width * source_height else (width, source_width)
        left = (source_width * scale - width * span) // 2
        top = (source_height * scale - height * span) // 2
        cols = [(left + x * span) // scale for x in range(width)]
        return png([b"".join(self.palette[sheet[(top + y * span) // scale][x]] for x in cols)
                    for y in range(height)])

    @lru_cache(maxsize=512)
    def sprite(self, index, sx=100, sy=100):
        rows = self.sprites.get(index)
        if not rows or not rows[0]:
            return None
        width, height = len(rows[0]), len(rows)
        w, h = (width * sx + 50) // 100, (height * sy + 50) // 100
        if not w or not h:
            return None
        pixels = ([rows[y * height // h][x * width // w] for x in range(w)] for y in range(h))
        return png([b"".join(self.palette[p] if p else b"\0" * 4 for p in row) for row in pixels])

    @lru_cache(maxsize=1024)
    def text(self, text, big, color, scale=100):
        native_height = 8 if big else 6
        height = (native_height * scale + 50) // 100
        pixels = [bytearray() for _ in range(height)]
        for char in text.encode("cp1252", errors="replace"):
            code = char - 32
            if char == 32:
                glyph = (bytes(4 if big else 3),) * native_height
            else:
                if not 0 <= code < len(self.conversion):
                    code = ord("?") - 32
                index = self.extensions.get(code, (self.conversion[code], self.conversion[code] + 57))[big]
                glyph = self.sprites[index]
            width = len(glyph[0])
            scaled_width = (width * scale + 50) // 100
            for y, row in enumerate(pixels):
                source_y = y * native_height // height
                source = glyph[source_y] if source_y < len(glyph) else bytes(width)
                row.extend(source[x * width // scaled_width] for x in range(scaled_width))
        return png([b"".join(self.palette[color] if p & 2 else self.palette[8] if p & 8 else b"\0" * 4
                            for p in row) for row in pixels]) if pixels[0] else None
