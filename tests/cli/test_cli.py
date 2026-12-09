"""Observe the actual Unicode CLI, independent of the manifest runner."""
import os
from pathlib import Path
import subprocess
import shutil
import sys
import tempfile
import unittest

INTERPRETER = Path(os.environ.get("MYB_INTERPRETER", "build/debug/myb.exe")).resolve()
TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))
import frames  # noqa: E402


class CliTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="myb-cli-")
        self.addCleanup(self.temp.cleanup)
        self.cwd = Path(self.temp.name)

    def invoke(self, *args, stdin=b"", cwd=None):
        return subprocess.run([str(INTERPRETER), *args], cwd=cwd or self.cwd,
                              input=stdin, capture_output=True, timeout=5)

    def test_help_version_and_invalid_usage(self):
        version = self.invoke("--version")
        self.assertEqual((version.returncode, version.stdout, version.stderr),
                         (0, b"myb 0.9.0 (language 0.7)\n", b""))
        help_result = self.invoke("--help")
        self.assertEqual(help_result.returncode, 0)
        self.assertEqual(help_result.stderr, b"")
        expected_help = (
            "Usage: myb [--check] [--frames <file>] [--frames-size <WxH>] "
            "[--frame-times <file>] [--input-script <file>] [--] <file>\n"
            "       myb --help\n"
            "       myb --version\n"
            "Language: expressions, variables, control flow, functions, "
            "structs, arrays, modules, 37 built-ins, and file/text I/O.\n"
        ).encode("utf-8")
        self.assertEqual(help_result.stdout, expected_help)
        for fragment in (b"expressions", b"variables", b"control flow", b"functions",
                         b"structs", b"arrays", b"modules", b"37 built-ins",
                         b"file/text I/O"):
            with self.subTest(fragment=fragment):
                self.assertIn(fragment, help_result.stdout)
        for args in ((), ("--bogus",), ("--check",), ("--help", "x"),
                     ("a", "b"), ("a", "--check"), ("--check", "--check", "x"),
                     ("--frames",), ("--frames", "f", "--check", "x"),
                     ("--frames-size", "8x3", "x"),
                     ("--frames", "f", "--frames", "g", "x"),
                     ("--frames", "f", "--frames-size", "0x3", "x"),
                     ("--frame-times", "t", "x"), ("--input-script", "i", "x"),
                     ("--frames", "f", "--frame-times", "t", "--frame-times", "u", "x"),
                     ("--frames", "f", "--input-script", "i", "--input-script", "j", "x"),
                     ("--frames", "f", "--input-script", "", "x"),
                     ("--frames", "f", "--frame-times", "", "x"),
                     ("--check", "--frames", "f", "--input-script", "i", "x")):
            with self.subTest(args=args):
                failed = self.invoke(*args)
                self.assertEqual(failed.returncode, 2, failed.stderr)
                self.assertEqual(failed.stdout, b"")

    def test_relocated_application_runs_without_development_path(self):
        application = self.cwd / "独立 运行目录"
        application.mkdir()
        interpreter = application / "myb.exe"
        shutil.copy2(INTERPRETER, interpreter)
        for library in INTERPRETER.parent.glob("*.dll"):
            shutil.copy2(library, application / library.name)
        environment = os.environ.copy()
        windows = Path(environment["SYSTEMROOT"])
        environment["PATH"] = os.pathsep.join([str(windows / "System32"), str(windows)])
        version = subprocess.run([str(interpreter), "--version"], cwd=application,
                                 env=environment, input=b"", capture_output=True, timeout=5)
        self.assertEqual((version.returncode, version.stdout, version.stderr),
                         (0, b"myb 0.9.0 (language 0.7)\n", b""))
        script = application / "程序.myb"
        script.write_text('write_text("报告.txt", "北邮😀");print(read_text("报告.txt"));',
                          encoding="utf-8")
        run = subprocess.run([str(interpreter), str(script)], cwd=application,
                             env=environment, input=b"", capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr),
                         (0, "北邮😀\n".encode("utf-8"), b""))
        self.assertEqual((application / "报告.txt").read_bytes(), "北邮😀".encode("utf-8"))

    def test_missing_source_has_no_invented_location_or_call_chain(self):
        result = self.invoke("missing file.myb")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")
        self.assertIn(b"missing file.myb", result.stderr)
        self.assertNotRegex(result.stderr, rb":\d+:\d+:")
        self.assertNotIn(b"call chain", result.stderr)

    def test_missing_source_reports_absolute_path(self):
        cwd = self.cwd / "中文 空格目录"
        cwd.mkdir()
        name = "不存在 文件.myb"
        expected = str(cwd / name).replace("/", "\\").encode("utf-8")
        for mode in [(), ("--check",)]:
            with self.subTest(mode=mode):
                result = self.invoke(*mode, name, cwd=cwd)
                self.assertEqual((result.returncode, result.stdout), (2, b""))
                self.assertIn(expected, result.stderr.replace(b"/", b"\\"))
                self.assertNotRegex(result.stderr, rb":\d+:\d+:")
                self.assertNotIn(b"  at ", result.stderr)
                self.assertEqual(result.stderr.count(b"\n"), 1)

    def test_missing_source_is_resolved_per_cwd(self):
        directories = [self.cwd / "目录 一", self.cwd / "目录 二"]
        for directory in directories:
            directory.mkdir()
        name = "same name.myb"
        for index, cwd in enumerate(directories):
            expected = str(cwd / name).replace("/", "\\").encode("utf-8")
            other = str(directories[1 - index] / name).replace("/", "\\").encode("utf-8")
            for mode in [(), ("--check",)]:
                with self.subTest(cwd=cwd, mode=mode):
                    result = self.invoke(*mode, name, cwd=cwd)
                    self.assertEqual((result.returncode, result.stdout), (2, b""))
                    path_text = result.stderr.replace(b"/", b"\\")
                    self.assertIn(expected, path_text)
                    self.assertNotIn(other, path_text)
                    self.assertNotRegex(result.stderr, rb":\d+:\d+:")
                    self.assertNotIn(b"  at ", result.stderr)

    def test_entry_path_controls_are_escaped(self):
        name = "missing\n\t\u2028source.myb"
        result = self.invoke(name)
        self.assertEqual((result.returncode, result.stdout), (2, b""))
        self.assertIn(b"missing\\n\\t\\u{2028}source.myb", result.stderr)
        self.assertEqual(result.stderr.count(b"\n"), 1)
        self.assertNotIn(b"\t", result.stderr)
        self.assertNotIn("\u2028".encode("utf-8"), result.stderr)

    def test_loaded_source_keeps_absolute_path_and_location(self):
        script = self.cwd / "已有 中文源.myb"
        expected_path = str(script).replace("/", "\\").encode("utf-8")
        for source, location, category in [
                (b"\nlet value = ;", b":2:13: ", b"frontend error"),
                (b"\nprint(1/0);", b":2:8: ", b"runtime error [Arithmetic]")]:
            with self.subTest(category=category):
                script.write_bytes(source)
                result = self.invoke(script.name)
                self.assertEqual((result.returncode, result.stdout), (1, b""))
                self.assertTrue(result.stderr.replace(b"/", b"\\").startswith(
                    expected_path + location + category), result.stderr)

    def test_stderr_failure_preserves_entry_exit(self):
        readonly_file = self.cwd / "readonly.bin"
        readonly_file.write_bytes(b"")
        with readonly_file.open("rb") as readonly:
            result = subprocess.run([str(INTERPRETER), "missing.myb"], cwd=self.cwd,
                                    stdout=subprocess.PIPE, stderr=readonly, timeout=5)
        self.assertEqual((result.returncode, result.stdout), (2, b""))

    def test_missing_import_is_frontend_io_exit_one(self):
        entry = self.cwd / "entry 程序.myb"
        entry.write_text('print("before");\nimport "missing-mod.myb";\nprint("after");',
                         encoding="utf-8")
        for mode in [(), ("--check",)]:
            with self.subTest(mode=mode):
                result = self.invoke(*mode, entry.name)
                # 导入缺失属于程序源码中的加载错误，不是命令行入口 I/O 错误。
                self.assertEqual((result.returncode, result.stdout), (1, b""))
                self.assertIn(b":2:8: frontend error [IO]:", result.stderr)
                self.assertIn(b"missing-mod.myb", result.stderr)
                self.assertIn(b"(OS ", result.stderr)
                self.assertNotIn(b"entry I/O error", result.stderr)

    def test_multi_file_check_does_not_execute_modules(self):
        module = self.cwd / "module 模块.myb"
        module.write_text('print("module ran");\nlet broken = 1 / 0;', encoding="utf-8")
        entry = self.cwd / "entry.myb"
        entry.write_text('import "module 模块.myb";\nprint("main");', encoding="utf-8")
        # --check 覆盖导入闭包但不执行模块顶层代码，也不读取程序 stdin。
        checked = self.invoke("--check", entry.name, stdin=b"\xff\x00")
        self.assertEqual((checked.returncode, checked.stdout, checked.stderr), (0, b"", b""))
        executed = self.invoke(entry.name)
        self.assertEqual((executed.returncode,), (1,))
        self.assertEqual(executed.stdout, b"module ran\n")
        self.assertIn("module 模块.myb:2:".encode("utf-8"), executed.stderr)
        self.assertIn(b"runtime error [Arithmetic]", executed.stderr)

    def test_multiple_source_arguments_are_usage_error(self):
        first = self.cwd / "first.myb"
        second = self.cwd / "second.myb"
        first.write_text('print("first");', encoding="utf-8")
        second.write_text('print("second");', encoding="utf-8")
        for args in ((first.name, second.name), ("--check", first.name, second.name)):
            with self.subTest(args=args):
                # 导入闭包只由源码 import 展开；命令行仍只接受一个入口文件。
                result = self.invoke(*args)
                self.assertEqual((result.returncode, result.stdout), (2, b""))
                self.assertIn(b"usage error", result.stderr)

    def test_unicode_filename_and_terminator_need_no_suffix(self):
        name = "-北邮 文件"
        (self.cwd / name).write_text('print("北邮😀");', encoding="utf-8")
        result = self.invoke("--", name)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "北邮😀\n".encode("utf-8"))
        self.assertEqual(result.stderr, b"")
        check = self.invoke("--check", "--", name, stdin=b"\xff\x00")
        self.assertEqual((check.returncode, check.stdout, check.stderr), (0, b"", b""))

    def test_stdin_is_not_treated_as_source(self):
        result = self.invoke("-", stdin=b"print(3);")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, b"")

    def test_check_preserves_stdin_position_and_working_files(self):
        script = self.cwd / "check-effects.myb"
        script.write_text('write_text("created.txt", read_line());'
                          'print(read_text("missing.txt"));', encoding="utf-8")
        data = self.cwd / "input.bin"
        data.write_bytes(b"\xff\x00sentinel\n")
        before = {p.name: p.read_bytes() for p in self.cwd.iterdir()}
        with data.open("rb", buffering=0) as stream:
            result = subprocess.run([str(INTERPRETER), "--check", str(script)],
                                    cwd=self.cwd, stdin=stream, capture_output=True, timeout=5)
            self.assertEqual(stream.tell(), 0)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))
        self.assertEqual({p.name: p.read_bytes() for p in self.cwd.iterdir()}, before)

    def test_readonly_stdout_reports_runtime_io_at_call_site(self):
        script = self.cwd / "readonly-output.myb"
        script.write_bytes(b"\nprint(3);")
        with script.open("rb") as readonly:
            result = subprocess.run([str(INTERPRETER), str(script)], cwd=self.cwd,
                                    stdin=subprocess.DEVNULL, stdout=readonly,
                                    stderr=subprocess.PIPE, timeout=5)
        self.assertEqual(result.returncode, 1)
        # The Windows host reports native paths, including when MinGW Python's
        # pathlib uses forward slashes for the same absolute file name.
        native_path = str(script).replace("/", "\\")
        self.assertIn((native_path + ":2:1: runtime error [IO]:").encode("utf-8"), result.stderr)
        self.assertEqual(script.read_bytes(), b"\nprint(3);")

    def test_host_command_output_failure_is_exit_three(self):
        script = self.cwd / "readonly.bin"
        script.write_bytes(b"")
        with script.open("rb") as readonly:
            result = subprocess.run([str(INTERPRETER), "--version"], cwd=self.cwd,
                                    stdout=readonly, stderr=subprocess.PIPE, timeout=5)
        self.assertEqual(result.returncode, 3)
        self.assertIn(b"internal error [IO]", result.stderr)

    def test_stderr_failure_preserves_existing_myberror_exit(self):
        script = self.cwd / "failure.myb"
        script.write_bytes(b"print(1/0);")
        with script.open("rb") as readonly:
            result = subprocess.run([str(INTERPRETER), str(script)], cwd=self.cwd,
                                    stdout=subprocess.PIPE, stderr=readonly, timeout=5)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b"")

    def test_frames_option_writes_frame_record(self):
        script = self.cwd / "frame.myb"
        script.write_text(
            'screen_begin();screen_draw(0,0,"HI",15,0);screen_flush();screen_end();\n',
            encoding="utf-8")
        result = self.invoke("--frames-size", "8x3", "--frames", "frames.txt", script.name)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))
        self.assertEqual((self.cwd / "frames.txt").read_bytes(),
                         b"myb-frames 1\nframe 1 8x3\nHI\n\n\n")

    def test_frames_zero_frames_and_usage_errors(self):
        script = self.cwd / "plain.myb"
        script.write_text('print("x");', encoding="utf-8")
        result = self.invoke("--frames", "empty.txt", script.name)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"x\n", b""))
        self.assertEqual((self.cwd / "empty.txt").read_bytes(), b"myb-frames 1\n")
        for args in (("--check", "--frames", "check.txt", script.name),
                     ("--frames-size", "8x3", script.name),
                     ("--frames", "a.txt", "--frames", "b.txt", script.name),
                     ("--frames", "a.txt", "--frames-size", "0x3", script.name),
                     ("--frames", "a.txt", "--frames-size", "1001x3", script.name),
                     ("--frames", "a.txt", "--frames-size", "1000x101", script.name),
                     ("--frames", "a.txt", "--frames-size", "8X3", script.name),
                     ("--frames", "a.txt", "--frames-size", "8x3x4", script.name),
                     ("--frames",)):
            with self.subTest(args=args):
                failed = self.invoke(*args)
                self.assertEqual(failed.returncode, 2, failed.stderr)
                self.assertEqual(failed.stdout, b"")
        self.assertFalse((self.cwd / "check.txt").exists())

    def test_frames_default_size_and_blank_frame(self):
        script = self.cwd / "default.myb"
        script.write_text("screen_begin();screen_flush();screen_end();", encoding="utf-8")
        result = self.invoke("--frames", "frames.txt", script.name)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))
        data = (self.cwd / "frames.txt").read_bytes()
        self.assertTrue(data.startswith(b"myb-frames 1\nframe 1 80x25\n"))
        self.assertEqual(data.count(b"\n"), 1 + 1 + 25)

    def test_frames_runtime_error_retains_published_frame(self):
        script = self.cwd / "frame-error.myb"
        script.write_text(
            'screen_begin();screen_draw(0,0,"A",15,0);screen_flush();print(1 / 0);',
            encoding="utf-8")
        result = self.invoke("--frames-size", "12x3", "--frames", "frames.txt", script.name)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b"")
        self.assertIn(b"runtime error [Arithmetic]", result.stderr)
        self.assertEqual((self.cwd / "frames.txt").read_bytes(),
                         b"myb-frames 1\nframe 1 12x3\nA\n\n\n")

    def test_frames_write_failure_is_exit_three(self):
        script = self.cwd / "plain.myb"
        script.write_text('print("ok");', encoding="utf-8")
        target = self.cwd / "frames-dir"
        target.mkdir()
        result = self.invoke("--frames", target.name, script.name)
        self.assertEqual(result.returncode, 3)
        self.assertEqual(result.stdout, b"ok\n")
        self.assertIn(b"frame record error", result.stderr)

    def test_input_script_drives_animation_and_frame_times(self):
        script = self.cwd / "walk.myb"
        script.write_text(
            'let x = 1;\n'
            'screen_begin();\n'
            'let f = 0;\n'
            'while (f < 3) {\n'
            '    screen_clear();\n'
            '    screen_draw(0, x, "@", 15, 0);\n'
            '    screen_flush();\n'
            '    if (key_down("d")) { x = x + 1; }\n'
            '    let key = poll_key();\n'
            '    sleep_ms(33);\n'
            '    f = f + 1;\n'
            '}\n'
            'screen_end();\n',
            encoding="utf-8")
        (self.cwd / "walk.input").write_text("0 d down\n66 d up\n", encoding="utf-8")
        result = self.invoke("--frames", "walk.frames", "--frames-size", "8x3",
                             "--frame-times", "walk.times", "--input-script", "walk.input",
                             script.name)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))
        self.assertEqual((self.cwd / "walk.frames").read_bytes(),
                         b"myb-frames 1\nframe 1 8x3\n @\n\n\n"
                         b"frame 2 8x3\n  @\n\n\nframe 3 8x3\n   @\n\n\n")
        self.assertEqual((self.cwd / "walk.times").read_bytes(),
                         b"myb-frame-times 1\nframe 1 0\nframe 2 33\nframe 3 66\n")

    def test_input_script_usage_errors(self):
        script = self.cwd / "plain.myb"
        script.write_text('print("x");', encoding="utf-8")
        cases = [
            ("0 w\n", b'bad.input:1: expected "<time> <key> <down|up|tap>"'),
            ("-1 w tap\n", b"bad.input:1: time must be a non-negative decimal Int64"),
            ("9223372036854775808 w tap\n",
             b"bad.input:1: time must be a non-negative decimal Int64"),
            ("0 nope tap\n", b"bad.input:1: unknown key"),
            ("0 w press\n", b"bad.input:1: expected action down, up or tap"),
            ("5 w tap\n4 w tap\n",
             b"bad.input:2: events must be ordered by non-decreasing time"),
        ]
        for content, fragment in cases:
            with self.subTest(content=content):
                (self.cwd / "bad.input").write_text(content, encoding="utf-8")
                result = self.invoke("--frames", "bad.frames", "--frame-times", "bad.times",
                                     "--input-script", "bad.input", script.name)
                self.assertEqual((result.returncode, result.stdout), (2, b""))
                self.assertIn(fragment, result.stderr)
                self.assertFalse((self.cwd / "bad.frames").exists())
                self.assertFalse((self.cwd / "bad.times").exists())
        result = self.invoke("--frames", "bad.frames", "--input-script", "missing.input",
                             script.name)
        self.assertEqual((result.returncode, result.stdout), (2, b""))
        self.assertIn(b"cannot read input script missing.input", result.stderr)

    def test_frame_times_dependency_and_zero_frames(self):
        script = self.cwd / "plain.myb"
        script.write_text('print("x");', encoding="utf-8")
        result = self.invoke("--frames", "empty.frames", "--frame-times", "empty.times",
                             script.name)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"x\n", b""))
        self.assertEqual((self.cwd / "empty.frames").read_bytes(), b"myb-frames 1\n")
        self.assertEqual((self.cwd / "empty.times").read_bytes(), b"myb-frame-times 1\n")

    def test_frame_times_retained_on_runtime_error(self):
        script = self.cwd / "frame-times-error.myb"
        script.write_text(
            'screen_begin();screen_draw(0,0,"A",15,0);screen_flush();print(1 / 0);',
            encoding="utf-8")
        result = self.invoke("--frames", "error.frames", "--frames-size", "8x3",
                             "--frame-times", "error.times", script.name)
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"runtime error [Arithmetic]", result.stderr)
        self.assertEqual((self.cwd / "error.frames").read_bytes(),
                         b"myb-frames 1\nframe 1 8x3\nA\n\n\n")
        self.assertEqual((self.cwd / "error.times").read_bytes(),
                         b"myb-frame-times 1\nframe 1 0\n")

    def test_frame_times_write_failure_is_exit_three(self):
        script = self.cwd / "plain.myb"
        script.write_text('print("ok");', encoding="utf-8")
        target = self.cwd / "times-dir"
        target.mkdir()
        result = self.invoke("--frames", "frames.txt", "--frame-times", target.name,
                             script.name)
        self.assertEqual(result.returncode, 3)
        self.assertEqual(result.stdout, b"ok\n")
        self.assertIn(b"cannot write frame time file", result.stderr)
        self.assertTrue((self.cwd / "frames.txt").exists())
        # 程序已经失败时保留运行错误与该退出码，时间文件写失败不覆盖首错。
        failing = self.cwd / "failing.myb"
        failing.write_text("print(1 / 0);", encoding="utf-8")
        result = self.invoke("--frames", "failure.frames", "--frame-times", target.name,
                             failing.name)
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"runtime error [Arithmetic]", result.stderr)
        self.assertNotIn(b"frame time file", result.stderr)


    def test_python_display_width_matches_text_width(self):
        samples = ["", "ASCII", "北邮", "e\u0301", "😀", "ＡＢ", "\u0301x", "a北😀b"]
        lines = "".join(f'print(text_width("{sample}"));\n' for sample in samples)
        script = self.cwd / "widths.myb"
        script.write_text(lines, encoding="utf-8")
        result = self.invoke(script.name)
        self.assertEqual(result.returncode, 0, result.stderr)
        actual = [int(line) for line in result.stdout.decode("utf-8").splitlines()]
        expected = [frames.text_width(sample) for sample in samples]
        self.assertEqual(actual, expected)

    def test_frames_tool_reads_interpreter_animation(self):
        script = self.cwd / "motion.myb"
        script.write_text(
            'screen_begin();screen_draw(0,0,"A",15,0);screen_flush();'
            'sleep_ms(33);screen_clear();screen_draw(0,1,"A",15,0);screen_flush();'
            'screen_end();',
            encoding="utf-8")
        result = self.invoke("--frames", "motion.frames", "--frames-size", "8x3",
                             "--frame-times", "motion.times", script.name)
        self.assertEqual(result.returncode, 0, result.stderr)
        listed = subprocess.run([sys.executable, str(TOOLS / "frames.py"), "list",
                                 str(self.cwd / "motion.frames"),
                                 "--times", str(self.cwd / "motion.times")],
                                capture_output=True, timeout=15)
        self.assertEqual(listed.returncode, 0, listed.stderr)
        output = listed.stdout.decode("utf-8")
        self.assertIn("2 frames", output)
        self.assertIn("33", output)
        diffed = subprocess.run([sys.executable, str(TOOLS / "frames.py"), "diff",
                                 str(self.cwd / "motion.frames"), "--track", "A"],
                                capture_output=True, timeout=15)
        self.assertEqual(diffed.returncode, 0, diffed.stderr)
        self.assertIn(b"row 0 col 0", diffed.stdout)


if __name__ == "__main__":
    unittest.main()
