import tempfile
import unittest
from pathlib import Path
from PIL import Image
from compare_render_probes import compare
from check_character_preview import measure


class RenderComparison(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.a, self.b = (Path(temp.name) / s for s in ("before", "after"))
        for root in (self.a, self.b):
            root.mkdir()
            image = Image.new("RGB", (5, 3))
            image.putpixel((0, 0), (2, 3, 4))
            image.save(root / "frame-000002.png")
            (root / "frame-000002.png.txt").write_text("""capture=post-composite-back-buffer-before-swap
frame=2
requested_width=5
requested_height=3
drawable_width=5
drawable_height=3
scene_fbo_width=5
scene_fbo_height=3
bloom=1
draw_bloom=1
ssao=1
draw_ssao=1
ssaa=1
texture_filter=0
gamma=1
software_renderer=0
gl_vendor=vendor
gl_renderer=device
gl_version=driver
prior_gl_error=0
capture_gl_error=0
""", encoding="utf-8")
        self.png = self.b / "frame-000002.png"
        self.sidecar = self.b / "frame-000002.png.txt"

    def test_empty_picker_with_visible_menu(self):
        image = Image.new("RGBA", (5, 3), (255, 255, 255, 255))
        box = (1, 1, 4, 3)
        image.paste((255, 0, 0, 0), box)
        image.putpixel((1, 1), (10, 10, 10, 255))
        image.save(self.png)
        self.assertEqual(measure(self.png, image.size, box, 10)["visible"], 0)
        image.putpixel((2, 1), (0, 0, 11, 255))
        image.save(self.png)
        self.assertEqual(measure(self.png, image.size, box, 10)["visible"], 1)
        with self.assertRaises(ValueError):
            measure(self.png, (10, 6), box, 10)
        with self.assertRaises(ValueError):
            measure(self.png, image.size, (-1, 0, 5, 3), 10)

    def test_recompression(self):
        with Image.open(self.png) as im:
            image = im.copy()
        image.save(self.png, compress_level=0)
        self.assertEqual(compare(self.a, self.b)[0]["changed_pixels"], 0)

    def test_tint(self):
        with Image.open(self.png) as im:
            image = im.copy()
        image.putpixel((4, 2), (0, 64, 255))
        image.save(self.png)
        result = compare(self.a, self.b)[0]
        self.assertEqual(result["changed_pixels"], 1)
        self.assertEqual(result["peak_channel_delta"], 255)
        self.assertEqual(result["bounds"], (4, 2, 5, 3))

    def test_invalid_metadata(self):
        text = self.sidecar.read_text(encoding="utf-8")
        for a, b in (("draw_ssao=1", "draw_ssao=0"), ("frame=2", "frame=3"),
                     ("drawable_height=3", "drawable_height=6"),
                     ("prior_gl_error=0", "prior_gl_error=1282"),
                     ("capture_gl_error=0", "capture_gl_error=1"),
                     ("gl_version=driver", "gl_version=other"),
                     ("bloom=1", "bloom=0"), ("gamma=1", "gamma=1\ngamma=2")):
            with self.subTest(key=a):
                self.sidecar.write_text(text.replace(a, b), encoding="utf-8")
                with self.assertRaises(ValueError):
                    compare(self.a, self.b)

    def test_no_orphans_or_self_comparison(self):
        with self.assertRaises(ValueError):
            compare(self.b, self.b)
        self.png.unlink()
        with self.assertRaises(ValueError):
            compare(self.a, self.b)
        self.sidecar.unlink()
        with self.assertRaises(ValueError):
            compare(self.a, self.b)


if __name__ == "__main__":
    unittest.main()

