# Swatch

Scroll through all of your Omarchy themes and backdrops from the keyboard, then press **Enter** to keep the one you like and exit.

![Swatch](screenshot.png)

![Swatch all-themes grid](screenshot-grid.png)

## What it does

- Loads every installed Omarchy theme (stock themes in `/usr/share/omarchy/themes`, custom themes and overlays in `~/.config/omarchy/themes`, and extra user backdrops in `~/.config/omarchy/backgrounds/<theme>`) into one continuous strip, respecting `omarchy-theme-available`.
- Starts right on your currently active theme and backdrop.
- Pressing **←** or **→** (or scrolling with the mouse wheel / clicking the filmstrip) moves smoothly through each backdrop of a theme and seamlessly into the previous or next theme, wrapping around continuously.
- Press **G** (or click the **Themes** pill) to open a full thumbnail grid of every installed theme with its preview image, name, and color swatches, then click or press **Enter** to jump straight to any theme.
- Live desktop preview updates Omarchy as you browse (`omarchy-theme-set` and `omarchy-theme-bg-set`, debounced off the UI thread so rapid arrow presses stay snappy), and **Esc** or **Q** restores your starting theme and backdrop if you cancel.
- Press **Space** to toggle between live desktop preview and in-app preview only.
- Plays companion video backdrops right inside the preview window — standalone video files (`.mp4`, `.webm`, etc.), Omarchy's one-shot `backgrounds/intros/<stem>.<ext>` transitions, and `backgrounds/loops/<stem>.<ext>` loops paired with static `.webp` wallpapers:
  - When a backdrop ships both an intro and a loop, Swatch plays the intro once first and then hands off seamlessly into the loop (pre-transcoding the loop proxy while the intro plays).
  - Locks navigation until the current video finishes at least one full playthrough (with a progress bar and countdown in the badge), caps looping videos at 4 loops per backdrop/theme, and resets cleanly when moving to another theme.
  - Loads `QtMultimedia` lazily on the first video so startup stays instant.
  - Extracts cached poster frames (`~/.cache/swatch/thumbs/`) and transcodes lightweight cached 960p H.264 preview proxies (`~/.cache/swatch/thumbs/proxies/`) in the background via `ffmpeg`, keeping 4K videos smooth even on systems without hardware video decode.
- Matches Omarchy's slanted center-wipe backdrop reveal by default, and lets you press **T** (or click the reveal pill) to cycle between **Wipe**, **Fade**, **Slide**, **Zoom**, and **Instant**.
- Follows the Omarchy theme, Hyprland corner rounding (`theme.radius`), and display language live (includes English, Danish, and Arabic RTL translations).

## Shortcuts

| Key | Action |
| --- | --- |
| `←` / `→` | Previous or next backdrop and theme |
| `↑` / `↓` (or `PgUp` / `PgDn`) | Next or previous theme |
| `G` | Show or hide the all-themes thumbnail grid |
| `Enter` | Keep the current theme and backdrop, then exit |
| `Space` | Toggle live desktop preview on or off |
| `T` | Cycle backdrop reveal effect (Wipe, Fade, Slide, Zoom, Instant) |
| `Home` | Jump back to the starting theme and backdrop |
| `R` | Reload themes from disk |
| `?` | Show or hide the shortcuts overlay |
| `Esc` / `Q` | Cancel, restore previous theme if changed, and exit |

## Building and testing

```bash
bin/build
bin/test -V
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
cmake --install build --prefix ~/.local
```

## Packaging (`omarchy-pkgs`)

The Arch `PKGBUILD` lives in `omacom/omarchy-pkgs` under `pkgbuilds/swatch/`, not in this repo. Runtime and build dependencies:

```bash
depends=('ffmpeg' 'hicolor-icon-theme' 'qt6-base' 'qt6-declarative' 'qt6-multimedia' 'qt6-svg' 'qt6-wayland')
makedepends=('cmake' 'gcc' 'make')
```

- `ffmpeg` extracts cached poster frames and generates cached 960p preview proxies for high-resolution looping video backdrops.
- `qt6-multimedia` plays looping video backdrops lazily inside the preview window.
- Once installed from a package, remove any local `~/.local` copy with `xargs rm < build/install_manifest.txt` so it doesn't shadow the packaged `.desktop` entry.
