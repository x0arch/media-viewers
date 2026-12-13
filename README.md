# Media Viewers

Lightweight, keyboard-driven GTK4 viewers for Linux desktops: **`image`** for fast image & SVG inspection with non-destructive-backed cropping, and **`video`** for GStreamer media playback, lossless-verified trimming/cropping, and audio editing.

Both binaries compile into small, native executables (~160 KiB for `image`, ~238 KiB for `video`) with floating translucent HUD controls, smooth zooming/panning, and zero daemon overhead.

![Image viewer preview](docs/screenshots/image.png)
![Video player preview](docs/screenshots/video.png)

## Highlights

### `image`
- **Fast progressive loading**: EXIF auto-orientation, animated GIF/WebP/APNG playback, and smooth mipmap downscaling + zoom-to-cursor panning.
- **Metadata & clipboard**: Inspect EXIF/XMP/IPTC tags (`Exiv2`), paste images/URLs/paths directly with `Ctrl+V`, or drag & drop files.
- **Interactive crop, rotate & flip**: Aspect presets (`Original`, `16:9`, `Square`, `4:3`), EXIF-preserving transforms via ImageMagick (`magick`), and single-step file undo.
- **Portable SVG rendering**: Supports both **`resvg`** (`USE_RESVG=1`, default when installed) and **`librsvg-2.0`** (`USE_RESVG=0`) with automatic detection in `Makefile` and multi-threaded `resvg`/SVG rasterization guards.

### `video`
- **GTK4 + GStreamer playback**: Direct `gtk4paintablesink` integration with optional GPU acceleration, fullscreen restoration, and position resume (`Remember position`).
- **Frame-accurate navigation & export**: Step individual frames on pause (`,` / `.`), extract full-resolution frames to clipboard (`Ctrl+C`), and export trimmed (`[ ]` range + `Enter`) or cropped clips through a detached worker process (`--export-job`) with FFmpeg frame-count & black-frame validation before atomic replacement.
- **Dedicated music mode**: Displays embedded cover art, waveform scrub preview strip, tape-style speed/pitch preview, fade-in/fade-out controls, and embedded cover/tag editing (`video-audio.py` via `mutagen` & `Pillow`).

## Dependencies

### Arch Linux
```bash
sudo pacman -S --needed base-devel pkgconf gtk4 exiv2 resvg gstreamer gst-plugins-base gst-plugins-good ffmpeg imagemagick python python-mutagen python-pillow
```
*(Or use `librsvg` instead of `resvg`.)*

### Debian / Ubuntu (24.04+)
```bash
sudo apt install build-essential pkg-config libgtk-4-dev libexiv2-dev librsvg2-dev \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good \
  gstreamer1.0-libav ffmpeg imagemagick python3 python3-mutagen python3-pil
```

### Fedora
```bash
sudo dnf install gcc gcc-c++ make pkgconf-pkg-config gtk4-devel exiv2-devel librsvg2-devel \
  gstreamer1-devel gstreamer1-plugins-base-devel gstreamer1-plugins-good ffmpeg ImageMagick \
  python3 python3-mutagen python3-pillow
```

## Build & Install

```bash
# Build both image and video (auto-detects resvg or librsvg)
make

# Install to ~/.local by default (or pass PREFIX=/usr/local)
make install
```

Desktop entries (`io.github.x0arch.Image.desktop` and `io.github.x0arch.Video.desktop`) are installed into `$PREFIX/share/applications`. Set `VIEWER_BORDERLESS=1` in your environment if you use a tiling Wayland compositor and prefer undecorated windows.

## Keyboard Shortcuts

| Context | Key | Action |
| --- | --- | --- |
| Both | `F1` | Show shortcuts overlay |
| Both | `F` / `F11` | Toggle fullscreen |
| Both | `Ctrl+O` / `Ctrl+V` | Open file picker / open from clipboard |
| Both | `Ctrl+Shift+C` / `Ctrl+L` | Copy file path / reveal in file manager |
| Both | `Q` / `Ctrl+W` / `Esc` | Close window (or exit fullscreen/edit mode) |
| `image` | `←` / `→` | Previous / next image |
| `image` | `+` / `-` / `0` | Zoom in / out / reset view |
| `image` | `Ctrl+C` / `Ctrl+Z` | Copy image / undo last crop |
| `video` | `Space` / `K` | Play / pause (hold `Space` for 2x speed) |
| `video` | `←` / `→` | Seek 10 seconds (step frame in trim mode) |
| `video` | `,` / `.` | Previous / next frame when paused |
| `video` | `[` / `]` | Set trim start / end |
| `video` | `M` / `↑` / `↓` | Mute / adjust volume |

## Security & Hardening Notes

- **Canonical argument handling**: External subprocess invocations (`ffmpeg`, `ffprobe`, `magick`) sanitize paths via `viewer_ui_safe_path()` so filenames starting with `-` or containing URI-style prefixes cannot be parsed as flags or protocols.
- **Atomic file replacements**: Trim, crop, and audio exports write into `0700` temporary directories beside the source file, verify duration/dimensions/frames and source file identity (`stat` device/inode/mtime/size), and atomically rename only on full validation success.
- **Bounded rasterization**: SVG rendering (`image-svg.c`) protects against integer overflow via checked size multiplication and serializes `librsvg`/`resvg` calls safely.
