"""验证 benchmark 结果汇总工具的结构校验、摘要写出与变化字段处理。"""

import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TOOL_PATH = ROOT / "tools/summarize_benchmark.py"


def temporary_directory():
    directory = ROOT / "build/driver-summary-temp"
    directory.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix="myb-summary-", dir=directory)


def load_tool():
    name = "myb_summarize_benchmark"
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, TOOL_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


TOOL = load_tool()


def language(median, variation=0.02):
    return {
        "runs": [
            {
                "command": ["myb.exe", "case.myb"],
                "seconds": median,
                "exit": 0,
                "cpu_user_seconds": median * 0.8,
                "cpu_kernel_seconds": median * 0.1,
                "peak_working_set_bytes": 1024 * 1024,
                "stdout_hex": "00ff",
                "stderr_hex": "",
                "error": None,
            }
        ],
        "median_seconds": median,
        "min_seconds": median,
        "max_seconds": median,
        "variation": variation,
        "median_cpu_seconds": median * 0.9,
        "median_peak_working_set_bytes": 1024 * 1024,
        "throughput": 1000.0,
    }


def measurement(label, status="passed", languages=None, ratio=None):
    return {
        "label": label,
        "work": 1000,
        "languages": languages if languages is not None else {
            "myb": language(0.2),
            "python": language(0.4, 0.04),
        },
        "warmup": {"myb": [], "python": []},
        "ratio": ratio if ratio is not None else {
            "wall": 0.5,
            "myb_minus_startup_seconds": 0.18,
            "python_minus_startup_seconds": 0.37,
            "startup_adjusted": 0.49,
        },
        "status": status,
        "reasons": [] if status == "passed" else ["python variation 25.0% exceeds 20%"],
    }


def report(status="passed", cases=None):
    return {
        "schema_version": 1,
        "tool": "tools/benchmark.py",
        "started_at": "2026-12-07T12:00:00+00:00",
        "finished_at": "2026-12-07T12:01:00+00:00",
        "status": status,
        "settings": {
            "rounds": 10,
            "timeout_seconds": 120.0,
            "min_median_seconds": 0.1,
            "max_variation": 0.2,
            "cases": ["sample"],
        },
        "environment": {
            "commit": "abc123",
            "myb": {"path": "build/release/myb.exe", "sha256": "00", "dlls": []},
        },
        "execution_controls": {"status": "restored", "selected_cpu": 14},
        "cases": cases if cases is not None else [
            {
                "name": "sample",
                "module": "calls_frames",
                "description": "测试用例",
                "scripts": {"myb": "sample.myb", "python": "sample.py"},
                "status": "passed",
                "reasons": [],
                "correctness": {
                    "startup": {
                        "label": None, "ok": True,
                        "myb": {"exit": 0, "stdout_hex": "30", "expected_hex": "30",
                                "stderr_hex": "", "seconds": 0.01, "error": None},
                        "python": {"exit": 0, "stdout_hex": "30", "expected_hex": "30",
                                   "stderr_hex": "", "seconds": 0.02, "error": None},
                    },
                    "inputs": [{"label": "small", "ok": True}],
                    "boundary": [{"label": "zero", "ok": True}],
                    "invalid": [{"stdin_hex": "626164", "ok": True,
                                 "myb": {"exit": 1, "error": None},
                                 "python": {"exit": 1, "error": None}}],
                    "invalid_skipped": False,
                },
                "startup_baseline": {
                    "myb": {"runs": [], "median_seconds": 0.01},
                    "python": {"runs": [], "median_seconds": 0.02},
                },
                "measurements": [measurement("small")],
            }
        ],
    }


def write_report(base, content, name="results.json"):
    path = base / name
    path.write_text(json.dumps(content, ensure_ascii=False, indent=2), encoding="utf-8")
    return path


def run_cli(arguments):
    stdout, stderr = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
        code = TOOL.main(arguments)
    return code, stdout.getvalue(), stderr.getvalue()


def assert_no_hex_keys(test, value):
    if isinstance(value, dict):
        for key, item in value.items():
            test.assertFalse(key.endswith("_hex"), key)
            assert_no_hex_keys(test, item)
    elif isinstance(value, list):
        for item in value:
            assert_no_hex_keys(test, item)


