# Swatch — Publishing & Continuation Checklist

Use this checklist to pick up right where we left off once you're back on your home network.

## Current Status (2026-12-18)

- **Swatch app:** Built, installed locally (`~/.local/bin/swatch` + launcher `.desktop` entry), 23/23 tests passing (`bin/test -V`), `qmllint` clean, pushed to Forgejo (`ssh://git@truenas-scale:30143/andrew/swatch.git`, branch `main`).
- **Laptop dual-GPU VA-API fix:** Added `/etc/mkinitcpio.conf.d/00-intel.conf` (`MODULES+=(i915)`) and rebuilt UKI + `/boot/limine.conf` via `limine-mkinitcpio`. **Needs a reboot** to take effect.
- **GitHub CLI (`gh`):** Installed (`github-cli 2.106.0`). Not yet logged in (GitHub `/signup` temporarily restricted the remote network IP).
- **Upstream Omarchy bug report:** Drafted and saved in [omarchy-dual-gpu-bug-report.md](omarchy-dual-gpu-bug-report.md). Not yet submitted.

---

## 1. Verify the Dual-GPU Fix After Reboot

After rebooting the laptop, confirm that Intel UHD Graphics now owns `/dev/dri/renderD128` and default VA-API works:

```bash
ls -la /dev/dri/by-path/
```

Expected:
- `pci-0000:00:02.0-render -> ../renderD128` (Intel UHD Graphics)
- `pci-0000:3c:00.0-render -> ../renderD129` (NVIDIA MX250)

Then verify default FFmpeg VA-API without specifying `-hwaccel_device`:

```bash
ffmpeg -hwaccel vaapi -i /usr/share/omarchy/themes/catppuccin/backgrounds/loops/1-totoro.mp4 -t 2 -f null -
```

---

## 2. Create GitHub Account & Log In `gh`

1. Create a free account at https://github.com/signup.
2. Authenticate the installed `gh` CLI:
   ```bash
   gh auth login
   ```
   Choose **GitHub.com → HTTPS → Yes (authenticate Git) → Login with a web browser**.
3. Verify:
   ```bash
   gh auth status
   ```

---

## 3. Submit the Upstream Omarchy Bug Report

See [omarchy-dual-gpu-bug-report.md](omarchy-dual-gpu-bug-report.md) for the exact title and body.

1. Search `omacom/omarchy` for duplicates (including closed issues):
   ```bash
   gh search issues --repo omacom/omarchy "renderD128"
   gh search issues --repo omacom/omarchy "nvidia.conf i915"
   ```
2. If no duplicate exists, file the issue via `gh issue create --repo omacom/omarchy` (or paste into https://github.com/omacom/omarchy/issues/new). If you verified Step 1 after rebooting, you can also note that the fix was confirmed post-reboot.

---

## 4. Publish Swatch to GitHub & `omacom/omarchy-pkgs`

When you're ready to share Swatch publicly:

### 4a. Push to a public GitHub repo and tag `v0.1.0`

*(Optional: before tagging `v0.1.0` publicly, decide whether you want to keep or remove the personal checklist/draft notes in `docs/`.)*

```bash
cd ~/Work/swatch
gh repo create swatch --public --source=. --remote=github --push
git tag v0.1.0
git push github v0.1.0
gh release create v0.1.0 --title "Swatch v0.1.0" --notes "Initial release of Swatch, a keyboard-first theme and backdrop scroller for Omarchy."
```

### 4b. Share in Omarchy Discussions

Post an introduction with `screenshot.png` and your GitHub repo link at:
- https://github.com/omacom/omarchy/discussions/categories/suggestions
- (Optional) Discord: https://omarchy.org/discord

### 4c. Submit a Packaging PR to `omacom/omarchy-pkgs`

Fork and clone `omacom/omarchy-pkgs`, then add `pkgbuilds/swatch/PKGBUILD` and `pkgbuilds/swatch/.omarchy/package.json`:

**`pkgbuilds/swatch/PKGBUILD`** (replace `<your-github-user>` and run `updpkgsums` after tagging `v0.1.0`):

```bash
pkgname=swatch
pkgver=0.1.0
pkgrel=1
pkgdesc='Scroll through Omarchy themes and backdrops'
arch=('x86_64' 'aarch64')
url='https://github.com/<your-github-user>/swatch'
license=('MIT')
options=('!debug')
depends=('ffmpeg' 'hicolor-icon-theme' 'qt6-base' 'qt6-declarative' 'qt6-multimedia' 'qt6-svg' 'qt6-wayland')
makedepends=('cmake' 'gcc' 'make')
checkdepends=()
source=("$pkgname-$pkgver.tar.gz::$url/archive/refs/tags/v$pkgver.tar.gz")
sha256sums=()

build() {
  cd "$srcdir/$pkgname-$pkgver"
  ./bin/build
}

check() {
  cd "$srcdir/$pkgname-$pkgver"
  ctest --test-dir build --output-on-failure
}

package() {
  cd "$srcdir/$pkgname-$pkgver"
  cmake --install build --prefix "$pkgdir/usr"
}
```

**`pkgbuilds/swatch/.omarchy/package.json`**:

```json
{
  "name": "swatch",
  "description": "Scroll through Omarchy themes and backdrops",
  "category": "desktop",
  "upstream": "https://github.com/<your-github-user>/swatch"
}
```

### 4d. Clean up the local `~/.local` install once packaged

After installing the packaged `swatch` via pacman/Omarchy, remove the local copy so it doesn't shadow the system `.desktop` entry:

```bash
xargs rm < ~/Work/swatch/build/install_manifest.txt
```
