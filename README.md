<h1 align="center">Media Viewers</h1>

<p align="center">
  Crop photos and trim videos with two lightweight Linux apps.<br>
  Arch Linux · Debian 13 · x86_64
</p>

<p align="center">
  <a href="https://github.com/x0arch/media-viewers/releases/latest/download/image-x86_64.pkg.tar.zst"><b>Image · Arch</b></a> ·
  <a href="https://github.com/x0arch/media-viewers/releases/latest/download/video-x86_64.pkg.tar.zst"><b>Video · Arch</b></a> ·
  <a href="https://github.com/x0arch/media-viewers/releases/latest/download/image-debian-13-amd64.deb"><b>Image · Debian</b></a> ·
  <a href="https://github.com/x0arch/media-viewers/releases/latest/download/video-debian-13-amd64.deb"><b>Video · Debian</b></a><br>
  <a href="https://github.com/x0arch/media-viewers/releases">All&nbsp;downloads</a>
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#build--install">Build</a> ·
  <a href="LICENSE">License</a> ·
  <a href="https://github.com/x0arch/media-viewers/issues">Issues</a>
</p>

**Image** — Press `Ctrl+S` to crop, pick an aspect ratio and press Enter. Cropping writes to the open file. Work on a copy to keep the original. Press `Ctrl+Z` to undo.

![Image viewer and crop tools](docs/screenshots/image.png)

**Video** — Open the three-dot menu in the playback bar and choose **Trim video**. Mark the start and end with `[` and `]`. Press Enter to save a new clip next to the original.

**Video trim and crop re-encode with lossy compression and drop chapter markers.** Enter and the checkmark save a new file (`name_edit.ext`, then `name_edit_2.ext`, etc.). The player returns to the original. **Ctrl+Shift+Enter replaces the original** after validation. These shortcuts apply to video editing. Audio-only editing keeps its own save controls.

![Video player and timeline](docs/screenshots/video.png)

## Install

Download Image, Video or both for your distribution. Run the matching command in the download directory.

**Debian 13**

```bash
sudo apt install ./image-debian-13-amd64.deb
sudo apt install ./video-debian-13-amd64.deb
```

**Arch Linux**

```bash
sudo pacman -U ./image-x86_64.pkg.tar.zst
sudo pacman -U ./video-x86_64.pkg.tar.zst
```

Launch **Image** or **Video** from the app menu, or pass a file to `image photo.jpg` or `video clip.mp4`.

## Highlights

### `image`
- **Fast progressive loading**: EXIF auto-orientation, animated GIF/WebP/APNG playback, and smooth mipmap downscaling + zoom-to-cursor panning.
- **Metadata & clipboard**: Inspect EXIF/XMP/IPTC tags (`Exiv2`), paste images/URLs/paths directly with `Ctrl+V`, or drag & drop files.
- **Interactive crop, rotate & flip**: Aspect presets (`Original`, `16:9`, `Square`, `4:3`), EXIF-preserving transforms via ImageMagick (`magick`), and single-step file undo.
- **Portable SVG rendering**: Supports both **`resvg`** (`USE_RESVG=1`, default when installed) and **`librsvg-2.0`** (`USE_RESVG=0`) with automatic detection in `Makefile` and multi-threaded `resvg`/SVG rasterization guards.

### `video`
- **GTK4 + GStreamer playback**: Direct `gtk4paintablesink` integration with optional GPU acceleration, fullscreen restoration, and position resume (`Remember position`).
- **Frame-accurate navigation & export**: Step individual frames on pause (`,` / `.`), extract full-resolution frames to clipboard (`Ctrl+C`), and export trimmed (`[ ]` range + `Enter`) or cropped clips through a detached worker process (`--export-job`) with FFmpeg frame-count & black-frame validation before publishing the result.
- **Dedicated music mode**: Displays embedded cover art, waveform scrub preview strip, tape-style speed/pitch preview, fade-in/fade-out controls, and embedded cover/tag editing (`video-audio.py` via `mutagen` & `Pillow`).

## Dependencies

For playback, check that GStreamer provides `gtk4paintablesink`. Photo editing uses the `magick` command from ImageMagick 7. Check these separately on distributions that package older versions.

### Arch Linux
```bash
sudo pacman -S --needed base-devel pkgconf gtk4 exiv2 resvg gstreamer gst-plugins-base gst-plugins-good gst-plugin-gtk4 gst-libav ffmpeg imagemagick python python-mutagen python-pillow
```
*(Or use `librsvg` instead of `resvg`.)*

### Debian 13
```bash
sudo apt install build-essential pkg-config libgtk-4-dev libexiv2-dev librsvg2-dev \
  libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good \
  gstreamer1.0-gtk4 gstreamer1.0-libav ffmpeg imagemagick python3 python3-mutagen python3-pil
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
| `video` | `[` / `]` | Set start / end in Trim video mode |
| `video` | `Enter` / `Ctrl+Shift+Enter` | Save a re-encoded copy / replace the original during video trim or crop |
| `video` | `M` / `↑` / `↓` | Mute / adjust volume |

<details>
<summary>Source guide and video export tests</summary>

Both viewers share the window controls and input handling in [common/](common/). The entry points include private C files in dependency order so callbacks and viewer state can stay local to each program. Build through the Makefiles.

| Task | Start here |
| --- | --- |
| Load and display an image | [Decoding](image/src/image-decode.c), [cache](image/src/image-cache.c), [canvas](image/src/image-canvas.c) |
| Change image interactions | [Gestures](image/src/image-gestures.c), [zoom](image/src/image-zoom.c), [crop](image/src/image-crop.c) |
| Follow video playback | [Loading](video/src/video-load.c), [playback](video/src/video-playback.c), [GStreamer events](video/src/video-bus.c) |
| Edit or export a clip | [Trim](video/src/video-trim.c), [crop](video/src/video-crop.c), [export worker](video/src/video-export-job.c) |

## Test video export

Build `video` and run `python3 video/tests/export.py` with FFmpeg and ffprobe on PATH. The test generates a two-track clip with a chapter and exercises the real export worker without a display. It checks copy naming, trim duration, crop dimensions, audio tracks, chapter removal, explicit replacement, cancellation and rejection of a changed source.

</details>

## Security & Hardening Notes

- **Canonical argument handling**: External subprocess invocations (`ffmpeg`, `ffprobe`, `magick`) sanitize paths via `viewer_ui_safe_path()` so filenames starting with `-` or containing URI-style prefixes cannot be parsed as flags or protocols.
- **Atomic file replacements**: Trim, crop, and audio exports write into `0700` temporary directories beside the source file, verify duration/dimensions/frames and source file identity (`stat` device/inode/mtime/size), and publish only after validation. Copies use a hard link to avoid overwriting existing files. On filesystems without hard links, saving a copy fails and the source stays intact.
- **Bounded rasterization**: SVG rendering (`image-svg.c`) protects against integer overflow via checked size multiplication and serializes `librsvg`/`resvg` calls safely.
