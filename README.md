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

### How it works

The files that depend on the settings are templates (`*.tmpl`, next to the
file they produce). `render.py` replaces each `{{ expression }}` in them, for
example `{{ px(2) }}` (2 art pixels in screen pixels) or `{{ c.accent.hex }}`.
The variables are documented at the top of [`render.py`](render.py). The
generated files are git-ignored.

## Credits

- Font: MonocraftFive is a modified version of
  [Monocraft](https://github.com/IdreesInc/Monocraft) by Idrees Hassan, under the
  SIL Open Font License 1.1 (see [`LICENSE-MonocraftFive.txt`](LICENSE-MonocraftFive.txt)).
- Brasscons redraws the icons of third-party applications in pixel art. The
  logos belong to their respective owners.

## License

MIT, see [`LICENSE`](LICENSE). The font is under the OFL (see above).
