"""验证多用例性能驱动的用例契约、正确性门、测量统计与结果输出。"""

import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
TOOL_PATH = ROOT / "tools/benchmark.py"


def temporary_directory():
    directory = ROOT / "build/driver-benchmark-temp"
    directory.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix="myb-benchmark-", dir=directory)


def load_tool():
    name = "myb_benchmark"
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, TOOL_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


TOOL = load_tool()


def write_case(base, name="sample", **overrides):
    directory = base / name
    directory.mkdir(parents=True, exist_ok=True)
    (directory / f"{name}.myb").write_text("# myb\n", encoding="utf-8")
    (directory / f"{name}.py").write_text("# python\n", encoding="utf-8")
    manifest = {
        "schema_version": 1,
        "name": name,
        "module": "dispatch_arithmetic",
        "description": "测试用整数循环",
        "myb_script": f"{name}.myb",
        "python_script": f"{name}.py",
        "startup": {"stdin": "0\n", "expect_stdout": "0\n"},
        "inputs": [{"label": "small", "stdin": "2\n", "expect_stdout": "2\n", "work": 2}],
        "boundary_inputs": [{"label": "zero", "stdin": "0\n", "expect_stdout": "0\n"}],
        "invalid_inputs": [{"stdin": "bad\n"}],
    }
    manifest.update(overrides)
    (directory / "case.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    return directory


SUCCESS = {b"0\n": b"0\n", b"2\n": b"2\n"}


def default_response(language, stdin, occurrence, require_metrics):
    if stdin in SUCCESS:
        return 0, SUCCESS[stdin], b""
    return 1, b"", b"invalid input"


def constant_timing(language, stdin, occurrence):
    if stdin == b"0\n":
        return 0.05 if language == "myb" else 0.03
    return 0.30 if language == "myb" else 0.15


class FakeExecutor:
    """按命令语言与 stdin 返回可重复的进程结果，不启动真实进程。"""

    def __init__(self, response=None, timing=None):
        self.response = response or default_response
        self.timing = timing or constant_timing
        self.calls = []
        self.counts = {"myb": 0, "python": 0}

    @staticmethod
    def language(command):
        name = Path(str(command[0])).name.lower()
        return "myb" if name.startswith("myb") else "python"

    def __call__(self, command, stdin_bytes, cwd, timeout, require_metrics):
        self.calls.append({"command": [str(part) for part in command],
                           "stdin": stdin_bytes, "require_metrics": require_metrics})
        language = self.language(command)
        occurrence = self.counts[language]
        self.counts[language] += 1
        seconds = self.timing(language, stdin_bytes, occurrence)
        exit_code, stdout, stderr = self.response(language, stdin_bytes, occurrence,
                                                  require_metrics)
        metrics = require_metrics
        return TOOL.Execution(seconds=seconds, exit=exit_code, stdout=stdout,
                              stderr=stderr,
                              cpu_user=0.10 if metrics else None,
                              cpu_kernel=0.05 if metrics else None,
                              peak_working_set=1024 * 1024 if metrics else None)


class FakeScope:
    def __init__(self, fail=False):
        self.fail = fail
        self.details = {"status": "test", "errors": []}

    def __enter__(self):
        if self.fail:
            raise RuntimeError("measurement control failed")
        return self

    def __exit__(self, exc_type, exc, traceback):
        return False


def write_json_report(path, report):
    path.write_bytes((json.dumps(report, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))


class FakePerformance:
    def __init__(self, fail=False):
        self.scope_fail = fail

    def MeasurementScope(self):
        return FakeScope(self.scope_fail)

    @staticmethod
    def write_report(path, report):
        write_json_report(path, report)


class CaseLoadingTests(unittest.TestCase):
    def test_load_cases_sorted_and_complete(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            write_case(base, "b_case")
            write_case(base, "a_case")
            cases = TOOL.load_cases(base)
            self.assertEqual([case.name for case in cases], ["a_case", "b_case"])
            case = cases[0]
            self.assertEqual(case.module, "dispatch_arithmetic")
            self.assertEqual(case.startup.expect_stdout, b"0\n")
            self.assertEqual(case.inputs[0].stdin, b"2\n")
            self.assertEqual(case.inputs[0].work, 2)

    def test_name_must_match_directory(self):
        with temporary_directory() as temporary:
            directory = write_case(Path(temporary))
            manifest = json.loads((directory / "case.json").read_text(encoding="utf-8"))
            manifest["name"] = "other"
            (directory / "case.json").write_text(json.dumps(manifest), encoding="utf-8")
            with self.assertRaises(TOOL.BenchmarkConfigError):
                TOOL.load_case(directory)

    def test_unknown_field_rejected(self):
        with temporary_directory() as temporary:
            directory = write_case(Path(temporary), extra="x")
            with self.assertRaises(TOOL.BenchmarkConfigError):
                TOOL.load_case(directory)

    def test_file_input_and_expected_forms(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            directory = write_case(
                base,
                startup={"stdin_file": "startup.in", "expect_stdout_file": "startup.out"},
                inputs=[{"label": "file", "stdin_file": "input.in",
                         "expect_stdout_file": "input.out", "work": 3}])
            (directory / "startup.in").write_bytes(b"0\n")
            (directory / "startup.out").write_bytes(b"0\n")
            (directory / "input.in").write_bytes(b"3\n")
            (directory / "input.out").write_bytes(b"3\n")
            case = TOOL.load_case(directory)
            self.assertEqual(case.startup.stdin, b"0\n")
            self.assertEqual(case.inputs[0].stdin, b"3\n")
            self.assertEqual(case.inputs[0].expect_stdout, b"3\n")

    def test_missing_script_rejected(self):
        with temporary_directory() as temporary:
            directory = write_case(Path(temporary), myb_script="missing.myb")
            with self.assertRaises(TOOL.BenchmarkConfigError):
                TOOL.load_case(directory)

    def test_unknown_module_rejected(self):
        with temporary_directory() as temporary:
            directory = write_case(Path(temporary), module="not_a_module")
            with self.assertRaises(TOOL.BenchmarkConfigError):
                TOOL.load_case(directory)


class CorrectnessTests(unittest.TestCase):
    def test_output_mismatch_fails_without_measurement(self):
        def response(language, stdin, occurrence, require_metrics):
            if language == "myb":
                return 0, b"wrong\n", b""
            return 0, SUCCESS.get(stdin, b"0\n"), b""

        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            executor = FakeExecutor(response=response)
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), executor, False)
            self.assertEqual(result["status"], "failed")
            self.assertTrue(result["reasons"])
            self.assertEqual(result["measurements"], [])
            self.assertFalse(any(call["require_metrics"] for call in executor.calls))

    def test_invalid_input_must_exit_nonzero(self):
        def response(language, stdin, occurrence, require_metrics):
            if stdin == b"bad\n":
                return 0, b"", b""
            return 0, SUCCESS[stdin], b""

        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            executor = FakeExecutor(response=response)
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), executor, False)
            self.assertEqual(result["status"], "failed")
            self.assertFalse(result["correctness"]["invalid"][0]["ok"])

    def test_passed_case_records_correctness(self):
        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), FakeExecutor(), False)
            self.assertTrue(result["correctness"]["startup"]["ok"])
            self.assertTrue(result["correctness"]["inputs"][0]["ok"])
            self.assertTrue(result["correctness"]["invalid"][0]["ok"])


