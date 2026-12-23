# Checks the position of every character laid out by lib/gdi/font.cpp, compiled for the host (textlayout.cpp).
# Needs g++, pkg-config and the development files of python3, freetype, fribidi, harfbuzz and libsigc++ 3.0.
# Run from the root of the repository: python3 -m unittest discover -s tests/gdi -v
import json
import os
import shutil
import subprocess
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.normpath(os.path.join(_HERE, "..", ".."))
_FONTS = os.path.join(_ROOT, "data", "fonts")
_PACKAGES = ["freetype2", "fribidi", "harfbuzz", "sigc++-3.0", "python3"]

ARABIC = "\u0645\u0631\u062d\u0628\u0627"
ARABIC_LONG = "\u0647\u0630\u0627 \u0646\u0635 \u0639\u0631\u0628\u064a \u0637\u0648\u064a\u0644 \u0644\u0627\u062e\u062a\u0628\u0627\u0631 \u0627\u0644\u062a\u0641\u0627\u0641 \u0627\u0644\u0623\u0633\u0637\u0631"
HEBREW = "\u05e9\u05dc\u05d5\u05dd"

# The ink of a glyph may start or end a little beside its pen position.
TOLERANCE = 3


def _pkg_config(option):
    return subprocess.run(["pkg-config", option] + _PACKAGES, check=True, capture_output=True, text=True).stdout.split()


class TestRtlAlignment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not shutil.which("g++") or not shutil.which("pkg-config") or subprocess.run(["pkg-config", "--exists"] + _PACKAGES).returncode:
            raise unittest.SkipTest("needs g++, pkg-config and the development files of " + ", ".join(_PACKAGES))
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.driver = os.path.join(directory.name, "textlayout")
        sources = [os.path.join(_HERE, "textlayout.cpp")] + [os.path.join(_ROOT, "lib", "gdi", name) for name in ("font.cpp", "font_arabic.cpp", "erect.cpp")]
        # gpixmap.h uses sqrt() without including cmath.
        command = ["g++", "-std=gnu++20", "-w", "-include", "cmath", "-I" + _ROOT, "-I" + os.path.join(_ROOT, "include")]
        subprocess.run(command + _pkg_config("--cflags") + sources + _pkg_config("--libs") + ["-lpthread", "-o", cls.driver], check=True)

    def layout(self, text, align="bidi", x=0, width=360, wrap=True, marked=-1, font="DejaVuSans.ttf"):
        escaped = text.replace("\t", "\\t").replace("\n", "\\n")
        case = f"{x}|{width}|{align}|{int(wrap)}|{marked}|{escaped}\n"
        output = subprocess.run([self.driver, os.path.join(_FONTS, font)], input=case, check=True, capture_output=True, encoding="utf-8").stdout
        return json.loads(output)

    def span(self, text, boxes, word):
        start = text.index(word)
        drawn = [box for box in boxes[start:start + len(word)] if box]
        self.assertTrue(drawn, "the word is not drawn")
        return min(box[0] for box in drawn), max(box[1] for box in drawn)

    def assertAtRightEdge(self, span, x, width):
        self.assertGreaterEqual(span[0], x - TOLERANCE)
        self.assertAlmostEqual(span[1], x + width, delta=TOLERANCE)

    def test_tab_between_columns(self):
        text = ARABIC + "\t123"
        for align in ("bidi", "block"):
            for x in (0, 20, 300):
                with self.subTest(align=align, x=x):
                    boxes = self.layout(text, align, x)
                    word = self.span(text, boxes, ARABIC)
                    digits = self.span(text, boxes, "123")
                    self.assertAtRightEdge(word, x, 360)
                    self.assertGreaterEqual(digits[0], x - TOLERANCE)
                    self.assertLessEqual(digits[1], word[0])

    def test_marked_position_stays_visible(self):
        for text in (ARABIC + "\t123", "Info\n" + ARABIC + "\t"):
            with self.subTest(text=text):
                marked = text.index(ARABIC)
                box = self.layout(text, marked=marked)[marked]
                self.assertGreaterEqual(box[0], 0)
                self.assertLessEqual(box[1], 360 + TOLERANCE)

    def test_trailing_tab(self):
        # The trailing tab is the first visual character of the RTL line.
        for before in ("", "Info\n", "Info\n\n", ARABIC + "\t\n"):
            for word, font in ((ARABIC, "DejaVuSans.ttf"), (ARABIC, "ae_AlMateen.ttf"), (HEBREW, "DejaVuSans.ttf")):
                for after in ("\t", "\t\t", " \t", "\t ", " \t \t", "\t\nInfo"):
                    for align in ("bidi", "block"):
                        for x in (0, 20):
                            text = before + word + after
                            with self.subTest(text=text, align=align, x=x, font=font):
                                boxes = self.layout(text, align, x, width=500, font=font)
                                start = len(before)
                                self.assertAtRightEdge(self.span(text[start:], boxes[start:], word), x, 500)

    def test_wrapped_lines(self):
        for after in ("", "\t"):
            for align in ("bidi", "block"):
                with self.subTest(after=after, align=align):
                    boxes = self.layout(ARABIC_LONG + after, align, 20, 230)
                    spans = []
                    position = 0
                    for word in ARABIC_LONG.split(" "):
                        spans.append(self.span(word, boxes[position:], word))
                        position += len(word) + 1
                    for span in spans:
                        self.assertGreaterEqual(span[0], 20 - TOLERANCE)
                    # A word right of the previous one starts a new line.
                    starts = [spans[0]] + [span for previous, span in zip(spans, spans[1:]) if span[1] > previous[0]]
                    self.assertGreater(len(starts), 1)
                    for span in starts:
                        self.assertAtRightEdge(span, 20, 230)

    def test_ltr_lines_stay_left(self):
        for text in ("Name\t123", "\tInfo", "Info\t", "Info\n\tName\t123\nEnd\t"):
            for align in ("bidi", "block"):
                with self.subTest(text=text, align=align):
                    self.assertEqual(self.layout(text, align), self.layout(text, "left"))

    def test_ltr_lines_next_to_rtl_lines(self):
        text = "\tInfo\n" + ARABIC + "\t\n\tName\t123"
        for align in ("bidi", "block"):
            with self.subTest(align=align):
                boxes, left = self.layout(text, align), self.layout(text, "left")
                for word in ("Info", "Name", "123"):
                    self.assertEqual(self.span(text, boxes, word), self.span(text, left, word))
                self.assertAtRightEdge(self.span(text, boxes, ARABIC), 0, 360)

    def test_tab_only_line(self):
        text = ARABIC + "\n\t\n" + ARABIC
        boxes = self.layout(text)
        self.assertAtRightEdge(self.span(text, boxes, ARABIC), 0, 360)
        self.assertAtRightEdge(self.span(text[7:], boxes[7:], ARABIC), 0, 360)


if __name__ == "__main__":
    unittest.main()
