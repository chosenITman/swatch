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