class SummaryTests(unittest.TestCase):
    def test_writes_summary_without_raw_output(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            write_report(base, report())
            code, stdout, stderr = run_cli([str(base)])
            self.assertEqual(code, 0, stderr)
            summary = base / "results.summary.json"
            self.assertTrue(summary.is_file())
            data = json.loads(summary.read_text(encoding="utf-8"))
            assert_no_hex_keys(self, data)
            measurement_entry = data["cases"][0]["measurements"][0]
            self.assertEqual(measurement_entry["languages"]["myb"]["median_seconds"], 0.2)
            self.assertIn("status: passed", stdout)
            self.assertIn("startup myb: median=0.0100s", stdout)
            self.assertIn("ratio: wall=0.5000", stdout)
            self.assertIn("summary:", stdout)

    def test_accepts_partial_and_failed_cases(self):
        failed = {
            "name": "failed_case",
            "module": "calls_frames",
            "description": "失败用例",
            "scripts": {"myb": "failed.myb", "python": "failed.py"},
            "status": "failed",
            "reasons": ["small myb: exit 1"],
            "correctness": None,
            "startup_baseline": None,
            "measurements": [
                measurement("small", status="failed", languages={"myb": language(0.2)}),
            ],
        }
        with temporary_directory() as temporary:
            base = Path(temporary)
            path = write_report(base, report("failed", [failed]))
            code, stdout, stderr = run_cli([str(path), "--no-write"])
            self.assertEqual(code, 0, stderr)
            self.assertIn("[failed_case] failed", stdout)
            self.assertIn("startup: not measured", stdout)
            self.assertIn("myb: median=0.2000s", stdout)
            self.assertNotIn("python: median", stdout)
            self.assertFalse((base / "results.summary.json").exists())

    def test_rejects_wrong_schema_and_tool(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            wrong_version = report()
            wrong_version["schema_version"] = 2
            write_report(base, wrong_version)
            code, _, stderr = run_cli([str(base), "--no-write"])
            self.assertEqual(code, 1)
            self.assertIn("schema_version", stderr)
            self.assertFalse((base / "results.summary.json").exists())

            wrong_tool = report()
            wrong_tool["tool"] = "tools/check_performance.py"
            write_report(base, wrong_tool)
            code, _, stderr = run_cli([str(base), "--no-write"])
            self.assertEqual(code, 1)
            self.assertIn("not a results file", stderr)

    def test_rejects_malformed_json(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            (base / "results.json").write_text("{", encoding="utf-8")
            code, _, stderr = run_cli([str(base)])
            self.assertEqual(code, 1)
            self.assertIn("cannot read", stderr)

    def test_output_option_and_multiple_inputs(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            first = base / "first"
            second = base / "second"
            first.mkdir()
            second.mkdir()
            write_report(first, report())
            write_report(second, report())
            output = base / "combined.json"
            code, stdout, stderr = run_cli([str(first), "--output", str(output)])
            self.assertEqual(code, 0, stderr)
            self.assertTrue(output.is_file())
            self.assertIn("summary:", stdout)

            code, stdout, stderr = run_cli([str(first), str(second), "--no-write"])
            self.assertEqual(code, 0, stderr)
            self.assertEqual(stdout.count("results:"), 2)

    def test_nonfinite_values_remain_valid_json(self):
        with temporary_directory() as temporary:
            base = Path(temporary)
            item = report()
            item["cases"][0]["measurements"][0]["ratio"]["wall"] = float("inf")
            item["cases"][0]["measurements"][0]["ratio"]["startup_adjusted"] = float("nan")
            write_report(base, item)
            code, _, stderr = run_cli([str(base)])
            self.assertEqual(code, 0, stderr)
            text = (base / "results.summary.json").read_text(encoding="utf-8")
            self.assertNotIn("Infinity", text)
            self.assertNotIn("NaN", text)
            data = json.loads(text)
            self.assertEqual(data["cases"][0]["measurements"][0]["ratio"]["wall"], "inf")
            self.assertEqual(data["cases"][0]["measurements"][0]["ratio"]["startup_adjusted"],
                             "nan")


if __name__ == "__main__":
    unittest.main()