class MeasurementTests(unittest.TestCase):
    def test_statistics_ratio_and_rounds(self):
        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            executor = FakeExecutor()
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), executor, False)
            self.assertEqual(result["status"], "passed")
            measurement = result["measurements"][0]
            myb = measurement["languages"]["myb"]
            python = measurement["languages"]["python"]
            self.assertAlmostEqual(myb["median_seconds"], 0.30)
            self.assertAlmostEqual(python["median_seconds"], 0.15)
            self.assertAlmostEqual(measurement["ratio"]["wall"], 2.0)
            self.assertAlmostEqual(measurement["ratio"]["myb_minus_startup_seconds"], 0.25)
            self.assertAlmostEqual(measurement["ratio"]["startup_adjusted"], 0.25 / 0.12)
            self.assertAlmostEqual(myb["throughput"], 2 / 0.30)
            self.assertEqual(len(myb["runs"]), 10)
            self.assertEqual(len(python["runs"]), 10)
            self.assertEqual(len(measurement["warmup"]["myb"]), 1)
            measured = [call for call in executor.calls
                        if call["stdin"] == b"2\n" and call["require_metrics"]]
            self.assertEqual(len(measured), 22)
            order = [FakeExecutor.language(call["command"]) for call in measured[2:]]
            self.assertEqual(order[:2], ["myb", "python"])
            self.assertEqual(order[2:4], ["python", "myb"])

    def test_short_median_is_inconclusive(self):
        def timing(language, stdin, occurrence):
            return 0.02 if stdin == b"0\n" else 0.05

        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), FakeExecutor(timing=timing), False)
            self.assertEqual(result["status"], "inconclusive")
            self.assertTrue(any("below 100 ms" in reason for reason in result["reasons"]))

    def test_noise_is_inconclusive(self):
        def timing(language, stdin, occurrence):
            if stdin == b"0\n":
                return 0.02
            if language == "myb":
                return 0.20 if occurrence % 2 == 0 else 0.40
            return 0.15

        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), FakeExecutor(timing=timing), False)
            self.assertEqual(result["status"], "inconclusive")
            self.assertTrue(any("exceeds 20%" in reason for reason in result["reasons"]))

    def test_measurement_failure_marks_case_failed(self):
        def response(language, stdin, occurrence, require_metrics):
            if require_metrics and stdin == b"2\n":
                return 0, b"2\n", b"late failure"
            if stdin in SUCCESS:
                return 0, SUCCESS[stdin], b""
            return 1, b"", b"invalid input"

        with temporary_directory() as temporary:
            case = TOOL.load_case(write_case(Path(temporary)))
            result = TOOL.run_case(case, Path("myb.exe"), Path("python.exe"),
                                   TOOL.Settings(rounds=10), FakeExecutor(response=response), False)
            self.assertEqual(result["status"], "failed")
            self.assertTrue(result["reasons"])


