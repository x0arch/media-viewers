#!/bin/bash
# Run from the repository root on Debian 13.
set -euo pipefail
version=$(sed -n 's/^pkgver=//p' packaging/arch/PKGBUILD)
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
mkdir "$work/debian"
touch "$work/debian/control"
for app in image video; do
    root="$work/$app"
    make -C "$app" PREFIX=/usr USE_RESVG=0 DESTDIR="$root" install
    install -Dm644 LICENSE "$root/usr/share/doc/media-viewers-$app/copyright"
    libs=$(cd "$work" && dpkg-shlibdeps -O "$root/usr/bin/$app")
    if [[ $app == image ]]; then
        desc='GTK photo viewer with cropping and metadata support'
        extra='imagemagick (>= 8:7)'
    else
        desc='GTK media player with trimming and audio editing'
        extra='gstreamer1.0-gtk4, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-libav, ffmpeg, python3, python3-mutagen, python3-pil'
    fi
    mkdir "$root/DEBIAN"
    cat > "$root/DEBIAN/control" <<CONTROL
Package: media-viewers-$app
Version: $version
Architecture: amd64
Maintainer: x0arch <x0arch@users.noreply.github.com>
Depends: ${libs#shlibs:Depends=}, $extra
Description: $desc
CONTROL
    dpkg-deb --root-owner-group --build "$root" "$1/$app-debian-13-amd64.deb"
done
