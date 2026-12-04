#!/usr/bin/env python3
import json
import math
import re
import struct
import sys
import tomllib
import zlib
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent
CONFIG = ROOT / "brassland.toml"
LOCAL = ROOT / "brassland.local.toml"
GITIGNORE = ROOT / ".gitignore"
BEGIN, END = "# >>> render.py: files generated from the *.tmpl templates", "# <<< render.py"
ICON_DIRS = ("tray", "music")
ICON_OUT = ROOT / ".config/waybar"
ICON_LINK = Path.home() / ".config/waybar"
PLACEHOLDER = re.compile(r"\{\{\s*(.+?)\s*\}\}")


class Color:
    def __init__(self, value: str, a: float | None = None):
        h = value.lstrip("#")
        if len(h) not in (6, 8):
            raise ValueError(f"invalid color: {value!r}")
        self.r, self.g, self.b = (int(h[i:i + 2], 16) for i in (0, 2, 4))
        self.a = a if a is not None else (int(h[6:8], 16) / 255 if len(h) == 8 else 1.0)

    def alpha(self, a: float) -> "Color":
        return Color(self.raw, a)

    @property
    def raw(self):
        return f"{self.r:02x}{self.g:02x}{self.b:02x}"

    @property
    def a8(self):
        return f"{round(self.a * 255):02x}"

    @property
    def hex(self):
        return "#" + self.raw

    @property
    def hexa(self):
        return "#" + self.raw + self.a8

    @property
    def hypr(self):
        return f"rgba({self.raw}{self.a8})"

    @property
    def css(self):
        return f"rgba({self.r}, {self.g}, {self.b}, {fmt(self.a)})"

    def __str__(self):
        return self.hex if self.a == 1 else self.hexa


def fmt(x) -> str:
    if isinstance(x, bool):
        return str(x).lower()
    if isinstance(x, (int, float)):
        if abs(x - round(x)) < 1e-9:
            return str(int(round(x)))
        return f"{x:.4f}".rstrip("0").rstrip(".")
    return str(x)


def lua(x) -> str:
    if isinstance(x, bool):
        return "true" if x else "false"
    if isinstance(x, (int, float)):
        return fmt(x)
    if isinstance(x, Color):
        return f'"{x.hypr}"'
    return '"' + str(x).replace("\\", "\\\\").replace('"', '\\"') + '"'


