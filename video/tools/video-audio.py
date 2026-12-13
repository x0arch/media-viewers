#!/usr/bin/env python3
"""Short-lived audio metadata/export helper. The GTK player owns file commits."""
import argparse
import base64
import copy
import io
import json
import math
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys

try:
    import mutagen
    from mutagen.flac import FLAC, Picture
    from mutagen.id3 import APIC, ID3
    from mutagen.mp4 import MP4, MP4Cover
    from mutagen.asf import ASF, ASFByteArrayAttribute
    from mutagen.oggvorbis import OggVorbis
    from mutagen.oggopus import OggOpus
except ImportError as exc:
    print(f'Missing dependency: {exc}. Install python-mutagen.', file=sys.stderr)
    sys.exit(1)


child = None
EDITABLE = {'.mp3', '.flac', '.m4a', '.m4b', '.mp4', '.wav', '.wave',
            '.aif', '.aiff', '.ogg', '.oga', '.opus', '.aac', '.wma', '.mka'}


def stop(_signum, _frame):
    if child is not None:
        child.kill()
        child.wait()
    raise SystemExit(130)


signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGINT, stop)


def run(args, timeout=30):
    global child
    child = subprocess.Popen([str(arg) for arg in args], stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        stdout, stderr = child.communicate(timeout=timeout)
        if child.returncode:
            raise ValueError(stderr.decode('utf-8', 'replace')[-1600:].strip()
                             or 'Failed to process audio file')
        return stdout
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        child = None


def safe_path(path):
    return str(Path(path).resolve(strict=False))


def probe(path):
    info = json.loads(run(['ffprobe', '-v', 'error', '-show_streams',
                          '-show_format', '-of', 'json', safe_path(path)]))
    # FFmpeg may estimate ASF duration from total file size, counting artwork
    # as audio. ASF's own play-duration field remains exact after a tag edit.
    if info.get('format', {}).get('format_name') == 'asf':
        try:
            length = ASF(path).info.length
            if math.isfinite(length) and length > 0:
                info['format']['duration'] = str(length)
        except (mutagen.MutagenError, ValueError):
            pass
    return info


def audio_streams(info):
    return [s for s in info.get('streams', []) if s.get('codec_type') == 'audio']


def audio_only(info):
    return bool(audio_streams(info)) and not any(
        s.get('codec_type') == 'video' and not s.get('disposition', {}).get('attached_pic')
        for s in info.get('streams', []))


def duration(info):
    value = info.get('format', {}).get('duration')
    if value is None:
        value = next((s.get('duration') for s in audio_streams(info) if s.get('duration')), 0)
    value = float(value)
    return value if math.isfinite(value) and value > 0 else 0.0


def cover_bytes(media):
    if media is None:
        return None
    tags = media.tags
    if isinstance(media, FLAC):
        pictures = sorted(media.pictures, key=lambda p: p.type != 3)
        return pictures[0].data if pictures else None
    if isinstance(tags, ID3):
        pictures = sorted(tags.getall('APIC'), key=lambda p: p.type != 3)
        return pictures[0].data if pictures else None
    if isinstance(media, MP4):
        covers = (tags or {}).get('covr', [])
        return bytes(covers[0]) if covers else None
    if isinstance(media, ASF):
        pictures = (tags or {}).get('WM/Picture', [])
        if pictures:
            raw = pictures[0].value
            length = struct.unpack_from('<I', raw, 1)[0]
            offset = 5
            for _ in range(2):
                while offset + 2 <= len(raw) and raw[offset:offset + 2] != b'\0\0':
                    offset += 2
                offset += 2
            return raw[offset:offset + length]
    if tags:
        for encoded in tags.get('metadata_block_picture', []):
            try:
                return Picture(base64.b64decode(encoded, validate=True)).data
            except (ValueError, mutagen.MutagenError):
                continue
        if tags.get('coverart'):
            return base64.b64decode(tags['coverart'][0])
    return None


def normalized_picture(data):
    try:
        from PIL import Image, ImageOps
    except ImportError as exc:
        raise ValueError(f'Missing Pillow dependency for cover images: {exc}') from exc
    if len(data) > 32 * 1024 * 1024:
        raise ValueError('Cover image is too large (max 32 MiB)')
    with Image.open(io.BytesIO(data)) as source:
        if source.width * source.height > 40_000_000:
            raise ValueError('Cover image resolution is too high')
        source.draft('RGB', (1024, 1024))
        source.thumbnail((1024, 1024), Image.Resampling.LANCZOS)
        picture = ImageOps.exif_transpose(source).convert('RGB')
        output = io.BytesIO()
        picture.save(output, format='JPEG', quality=92, optimize=True)
        return output.getvalue(), picture.width, picture.height


def set_cover(media, data, width, height):
    if media is None:
        raise ValueError('This format does not support embedded cover art')
    if media.tags is None:
        media.add_tags()
    picture = Picture()
    picture.type, picture.mime, picture.desc = 3, 'image/jpeg', 'Cover'
    picture.width, picture.height, picture.depth = width, height, 24
    picture.data = data
    if isinstance(media, FLAC):
        media.clear_pictures()
        media.add_picture(picture)
    elif isinstance(media.tags, ID3):
        media.tags.delall('APIC')
        media.tags.add(APIC(encoding=3, mime='image/jpeg', type=3, desc='Cover', data=data))
    elif isinstance(media, MP4):
        media.tags['covr'] = [MP4Cover(data, imageformat=MP4Cover.FORMAT_JPEG)]
    elif isinstance(media, ASF):
        raw = struct.pack('<BI', 3, len(data)) + 'image/jpeg\0\0'.encode('utf-16-le') + data
        media.tags['WM/Picture'] = [ASFByteArrayAttribute(raw)]
    elif isinstance(media, (OggVorbis, OggOpus)):
        for key in ('coverart', 'coverartmime'):
            if key in media.tags:
                del media.tags[key]
        media.tags['metadata_block_picture'] = [base64.b64encode(picture.write()).decode('ascii')]
    else:
        raise ValueError('This format does not support embedded cover art')
    media.save()


def read_media(path):
    try:
        return mutagen.File(path)
    except (mutagen.MutagenError, ValueError):
        return None


def write_info(values):
    print('[Audio]')
    for key, value in values.items():
        if isinstance(value, bool):
            value = 'true' if value else 'false'
        value = str(value).replace('\\', '\\\\').replace('\n', '\\n').replace('\r', '\\r').replace('\t', '\\t')
        if value.startswith(' '):
            value = '\\s' + value[1:]
        print(f'{key}={value}')


def inspect(path, cover):
    info = probe(path)
    if not audio_only(info):
        write_info({'audio': False})
        return
    stream = audio_streams(info)[0]
    tags = {k.lower(): v for k, v in info.get('format', {}).get('tags', {}).items()}
    tags.update({k.lower(): v for k, v in stream.get('tags', {}).items()})
    media = read_media(path)
    has_cover = False
    try:
        raw = cover_bytes(media)
        if raw:
            image, _, _ = normalized_picture(raw)
            cover.write_bytes(image)
            has_cover = True
    except (ValueError, OSError, mutagen.MutagenError):
        pass  # Damaged artwork must never stop the audio.
    write_info({'audio': True, 'title': tags.get('title', path.stem),
                'artist': tags.get('artist', tags.get('album_artist', '')),
                'album': tags.get('album', ''), 'codec': stream.get('codec_name', ''),
                'sample-rate': stream.get('sample_rate', 0), 'channels': stream.get('channels', 0),
                'duration': duration(info), 'cover': has_cover,
                'editable': path.suffix.lower() in EDITABLE and len(audio_streams(info)) == 1,
                'cover-editable': media is not None and (isinstance(media, (FLAC, MP4, ASF))
                    or isinstance(media.tags, ID3) or path.suffix.lower() in {'.mp3', '.wav', '.wave', '.aif', '.aiff', '.ogg', '.oga', '.opus'})})


def copy_tags(source, output):
    original, target = read_media(source), read_media(output)
    if original is None or target is None or type(original) is not type(target):
        return
    if original.tags is not None:
        target.tags = copy.deepcopy(original.tags)
        # A saved edit has a new duration and loudness; stale measurements are misleading.
        if isinstance(target.tags, ID3):
            for key in ('TLEN', 'RVA2', 'RVAD'):
                target.tags.delall(key)
            for key in list(target.tags.keys()):
                if key.lower().startswith('txxx:replaygain_'):
                    del target.tags[key]
        else:
            for key in list(target.tags.keys()):
                if key.lower().startswith(('replaygain_', 'r128_')) or key.lower() == 'duration':
                    del target.tags[key]
    if isinstance(original, FLAC):
        target.clear_pictures()
        for picture in original.pictures:
            target.add_picture(picture)
    target.save()


def encoder(path, info):
    suffix = path.suffix.lower()
    codec = audio_streams(info)[0].get('codec_name', '')
    if suffix == '.mp3': return ['-c:a', 'libmp3lame', '-q:a', '2']
    if suffix in {'.flac', '.mka'}: return ['-c:a', 'flac']
    if suffix in {'.m4a', '.m4b', '.mp4'}:
        return (['-c:a', 'alac'] if codec == 'alac' else ['-c:a', 'aac', '-b:a', '256k']) + ['-movflags', '+faststart']
    if suffix in {'.wav', '.wave', '.aif', '.aiff'}:
        aiff = suffix in {'.aif', '.aiff'}
        return ['-c:a', codec if codec.startswith('pcm_') else ('pcm_s24be' if aiff else 'pcm_s24le'),
                '-f', 'aiff' if aiff else 'wav']
    if suffix in {'.ogg', '.oga'}: return ['-c:a', 'libvorbis', '-q:a', '6']
    if suffix == '.opus': return ['-c:a', 'libopus', '-b:a', '192k']
    if suffix == '.aac': return ['-c:a', 'aac', '-b:a', '256k']
    if suffix == '.wma': return ['-c:a', 'wmav2', '-b:a', '192k']
    raise ValueError('Editing this audio format is not supported yet')


def validate_output(output, expected, source_info):
    result = probe(output)
    if not audio_only(result) or len(audio_streams(result)) != 1:
        raise ValueError('Output contains no valid audio stream')
    if abs(duration(result) - expected) > max(.16, expected * .002):
        raise ValueError('Saved track duration does not match selected range')
    if audio_streams(result)[0].get('channels') != audio_streams(source_info)[0].get('channels'):
        raise ValueError('Channel count changed while saving')
    run(['ffmpeg', '-v', 'error', '-xerror', '-nostdin', '-threads', '1', '-i', safe_path(output),
         '-map', '0:a:0', '-vn', '-f', 'null', '-'], timeout=3600)


def edit(args):
    # Some FFmpeg builds return zero when -n refuses an existing output.
    # Do not mistake that file for this export or rewrite its metadata.
    if args.output.exists() or args.output.is_symlink():
        raise ValueError('Destination file already exists')
    info = probe(args.source)
    if not audio_only(info) or len(audio_streams(info)) != 1:
        raise ValueError('Editor requires a single-stream audio file')
    values = (args.start, args.end, args.speed, args.volume, args.fade_in, args.fade_out)
    if not all(math.isfinite(v) for v in values):
        raise ValueError('Invalid edit parameters')
    length = duration(info)
    if not (0 <= args.start < args.end <= length + .1 and .25 <= args.speed <= 2
            and 0 <= args.volume <= 1.5 and args.fade_in >= 0 and args.fade_out >= 0):
        raise ValueError('Check clip bounds, speed, and volume')
    expected = (min(args.end, length) - args.start) / args.speed
    if args.fade_in + args.fade_out > expected:
        raise ValueError('Combined fade in and fade out exceed clip length')
    sample_rate = int(audio_streams(info)[0]['sample_rate'])
    filters = ['asetpts=PTS-STARTPTS']
    if abs(args.speed - 1) > .00001:
        # Tape-style speed: pitch follows the playback rate, matching the preview.
        filters += [f'asetrate={round(sample_rate * args.speed)}', f'aresample={sample_rate}']
    if abs(args.volume - 1) > .00001: filters.append(f'volume={args.volume:.8f}')
    # Resampling can round its tail. Pad/trim to the exact selected duration.
    filters += [f'apad=whole_dur={expected:.9f}', f'atrim=duration={expected:.9f}']
    if args.fade_in: filters.append(f'afade=t=in:st=0:d={args.fade_in:.9f}')
    if args.fade_out: filters.append(f'afade=t=out:st={expected - args.fade_out:.9f}:d={args.fade_out:.9f}')
    run(['ffmpeg', '-v', 'error', '-nostdin', '-n', '-threads', '1',
         '-ss', f'{args.start:.9f}', '-t', f'{min(args.end, length) - args.start:.9f}',
         '-i', safe_path(args.source), '-map', '0:a:0', '-vn', '-map_metadata', '0', '-map_chapters', '-1',
         '-af', ','.join(filters), '-filter_threads', '1', *encoder(args.source, info),
         '-threads', '1', safe_path(args.output)], timeout=3600)
    copy_tags(args.source, args.output)
    validate_output(args.output, expected, info)


def replace_cover(args):
    info = probe(args.source)
    if not audio_only(info):
        raise ValueError('Cover art can only be changed on audio files')
    if args.image.stat().st_size > 32 * 1024 * 1024:
        raise ValueError('Cover image is too large (max 32 MiB)')
    data, width, height = normalized_picture(args.image.read_bytes())
    with args.source.open('rb') as source, args.output.open('xb') as output:
        shutil.copyfileobj(source, output, 1024 * 1024)
    media = read_media(args.output)
    set_cover(media, data, width, height)
    if cover_bytes(read_media(args.output)) != data:
        raise ValueError('Failed to verify updated cover art')
    result = probe(args.output)
    if not audio_only(result) or abs(duration(result) - duration(info)) > .1:
        raise ValueError('Failed to verify track after cover update')


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='command', required=True)
    inspect_parser = commands.add_parser('inspect')
    inspect_parser.add_argument('source', type=Path)
    inspect_parser.add_argument('cover', type=Path)
    edit_parser = commands.add_parser('edit')
    edit_parser.add_argument('source', type=Path)
    edit_parser.add_argument('output', type=Path)
    for key, default in [('start', 0), ('end', None), ('speed', 1), ('volume', 1), ('fade-in', 0), ('fade-out', 0)]:
        edit_parser.add_argument('--' + key, type=float, default=default, required=default is None)
    cover_parser = commands.add_parser('cover')
    for key in ('source', 'output', 'image'):
        cover_parser.add_argument(key, type=Path)
    args = parser.parse_args()
    if args.command == 'inspect': inspect(args.source, args.cover)
    elif args.command == 'edit': edit(args)
    else: replace_cover(args)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, mutagen.MutagenError, subprocess.TimeoutExpired) as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
