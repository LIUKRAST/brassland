# Brassland

![Brassland](docs/display.png)

Inspired from [Brassworks](https://brassworks.opnsoc.org/)'s main menu screen (unless they changed it)

Based on minecraft GUI, this is a pixel-art rice for Hyprland. Everything is meant to be pixel-perfect, and should work fine on any screen, but if you find any issues, feel free to report them here!

For the rice to be 100% working as intended:
- The font size must be half the gui size or smaller
- Your screen must be divisible by the gui size (e.g. 1080 divided by 4 is ok!)

Brassland was built with these programs. It is still in beta, but feel free to let me know if anything is not working.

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

### Icons
Brasscons includes a lot of pixel art icons, drawn by me. Not every program is supported, so here is the list. Feel free to ask for a new icon through an issue:

- ArtCraft Launcher
- Blackmagic RAW Player
- Blackmagic RAW Speed Test
- Blockbench
- Brassworks Launcher
- ChiPass
- CLion
- CMake
- Code - OSS
- DaVinci Control Panels Setup
- DaVinci Resolve
- Dolphin
- Fluxer
- FontForge
- GridCraft
- Hardware Locality (lstopo)
- Horizon
- IntelliJ IDEA
- JetBrains Toolbox
- kitty
- Kvantum Manager
- Linux
- OBS Studio
- OpenJDK Java
- Passwords and Keys (Seahorse)
- PdfCraft
- pgAdmin 4
- PhotoCraft
- qpwgraph
- Qt V4L2 test utility
- Qt V4L2 video capture utility
- Qt5 Settings
- Rofi
- RustRover
- Steam
- Telegram
- Thunar
- VectorCraft
- Vesktop
- Visual Studio Code
- WaveSink
- WebStorm
- WordCraft
- Zen Browser

Steam games:

- Aseprite
- Counter-Strike 2
- Five Nights at Freddy's: Secret of the Mimic
- Geometry Dash
- Overcooked
- R.E.P.O.

Brasscons also includes icons in the tray, which are 7x7. These tray icons are currently supported:

- Steam
- Vesktop
- WaveSink
- ytm-rs (YouTube Music client, used by the music controls)

### Music controls

On the left of the bar, after the audio visualizer, `brassmusic` shows a seek
bar you can drag, previous / play-pause / next, a button that opens the
player and "artist - title", cut to `music.title_length` characters.

It works with any player that supports MPRIS (`playerctl -l` lists the open
ones). With `player = "auto"` it follows the last player that played; set it
to one MPRIS name to follow only that one. When no player is open, only the
open button is shown, and it starts the `default` player.

The open button brings the player window back: through MPRIS when the player
supports it, otherwise through the player's tray icon (or its tray menu entry
"Open ...") or its window. Players listed in `[music.apps]` get their own
icon on the button and are hidden from the tray on the right:

```toml
[music.apps]
SimpMusic = { icon = "simpmusic", tray = "SimpMusic", launch = "gtk-launch com-maxrave-simpmusic-MainKt" }
```

`icon` is a 7x7 icon in `tray/`, `tray` is the text that identifies its tray
icon, `launch` the command that starts it. If a player does not tell its song
length, the seek bar stays grey and cannot be dragged.

It is a small Waybar module in C (`waybar-music/`), built by `install.sh`;
after changing it, run `make -C waybar-music` and restart waybar.

Its icons are drawn like the tray ones, 7x7 at one screen pixel per pixel and
scaled by `scale.font`: `music/prev.png`, `play.png`, `pause.png`, `next.png`,
`music/knob.png` for the seek bar handle (any width, up to 7 tall) and
`music/app.png` for the open button of players without their own icon. Any
of them can have a `<name>_hover.png` shown under the mouse.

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

## License

MIT, see [`LICENSE`](LICENSE). The font is under the OFL (see above).