def read_png(path: Path) -> tuple[int, int, list[list[bytes]]]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"{path}: not a PNG")
    pos, idat, plte, trns = 8, b"", b"", b""
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            plte = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if interlace:
        raise SystemExit(f"{path}: interlaced PNGs are not supported")
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, ch * depth // 8)
    stride = (w * ch * depth + 7) // 8
    raw = zlib.decompress(idat)
    prev, rows = bytearray(stride), []
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        if depth == 16:
            s = list(line[::2])
        elif depth < 8:
            mask = (1 << depth) - 1
            s = [(line[k * depth // 8] >> (8 - depth - k * depth % 8)) & mask for k in range(w * ch)]
        else:
            s = list(line)
        row = []
        for x in range(w):
            v = s[x * ch:(x + 1) * ch]
            shift = 8 if depth == 16 else 0
            if ctype == 3:
                px = plte[3 * v[0]:3 * v[0] + 3] + bytes([trns[v[0]] if v[0] < len(trns) else 255])
            elif ctype in (0, 4):
                g = v[0] * 255 // ((1 << min(depth, 8)) - 1)
                alpha = v[1] if ctype == 4 else 0 if trns and v[0] == int.from_bytes(trns[:2], "big") >> shift else 255
                px = bytes([g, g, g, alpha])
            elif ctype == 2:
                key = trns and tuple(int.from_bytes(trns[i:i + 2], "big") >> shift for i in (0, 2, 4))
                px = bytes(v) + bytes([0 if key == tuple(v) else 255])
            else:
                px = bytes(v)
            row.append(px)
        rows.append(row)
    return w, h, rows


def write_png(path: Path, w: int, h: int, rows: list[list[bytes]]):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    raw = b"".join(b"\0" + b"".join(row) for row in rows)
    path.write_bytes(b"\x89PNG\r\n\x1a\n"
                     + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def scale_icons(name: str, k: int) -> tuple[list[Path], set[str]]:
    src_dir, out_dir = ROOT / name, ICON_OUT / name
    out_dir.mkdir(parents=True, exist_ok=True)
    sources = {p.stem: p for p in sorted(src_dir.glob("*.png"))} if src_dir.is_dir() else {}
    for old in out_dir.glob("*.png"):
        if old.stem not in sources:
            old.unlink()
    outputs = []
    for src in sources.values():
        w, h, rows = read_png(src)
        out = out_dir / src.name
        tmp = out.with_suffix(".tmp")
        big = [[px for px in row for _ in range(k)] for row in rows for _ in range(k)]
        write_png(tmp, w * k, h * k, big)
        if out.exists() and out.read_bytes() == tmp.read_bytes():
            tmp.unlink()
        else:
            tmp.replace(out)
            print(f"  wrote {out.relative_to(ROOT)}")
        outputs.append(out.relative_to(ROOT))
    return outputs, set(sources)


def build_icons(cfg: dict) -> tuple[list[Path], dict, dict, list]:
    k = cfg["scale"]["font"]
    if k != int(k):
        raise SystemExit("the icons need an integer scale.font")
    outputs, names = [], {}
    for d in ICON_DIRS:
        out, names[d] = scale_icons(d, int(k))
        outputs += out
    icons = {}
    for app, name in cfg.get("tray", {}).get("icons", {}).items():
        if name is False:
            icons[app] = False
        elif name in names["tray"]:
            icons[app] = str(ICON_LINK / "tray" / f"{name}.png")
        else:
            print(f"  tray: tray/{name}.png not found, {app!r} keeps its own icon")
    music = cfg.get("music", {})
    for name in ("prev", "play", "pause", "next", "knob", "app"):
        if name not in names["music"]:
            print(f"  music: music/{name}.png not found")
    apps = music.get("apps", {})
    tray_png = lambda name: str(ICON_LINK / "tray" / f"{name}.png")
    music_cfg = {"player": music.get("player", "auto"),
                 "fallback-icon": str(ICON_LINK / "music" / "app.png")}
    hidden = []
    for player, app in apps.items():
        if app.get("icon"):
            if app["icon"] not in names["tray"]:
                print(f"  music: tray/{app['icon']}.png not found, {player} uses music/app.png")
            music_cfg[f"app-icon:{player}"] = tray_png(app["icon"])
        if app.get("tray"):
            hidden.append(app["tray"])
    default = apps.get(music.get("default", ""), {})
    if default.get("launch"):
        music_cfg["launch"] = default["launch"]
    music_cfg["launch-icon"] = tray_png(default["icon"]) if default.get("icon") else music_cfg["fallback-icon"]
    return outputs, icons, music_cfg, hidden


def section(d: dict, colors: bool = False) -> SimpleNamespace:
    return SimpleNamespace(**{k: Color(v) if colors else v for k, v in d.items()})


def namespace(cfg: dict, tray_icons: dict, music_cfg: dict, tray_hidden: list) -> dict:
    gui = cfg["scale"]["gui"]
    fscale = cfg["scale"]["font"]
    font = section(cfg["font"])

    def snap(x):
        return int(math.floor(x + 0.5))

    def strip_top(h):
        band = snap(8 * gui)
        return (band - h) // 2 if (band - h) % 2 == 0 else (snap(9 * gui) - h) // 2

    return {
        "strip_top": strip_top,
        "gui": gui,
        "fscale": fscale,
        "font": font,
        "c": section(cfg["colors"], colors=True),
        "t": section(cfg["terminal"], colors=True),
        "op": section(cfg["opacity"]),
        "win": section(cfg["windows"]),
        "cava": section(cfg["cava"]),
        "ff": section(cfg["fastfetch"]),
        "px": lambda n: snap(n * gui),
        "fpx": lambda n=None: snap((font.size if n is None else n) * fscale),
        "fpt": lambda n=None: (font.size if n is None else n) * fscale * 0.75,
        "tray": section(cfg.get("tray", {})),
        "tray_icons": tray_icons,
        "music": section(cfg.get("music", {})),
        "music_icons": str(ICON_LINK / "music"),
        "music_cfg": music_cfg,
        "tray_hidden": tray_hidden,
        "home": str(Path.home()),
        "lua": lua,
        "json": lambda x: json.dumps(x, ensure_ascii=False),
        "fmt": fmt,
        "round": round, "min": min, "max": max, "int": int,
    }


def render(text: str, ns: dict, where: Path) -> str:
    def sub(m):
        try:
            return fmt(eval(m.group(1), {"__builtins__": {}}, ns))
        except Exception as e:
            raise SystemExit(f"{where}: error in {{{{ {m.group(1)} }}}}: {e}")
    return PLACEHOLDER.sub(sub, text)


def merge(base: dict, over: dict) -> dict:
    for k, v in over.items():
        base[k] = merge(base.get(k, {}), v) if isinstance(v, dict) else v
    return base


def load_config() -> dict:
    with CONFIG.open("rb") as f:
        cfg = tomllib.load(f)
    if LOCAL.exists():
        with LOCAL.open("rb") as f:
            merge(cfg, tomllib.load(f))
    return cfg


def write_gitignore(outputs):
    old = GITIGNORE.read_text() if GITIGNORE.exists() else ""
    if BEGIN in old and END in old:
        before, rest = old.split(BEGIN, 1)
        after = rest.split(END, 1)[1].lstrip("\n")
    else:
        before, after = old, ""
    block = BEGIN + "\n" + "".join(f"/{p}\n" for p in outputs) + END + "\n"
    before = before.rstrip("\n") + "\n\n" if before.strip() else ""
    GITIGNORE.write_text(before + block + ("\n" + after if after else ""))


def main():
    cfg = load_config()
    outputs, tray_icons, music_cfg, tray_hidden = build_icons(cfg)
    ns = namespace(cfg, tray_icons, music_cfg, tray_hidden)

    for tmpl in sorted(ROOT.rglob("*.tmpl")):
        if ".git" in tmpl.relative_to(ROOT).parts:
            continue
        out = tmpl.with_suffix("")
        text = render(tmpl.read_text(), ns, tmpl.relative_to(ROOT))
        if out.is_symlink():
            raise SystemExit(f"{out} is a symlink, not overwriting it")
        if not out.exists() or out.read_text() != text:
            out.write_text(text)
            print(f"  wrote {out.relative_to(ROOT)}")
        out.chmod(tmpl.stat().st_mode & 0o777)
        outputs.append(out.relative_to(ROOT))

    write_gitignore(sorted(outputs))


if __name__ == "__main__":
    sys.exit(main())
