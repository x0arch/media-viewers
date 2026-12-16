#!/bin/sh
# Exercise the installed GTK sink with a software-decoded YUV frame.
set -eu
tmp=$(mktemp -d)
trap 'if [ -n "${pid:-}" ]; then kill "$pid" 2>/dev/null || true; fi; rm -r "$tmp"' EXIT
export HOME="$tmp" GDK_BACKEND=x11 GSK_RENDERER=cairo GTK_A11Y=none VIDEO_DISABLE_CUDA=1
ffmpeg -v error -f lavfi -i testsrc2=size=640x360:rate=25:duration=12 \
    -c:v libx264 -preset ultrafast -pix_fmt yuv420p "$tmp/test.mp4"
"$1" "$tmp/test.mp4" &
pid=$!
window=$(xdotool search --sync --onlyvisible --pid "$pid" --name 'test.mp4' | head -1)
xdotool windowfocus --sync "$window"
for attempt in 1 2 3 4 5; do
    sleep 1
    xdotool key ctrl+c
    sleep 0.4
    if timeout 2 xclip -selection clipboard -t image/png -out > "$tmp/frame.png" 2>/dev/null &&
       [ "$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$tmp/frame.png")" = 640,360 ]; then
        exit 0
    fi
done
echo 'The player did not copy a decoded 640x360 frame.' >&2
exit 1
