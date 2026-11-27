#!/usr/bin/env python3
"""Renders the Brassland configs from brassland.toml.

Every `<name>.tmpl` file in the package is rendered to `<name>` (same
folder). Inside a template, `{{ expression }}` is replaced with the result
of the Python expression. Available names:

  gui, fscale          scale.gui and scale.font
  font                 [font] section       -> font.family, font.size, ...
  c                    [colors] section     -> c.accent.hex, c.bg.alpha(0.5).hypr
  t                    [terminal] section   -> t.color9
  op                   [opacity] section
  win                  [windows] section
  cava, ff             [cava] and [fastfetch] sections
  px(n)                n art pixels -> screen pixels (integer)
  fpx(n=font.size)     n font pixels -> screen pixels
  fpt(n=font.size)     n font pixels -> points (for kitty, rofi, gtk)
  lua(x)               Python value -> Lua literal

Color formats: .hex "#rrggbb", .hexa "#rrggbbaa", .raw "rrggbb",
.hypr "rgba(rrggbbaa)", .css "rgba(r, g, b, a)"; .alpha(a) changes the alpha.

If brassland.local.toml exists (not tracked by git), its values override
brassland.toml: put your personal settings there.

The generated files are listed in .gitignore, inside the block this script
manages; the rest of .gitignore is left alone.
"""
import math
import re
import sys
import tomllib
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent
CONFIG = ROOT / "brassland.toml"
LOCAL = ROOT / "brassland.local.toml"
GITIGNORE = ROOT / ".gitignore"
BEGIN, END = "# >>> render.py: files generated from the *.tmpl templates", "# <<< render.py"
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


def section(d: dict, colors: bool = False) -> SimpleNamespace:
    return SimpleNamespace(**{k: Color(v) if colors else v for k, v in d.items()})


def namespace(cfg: dict) -> dict:
    gui = cfg["scale"]["gui"]
    fscale = cfg["scale"]["font"]
    font = section(cfg["font"])

    def snap(x):  # round to the nearest screen pixel (0.5 -> up)
        return int(math.floor(x + 0.5))

    return {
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
        "lua": lua,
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
    ns = namespace(load_config())

    outputs = []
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

    write_gitignore(outputs)


if __name__ == "__main__":
    sys.exit(main())
