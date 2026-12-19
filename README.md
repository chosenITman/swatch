# Swatch

Scroll through all of your Omarchy themes and backdrops from the keyboard, then press **Enter** to keep the one you like and exit.

![Swatch](screenshot.png)

## What it does

- Loads every installed Omarchy theme (stock themes, custom themes in `~/.config/omarchy/themes`, and extra user backdrops in `~/.config/omarchy/backgrounds/<theme>`) into one continuous strip.
- Starts right on your currently active theme and backdrop.
- Pressing **←** or **→** moves smoothly through each backdrop of a theme and seamlessly into the previous or next theme.
- Live desktop preview updates Omarchy as you browse (debounced so rapid arrow presses stay snappy), and **Esc** or **Q** restores your starting theme and backdrop if you cancel.
- Press **Space** to switch between live desktop preview and in-app preview only.
- Plays looping video backdrops (`.mp4`, `.webm`, etc.) right inside the preview window, loading `QtMultimedia` lazily on the first video so startup stays instant.
- Follows the Omarchy theme, Hyprland corner rounding, and display language live.

## Shortcuts

| Key | Action |
| --- | --- |
| `←` / `→` | Previous or next backdrop and theme |
| `↑` / `↓` (or `PgUp` / `PgDn`) | Previous or next theme |
| `Enter` | Keep the current theme and backdrop, then exit |
| `Space` | Toggle live desktop preview on or off |
| `Home` | Jump back to the starting theme and backdrop |
| `R` | Reload themes from disk |
| `?` | Show or hide the shortcuts overlay |
| `Esc` / `Q` | Cancel, restore previous theme if changed, and exit |

## Building and testing

```bash
bin/build
bin/test
cmake --install build --prefix ~/.local
```

## Packaging (`omarchy-pkgs`)

The Arch `PKGBUILD` lives in `omacom/omarchy-pkgs` under `pkgbuilds/swatch/`, not in this repo. Runtime dependencies to include in `depends`:

```bash
depends=('ffmpeg' 'hicolor-icon-theme' 'qt6-base' 'qt6-declarative' 'qt6-multimedia' 'qt6-svg' 'qt6-wayland')
makedepends=('cmake' 'gcc' 'make')
```

- `ffmpeg` extracts cached poster frames for video backdrops.
- `qt6-multimedia` plays looping video backdrops lazily inside the preview window.
- Once installed from a package, remove any local `~/.local` copy with `xargs rm < build/install_manifest.txt` so it doesn't shadow the packaged `.desktop` entry.

