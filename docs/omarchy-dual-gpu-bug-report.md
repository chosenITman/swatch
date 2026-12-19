# Upstream Omarchy Bug Report Draft: Hybrid Intel+NVIDIA `renderD128` VA-API

> **Status:** Ready to submit to https://github.com/omacom/omarchy/issues/new once logged into GitHub.

## Before Submitting

1. Create a GitHub account at https://github.com/signup and log in `gh` (`github-cli` is already installed):
   ```bash
   gh auth login
   ```
2. Check for existing or closed duplicate issues:
   ```bash
   gh search issues --repo omacom/omarchy "renderD128"
   gh search issues --repo omacom/omarchy "nvidia.conf i915"
   ```
3. Optional: after rebooting with `/etc/mkinitcpio.conf.d/00-intel.conf`, verify the fix locally and note the post-reboot result in the report:
   ```bash
   ls -la /dev/dri/by-path/
   ffmpeg -hwaccel vaapi -i /usr/share/omarchy/themes/catppuccin/backgrounds/loops/1-totoro.mp4 -t 2 -f null -
   ```
   (`pci-0000:00:02.0-render` should now point to `../renderD128`, and `ffmpeg -hwaccel vaapi` should succeed without `-hwaccel_device`.)
4. Submit via the web UI (https://github.com/omacom/omarchy/issues/new) or via `gh issue create --repo omacom/omarchy`.

---

## Title

```text
Hybrid Intel+NVIDIA laptops: early nvidia mkinitcpio module steals /dev/dri/renderD128, breaking default VA-API
```

## Body

````markdown
### Summary
On hybrid Intel + NVIDIA laptops, `install/hardware/nvidia.sh` writes `/etc/mkinitcpio.conf.d/nvidia.conf` with:

```bash
MODULES+=(nvidia nvidia_modeset nvidia_uvm nvidia_drm)
```

without loading the iGPU driver (`i915` / `amdgpu`) first. Because `nvidia` loads early in initramfs ahead of `i915`, the NVIDIA dGPU claims `/dev/dri/renderD128` and pushes the display-driving Intel iGPU to `/dev/dri/renderD129`.

On hybrid laptops whose NVIDIA GPU has no NVDEC decoder (e.g., GeForce MX250 / GP108M) or where NVIDIA is not driving the display (`omarchy-hw-nvidia-display` is false), VA-API callers that open the default `/dev/dri/renderD128` node — including Qt6 Multimedia's FFmpeg backend used by Omarchy apps (`omaview`, `omacut`, `hype`) and `ffmpeg -hwaccel vaapi` — fail VA-API initialization and fall back to CPU software decoding.

### Environment
- **Omarchy:** `4.6.1-1`
- **Kernel:** `7.3.6-17-omarchy` (`x86_64`)
- **Machine:** Dell Inspiron 7591 2n1
- **CPU:** Intel Core i7-10510U (Comet Lake-U)
- **GPUs:**
  - `00:02.0` Intel CometLake-U GT2 [UHD Graphics] (`intel-media-driver 26.3.5-1.1`)
  - `3c:00.0` NVIDIA GP108M [GeForce MX250] (`nvidia-580xx`)
- **Hardware helpers:** `omarchy-hw-nvidia=true`, `omarchy-hw-nvidia-display=false`, `omarchy-hw-nvidia-gsp=false`, `omarchy-hw-nvidia-without-gsp=true`, `omarchy-hw-intel=true`

### Observed behavior
Before adding early `i915`:
```text
$ ls -la /dev/dri/by-path/
pci-0000:00:02.0-card   -> ../card2
pci-0000:00:02.0-render -> ../renderD129
pci-0000:3c:00.0-card   -> ../card1
pci-0000:3c:00.0-render -> ../renderD128
```

- `ffmpeg -hwaccel vaapi -hwaccel_device /dev/dri/renderD128 -i ...` fails with `Failed to initialise VAAPI connection: -1 (unknown libva error)` / `Input/output error`.
- `ffmpeg -hwaccel vaapi -hwaccel_device /dev/dri/renderD129 -i ...` succeeds using Intel VA-API (`nv12`).
- Qt6 Multimedia logs:
  ```text
  Checking HW context: vaapi -> Could not create hw context: Input/output error
  GPU at BusId 0x3c doesn't have a supported video decoder
  Failed setup for format cuda: hwaccel initialisation returned error.
  ```
  and falls back to software CPU decoding (causing severe frame drops on 4K wallpaper loops).

### Proposed fix
In `install/hardware/nvidia.sh` (and a migration for existing hybrid laptops), when `! omarchy-hw-nvidia-display` (or `omarchy-hw-hybrid-gpu`), load the iGPU module before the NVIDIA modules in `/etc/mkinitcpio.conf.d/nvidia.conf` (or a preceding drop-in like `00-igpu.conf`):
- Add `i915` before `nvidia` when `omarchy-hw-intel` succeeds
- Add `amdgpu` before `nvidia` when an AMD iGPU is present

Locally adding `/etc/mkinitcpio.conf.d/00-intel.conf` containing `MODULES+=(i915)` and running `limine-mkinitcpio` ensures `i915` loads ahead of `nvidia` in the UKI.

> Filed by Gemini via Antigravity CLI.
````
