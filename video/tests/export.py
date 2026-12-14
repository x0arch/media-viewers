"""Exercise the actual detached export worker without a display or GPU."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


VIDEO = Path(__file__).resolve().parents[1] / "video"


def probe(path):
    return json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-show_streams", "-show_chapters",
        "-show_format", "-of", "json", path,
    ]))


class ExportTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.source = self.root / "sample.mkv"
        metadata = self.root / "chapters.txt"
        metadata.write_text(";FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=2000\ntitle=Intro\n")
        subprocess.run([
            "ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=160x120:r=25:d=2",
            "-f", "lavfi", "-i", "sine=d=2", "-i", metadata,
            "-map", "0:v", "-map", "1:a", "-map", "1:a", "-map_chapters", "2",
            "-c:v", "libx264", "-c:a", "aac", self.source,
        ], check=True)
        self.original = self.source.read_bytes()
        self.assertEqual(len(probe(self.source)["chapters"]), 1)

    def export(self, *, copy=True, crop=False, cancel=False, stale=False, status=0):
        job = self.root / ".video-job"
        job.mkdir()
        stat = self.source.stat()
        seconds, nanos = divmod(stat.st_mtime_ns, 10**9)
        fields = {
            "path": self.source, "copy": str(copy).lower(), "start": 400000000,
            "end": 1400000000, "size": stat.st_size + int(stale), "inode": stat.st_ino,
            "device": stat.st_dev, "mode": stat.st_mode, "mtime": seconds, "mtime-ns": nanos,
        }
        if crop:
            fields.update({"crop-x": 8, "crop-y": 8, "crop-w": 128, "crop-h": 96})
        (job / ".export.ini").write_text("[export]\n" + "".join(f"{k}={v}\n" for k, v in fields.items()))
        if cancel:
            (job / ".cancel").touch()
        result = subprocess.run([VIDEO, "--export-job", job], capture_output=True, text=True,
                                env=dict(os.environ, VIDEO_TRIM_DISABLE_HW="1"), timeout=60)
        self.assertEqual(result.returncode, status, result.stderr)
        self.assertFalse(job.exists())
        if copy or status:
            self.assertEqual(self.source.read_bytes(), self.original)

    def test_copy_and_crop(self):
        self.export()
        first = self.root / "sample_edit.mkv"
        clip = probe(first)
        self.assertAlmostEqual(float(clip["format"]["duration"]), 1, delta=0.1)
        self.assertEqual(sum(s["codec_type"] == "audio" for s in clip["streams"]), 2)
        self.assertEqual(clip["chapters"], [])
        before = first.read_bytes()
        self.export(crop=True)
        self.assertEqual(first.read_bytes(), before)
        video = probe(self.root / "sample_edit_2.mkv")["streams"][0]
        self.assertEqual((video["width"], video["height"]), (128, 96))

    def test_replace(self):
        self.export(copy=False)
        self.assertAlmostEqual(float(probe(self.source)["format"]["duration"]), 1, delta=0.1)

    def test_cancel_and_stale_source(self):
        self.export(copy=False, cancel=True, status=2)
        self.export(copy=False, stale=True, status=1)
        self.assertFalse(list(self.root.glob("sample_edit*")))


if __name__ == "__main__":
    unittest.main()