class CommandLineTests(unittest.TestCase):
    def _fake_build(self, base, build_type="Release"):
        build = base / "build"
        build.mkdir()
        executable = build / "myb.exe"
        executable.write_bytes(b"MZ fake executable")
        (build / "CMakeCache.txt").write_text(
            f"CMAKE_BUILD_TYPE:STRING={build_type}\n", encoding="utf-8")
        return executable

    def _layout(self, temporary, build_type="Release"):
        base = Path(temporary)
        cases = base / "cases"
        cases.mkdir()
        write_case(cases)
        return base, cases, self._fake_build(base, build_type)

    def test_list_prints_cases(self):
        with temporary_directory() as temporary:
            base, cases, _ = self._layout(temporary)
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                code = TOOL.main(["--list"], executor=FakeExecutor(), cases_dir=cases)
            self.assertEqual(code, 0)
            self.assertIn("sample", output.getvalue())
            self.assertIn("dispatch_arithmetic", output.getvalue())

    def test_only_correctness_skips_measurement(self):
        with temporary_directory() as temporary:
            base, cases, executable = self._layout(temporary)
            executor = FakeExecutor()
            code = TOOL.main(["--only-correctness", "--myb", str(executable),
                              "--python", sys.executable],
                             executor=executor, cases_dir=cases)
            self.assertEqual(code, 0)
            self.assertFalse(any(call["require_metrics"] for call in executor.calls))

    def test_measurement_writes_results_json(self):
        with temporary_directory() as temporary:
            base, cases, executable = self._layout(temporary)
            output = base / "results"
            code = TOOL.main(["--myb", str(executable), "--python", sys.executable,
                              "--output", str(output), "--rounds", "10", "--all"],
                             executor=FakeExecutor(), check_performance=FakePerformance(),
                             cases_dir=cases)
            self.assertEqual(code, 0)
            report = json.loads((output / "results.json").read_text(encoding="utf-8"))
            self.assertEqual(report["schema_version"], 1)
            self.assertEqual(report["status"], "passed")
            self.assertEqual(report["cases"][0]["name"], "sample")
            self.assertEqual(report["environment"]["myb"]["build_config"]["status"], "release")
            self.assertEqual(report["execution_controls"]["status"], "test")
            self.assertAlmostEqual(
                report["cases"][0]["measurements"][0]["ratio"]["wall"], 2.0)

    def test_debug_build_rejected(self):
        with temporary_directory() as temporary:
            base, cases, executable = self._layout(temporary, build_type="Debug")
            code = TOOL.main(["--myb", str(executable), "--python", sys.executable,
                              "--output", str(base / "results")],
                             executor=FakeExecutor(), check_performance=FakePerformance(),
                             cases_dir=cases)
            self.assertEqual(code, 2)

    def test_output_directory_must_be_empty(self):
        with temporary_directory() as temporary:
            base, cases, executable = self._layout(temporary)
            output = base / "results"
            output.mkdir()
            (output / "existing.txt").write_text("keep", encoding="utf-8")
            code = TOOL.main(["--myb", str(executable), "--python", sys.executable,
                              "--output", str(output)],
                             executor=FakeExecutor(), check_performance=FakePerformance(),
                             cases_dir=cases)
            self.assertEqual(code, 2)
            self.assertTrue((output / "existing.txt").is_file())

    def test_control_failure_marks_case_failed(self):
        with temporary_directory() as temporary:
            base, cases, executable = self._layout(temporary)
            output = base / "results"
            code = TOOL.main(["--myb", str(executable), "--python", sys.executable,
                              "--output", str(output)],
                             executor=FakeExecutor(),
                             check_performance=FakePerformance(fail=True),
                             cases_dir=cases)
            self.assertEqual(code, 1)
            report = json.loads((output / "results.json").read_text(encoding="utf-8"))
            self.assertEqual(report["status"], "failed")
            self.assertEqual(report["execution_controls"]["status"], "failed")

    def test_build_config_cache_missing_is_recorded(self):
        with temporary_directory() as temporary:
            build = Path(temporary) / "build"
            build.mkdir()
            executable = build / "myb.exe"
            executable.write_bytes(b"MZ")
            config = TOOL.read_build_config(executable)
            self.assertEqual(config["status"], "unavailable")


if __name__ == "__main__":
    unittest.main()
