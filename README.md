# Brassland

A pixel-art rice for Hyprland. Everything sits on one grid of chunky
"art pixels": stair-stepped window corners, a pixel title bar on floating
windows, a pixel font, a pixel icon theme.

<!-- TODO: screenshot -->

| Part        | Program                                                        |
|-------------|----------------------------------------------------------------|
| Compositor  | [Hyprland](https://hypr.land) ≥ 0.57 (Lua config)              |
| Windows     | [brass-windows](https://github.com/LiukRast/brass-windows) plugin |
| Bar         | waybar + cava                                                  |
| Launcher    | rofi                                                           |
| Terminal    | kitty + fish + starship, eza, fastfetch                        |
| Wallpaper   | hyprpaper                                                      |
| Font        | MonocraftFive (included)                                       |
| Icons       | Brasscons (included)                                           |

## Install

```sh
git clone https://github.com/LiukRast/brassland ~/.brassland
cd ~/.brassland
./install.sh
```

`install.sh` will:

1. check the dependencies listed in [`packages.txt`](packages.txt);
2. render the configs from `brassland.toml` (see below);
3. move any existing file that would be overwritten to `~/.brassland-backup/`;
4. symlink everything into `~` with [GNU stow](https://www.gnu.org/software/stow/).

Then:

- add `require("init")` at the top of `~/.config/hypr/hyprland.lua`.
  Brassland only sets the look (gaps, animations, plugin, wallpaper): your
  keybinds, monitors and input settings stay in your own `hyprland.lua`.
- install the window plugin. hyprpm builds it for your Hyprland version:

  ```sh
  hyprpm update
  hyprpm add https://github.com/LiukRast/brass-windows
  hyprpm enable brasswindows
  ```

To remove it: `./install.sh --uninstall`. Your old files are still in
`~/.brassland-backup/`.

## Configuration

All the settings are in **[`brassland.toml`](brassland.toml)**. After changing
it, run `./render.py` and reload (`hyprctl reload`, restart waybar and kitty).

```toml
[scale]
gui  = 4   # 1 art pixel = 4×4 screen pixels
font = 2   # 1 font pixel = 2×2 screen pixels

[colors]
accent = "#ff9e64"
...
```

- **`scale.gui`** scales the whole UI: window corners and outline, gaps, bar,
  launcher. `1` = one art pixel per screen pixel.
- **`scale.font`** scales the text the same way, independently of the UI.
- **`[colors]`**, **`[opacity]`**, **`[terminal]`**: the palette used by every program.
- **`[windows]`**: corner shape, outline, title bar, float-everything mode.

For your own tweaks, create `brassland.local.toml`. It is not tracked by git
and overrides `brassland.toml`, so `git pull` never conflicts with it:

```toml
[cava]
source = "my_sink.monitor"   # see: pactl list short sinks
```

### Tray icons

Apps in the tray can show a pixel-art icon of your own instead of theirs.
Draw it in `tray/<name>.png` at one screen pixel per pixel, `tray.size`
pixels square (7 by default), and map the app's ID to it in `[tray.icons]`.
The icons sit next to text, so `render.py` scales them by `scale.font`, like
the font, without smoothing. New icons need `switch-rice` (or `stow -R`) to be linked into `~`.

To list the IDs of the apps in the tray right now:

```sh
busctl --user get-property org.kde.StatusNotifierWatcher /StatusNotifierWatcher \
  org.kde.StatusNotifierWatcher RegisteredStatusNotifierItems | grep -o '"[^"]*"' |
  tr -d '"' | while read -r item; do
    svc=${item%%/*}; path=/${item#*/}; [ "$path" = "/$svc" ] && path=/StatusNotifierItem
    busctl --user get-property "$svc" "$path" org.kde.StatusNotifierItem Id
  done
```

### Music controls

On the left of the bar, after the audio visualizer, `brassmusic` shows a seek
bar you can drag, previous / play-pause / next, a button that opens the
player (or starts it, when it is not running) and "artist - title", cut
to `music.title_length` characters. It follows one MPRIS player,
set in `[music]` (`playerctl -l` lists them); while that player is closed,
only the open button is shown.

It is a small Waybar module in C (`waybar-music/`), built by `install.sh`;
after changing it, run `make -C waybar-music` and restart waybar.

Its icons are drawn like the tray ones, 7x7 at one screen pixel per pixel and
scaled by `scale.font`: `music/prev.png`, `play.png`, `pause.png`, `next.png`,
and `music/knob.png` for the seek bar handle (any width, up to 7 tall). Any of
them can have a `<name>_hover.png` shown under the mouse. The open button
uses the tray icon named by `music.app_icon`.

### How it works

The files that depend on the settings are templates (`*.tmpl`, next to the
file they produce). `render.py` replaces each `{{ expression }}` in them, for
example `{{ px(2) }}` (2 art pixels in screen pixels) or `{{ c.accent.hex }}`.
The generated files are git-ignored. Available names:

| Name | Value |
|---|---|
| `gui`, `fscale` | `scale.gui` and `scale.font` |
| `font` | `[font]` section: `font.family`, `font.size`, ... |
| `c` | `[colors]` section: `c.accent.hex`, `c.bg.alpha(0.5).hypr` |
| `t` | `[terminal]` section: `t.color9` |
| `op`, `win`, `cava`, `ff`, `tray`, `music` | `[opacity]`, `[windows]`, `[cava]`, `[fastfetch]`, `[tray]`, `[music]` |
| `px(n)` | n art pixels in screen pixels (integer) |
| `fpx(n=font.size)` | n font pixels in screen pixels |
| `fpt(n=font.size)` | n font pixels in points (kitty, rofi, gtk) |
| `strip_top(h)` | y, from the top of the bar, of a strip h screen pixels tall, centered like the text |
| `lua(x)`, `json(x)` | a Python value as a Lua or JSON literal |
| `tray_icons` | `[tray.icons]` as app ID -> path of the scaled icon |
| `music_icons` | folder of the scaled music icons |
| `home` | your home folder |

Color formats: `.hex` `#rrggbb`, `.hexa` `#rrggbbaa`, `.raw` `rrggbb`,
`.hypr` `rgba(rrggbbaa)`, `.css` `rgba(r, g, b, a)`; `.alpha(a)` changes the
alpha.

## Credits

- Font: MonocraftFive is a modified version of
  [Monocraft](https://github.com/IdreesInc/Monocraft) by Idrees Hassan, under the
  SIL Open Font License 1.1 (see [`LICENSE-MonocraftFive.txt`](LICENSE-MonocraftFive.txt)).
- Brasscons redraws the icons of third-party applications in pixel art. The
  logos belong to their respective owners.

## License

MIT, see [`LICENSE`](LICENSE). The font is under the OFL (see above).
