"""Exercise the offline frame viewer against synthetic and malformed records."""
import contextlib
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import frames  # noqa: E402

TOOL = ROOT / "tools" / "frames.py"


def render(frames_list, width, height):
    """Build a byte-exact `myb-frames 1` file from row lists."""
    text = "myb-frames 1\n"
    for number, rows in enumerate(frames_list, start=1):
        assert len(rows) == height
        text += f"frame {number} {width}x{height}\n"
        for row in rows:
            text += row + "\n"
    return text.encode("utf-8")


def render_times(values):
    """Build a byte-exact `myb-frame-times 1` file."""
    text = "myb-frame-times 1\n"
    for number, value in enumerate(values, start=1):
        text += f"frame {number} {value}\n"
    return text.encode("utf-8")


class FrameViewerTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="myb-frames-test-")
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)

    def write(self, name, data):
        path = self.directory / name
        path.write_bytes(data)
        return path

    def run_tool(self, *arguments):
        out = io.StringIO()
        code = frames.main([str(argument) for argument in arguments], out=out)
        return code, out.getvalue()

    def run_error(self, *arguments):
        out = io.StringIO()
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = frames.main([str(argument) for argument in arguments], out=out)
        return code, out.getvalue(), err.getvalue()

    def test_display_width_follows_spec_ranges(self):
        for character, width in (("A", 1), ("北", 2), ("\u0301", 0), ("😀", 1),
                                 ("\u1100", 2), ("\u115f", 2), ("\u1160", 1),
                                 ("\u2e7f", 1), ("\u2e80", 2), ("\u303e", 2),
                                 ("\u303f", 1), ("\u4e00", 2), ("\uff60", 2),
                                 ("\uff61", 1), ("\ufe2f", 0), ("\ufe30", 2),
                                 ("\U00030000", 2), ("\U0003fffd", 2), ("\U0003fffe", 1)):
            with self.subTest(character=character):
                self.assertEqual(frames.display_width(character), width)
        combining = "e\u0301X"
        self.assertEqual(frames.text_width(combining), 2)
        cells = frames.cells(combining)
        self.assertEqual([(cell.column, cell.text, cell.width) for cell in cells],
                         [(0, "e\u0301", 1), (1, "X", 1)])

    def test_list_show_and_zero_frames(self):
        path = self.write("view.frames", render([["A", ""], ["AB", ""]], 5, 2))
        times = self.write("view.times", render_times([0, 33]))
        code, output = self.run_tool("list", path, "--times", times)
        self.assertEqual(code, 0)
        self.assertEqual(output,
                         "myb-frames 1: 2 frames, 5x2\n"
                         "frame size   ms    nonempty\n"
                         "1     5x2    0     1\n"
                         "2     5x2    33    1\n")
        code, output = self.run_tool("show", path, "--times", times, "--frame", 2)
        self.assertEqual(code, 0)
        lines = output.splitlines()
        self.assertEqual(lines[0], "frame 2 5x2 at 33 ms")
        self.assertEqual(lines[1].strip(), "")
        self.assertTrue(lines[2].endswith("01234"))
        self.assertEqual(lines[3], " 0 |AB")
        self.assertEqual(lines[4], " 1 |")
        empty = self.write("empty.frames", b"myb-frames 1\n")
        self.assertEqual(self.run_tool("list", empty), (0, "myb-frames 1: 0 frames\n"))
        code, _, error = self.run_error("show", empty)
        self.assertEqual(code, 2)
        self.assertIn("no frames to show", error)

    def test_diff_reports_cells_and_tracks_character(self):
        path = self.write("walk.frames",
                          render([[" @", ""], ["  @", ""], ["  @", ""]], 5, 2))
        times = self.write("walk.times", render_times([0, 33, 66]))
        code, output = self.run_tool("diff", path, "--times", times, "--track", "@")
        self.assertEqual(code, 0)
        self.assertEqual(output,
                         "frames 1 -> 2: 0 -> 33 ms, delta 33 ms\n"
                         '  row 0 col 1: "@ " -> " @"\n'
                         "frames 2 -> 3: 33 -> 66 ms, delta 33 ms: no cell changes\n"
                         'track "@"\n'
                         "  frame 1: row 0 col 1\n"
                         "  frame 2: row 0 col 2, delta +1 col, row +0, 33 ms\n"
                         "  frame 3: row 0 col 2, delta +0 col, row +0, 33 ms\n")
        # 没有时间文件时只报告帧号与变化；找不到跟踪字符时明确写出。
        code, output = self.run_tool("diff", path, "--track", "#")
        self.assertEqual(code, 0)
        self.assertNotIn(" ms", output)
        self.assertIn('track "#"', output)
        self.assertIn("frame 1: not found", output)

    def test_cjk_and_wide_cells_in_viewer(self):
        path = self.write("cjk.frames", render([["控制台", ""], ["控制", ""]], 12, 2))
        code, output = self.run_tool("show", path, "--frame", 1)
        self.assertEqual(code, 0)
        self.assertIn("控制台", output)
        code, output = self.run_tool("diff", path, "--track", "台")
        self.assertEqual(code, 0)
        self.assertIn("frame 1: row 0 col 4", output)
        self.assertIn("frame 2: not found", output)

    def test_malformed_frame_records_are_rejected(self):
        cases = {
            "no-final-lf.frames": (b"myb-frames 1", "missing final LF"),
            "cr.frames": (b"myb-frames 1\r\n", "CR is not allowed"),
            "bad-header.frames": (b"myb-frames 2\n", "expected first line"),
            "bad-frame-header.frames": (b"myb-frames 1\nframe 1 5x0\n", "invalid frame header"),
            "wrong-number.frames": (b"myb-frames 1\nframe 2 5x1\n\n", "should be 1"),
            "too-wide.frames": (b"myb-frames 1\nframe 1 4x1\nabcd\n", "wider than the safe area"),
            "short-rows.frames": (b"myb-frames 1\nframe 1 4x2\n\n", "needs 2 rows"),
            "control.frames": (b"myb-frames 1\nframe 1 4x1\na\tb\n", "control character"),
            "invalid-utf8.frames": (b"myb-frames 1\nframe 1 4x1\n\xff\n", "not valid UTF-8"),
            "negative-frame.frames": (b"myb-frames 1\nframe -1 5x1\n\n", "invalid frame header"),
        }
        for name, (data, fragment) in cases.items():
            with self.subTest(name=name):
                path = self.write(name, data)
                code, _, error = self.run_error("list", path)
                self.assertEqual(code, 2)
                self.assertIn(fragment, error)

    def test_malformed_time_records_are_rejected(self):
        path = self.write("ok.frames", render([["A", ""], ["B", ""]], 5, 2))
        cases = {
            "bad-header.times": (b"myb-frame-times 2\n", "expected first line"),
            "wrong-count.times": (b"myb-frame-times 1\nframe 1 0\n", "time records for 2 frames"),
            "decreasing.times": (b"myb-frame-times 1\nframe 1 10\nframe 2 9\n", "must not decrease"),
            "wrong-number.times": (b"myb-frame-times 1\nframe 2 0\nframe 1 1\n", "should be 1"),
            "leading-zero.times": (b"myb-frame-times 1\nframe 1 00\nframe 2 1\n",
                                   "invalid frame time line"),
            "overflow.times": (b"myb-frame-times 1\nframe 1 99999999999999999999\n"
                               b"frame 2 1\n", "exceeds Int64"),
        }
        for name, (data, fragment) in cases.items():
            with self.subTest(name=name):
                times = self.write(name, data)
                code, _, error = self.run_error("list", path, "--times", times)
                self.assertEqual(code, 2)
                self.assertIn(fragment, error)
        code, _, error = self.run_error("list", path, "--times",
                                        self.directory / "missing.times")
        self.assertEqual(code, 2)
        self.assertIn("cannot read", error)

    def test_script_output_is_utf8_for_cjk_frames(self):
        path = self.write("utf8.frames", render([["控制台", ""]], 12, 2))
        result = subprocess.run([sys.executable, str(TOOL), "show", str(path)],
                                capture_output=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("控制台".encode("utf-8"), result.stdout)


if __name__ == "__main__":
    unittest.main()
