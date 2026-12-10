"""验证归因分析工具的三张表、字段校验、零工作量与波动超限处理。"""

import contextlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TOOL_PATH = ROOT / "tools/attribute_performance.py"


def temporary_directory():
    directory = ROOT / "build/driver-attribute-temp"
    directory.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix="myb-attribute-", dir=directory)


def load_tool():
    name = "myb_attribute_performance"
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, TOOL_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


TOOL = load_tool()


def measurement(label, myb, python, work, variation=0.04):
    return {
        "label": label,
        "work": work,
        "status": "passed",
        "languages": {
            "myb": {"median_seconds": myb, "variation": variation},
            "python": {"median_seconds": python, "variation": variation},
        },
        "ratio": {
            "wall": myb / python,
            "startup_adjusted": (myb - 0.015) / (python - 0.031),
        },
    }


def startup():
    return {"myb": {"median_seconds": 0.015},
            "python": {"median_seconds": 0.031}}


def synthetic_report():
    mergesort = {
        "name": "mergesort",
        "startup_baseline": startup(),
        "measurements": [
            measurement("n_100k", 0.9, 0.4, 100000),
            measurement("n_1m", 10.0, 4.8, 1000000),
        ],
    }
    merge_ops = {
        "name": "merge_ops",
        "startup_baseline": startup(),
        "measurements": [
            measurement("baseline_1m", 0.35, 0.25, 1000000),
            measurement("read_1m", 0.43, 0.27, 1000000),
            measurement("compare_1m", 0.48, 0.31, 1000000),
            measurement("compare_2m", 0.9, 0.6, 2000000),
        ],
    }
    extra = {
        "name": "integer_dispatch",
        "startup_baseline": startup(),
        "measurements": [measurement("zero_work", 0.5, 0.3, 0)],
    }
    return {"schema_version": 1, "cases": [mergesort, merge_ops, extra]}


class AttributePerformanceTest(unittest.TestCase):
    def setUp(self):
        self.directory = temporary_directory()
        self.path = Path(self.directory.name) / "results.json"
        self.second_path = Path(self.directory.name) / "rerun.json"

    def tearDown(self):
        self.directory.cleanup()

    def write(self, report):
        self.path.write_text(json.dumps(report, ensure_ascii=False), encoding="utf-8")

    def run_tool(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = TOOL.main([str(self.path)])
        return code, stdout.getvalue(), stderr.getvalue()

    def test_normal_report_has_three_tables(self):
        self.write(synthetic_report())
        code, out, err = self.run_tool()
        self.assertEqual(code, 0, err)
        self.assertIn("## 模块对比", out)
        self.assertIn("## 差分操作成本", out)
        self.assertIn("## 规模指数", out)
        self.assertIn("| n_100k |", out)
        self.assertIn("| read_1m | 80.0 | 20.0 |", out)
        self.assertIn("100,000→1,000,000", out)
        self.assertIn("n/a", out)

    def test_missing_field_exits_two(self):
        report = synthetic_report()
        del report["cases"][0]["measurements"][1]["languages"]["myb"]["median_seconds"]
        self.write(report)
        code, _, err = self.run_tool()
        self.assertEqual(code, 2)
        self.assertIn("median_seconds", err)

    def test_zero_work_prints_na(self):
        self.write(synthetic_report())
        code, out, _ = self.run_tool()
        self.assertEqual(code, 0)
        self.assertIn("| integer_dispatch | zero_work | 0 | 0.5000 s | 0.3000 s |", out)
        self.assertIn("| n/a | n/a | 4.00% / 4.00% | passed |", out)

    def test_variation_over_limit_is_inconclusive(self):
        report = synthetic_report()
        report["cases"][0]["measurements"][1]["languages"]["myb"]["variation"] = 0.25
        self.write(report)
        code, out, _ = self.run_tool()
        self.assertEqual(code, 0)
        self.assertIn("| n_1m | 1,000,000 | 10.0000 s | 4.8000 s |", out)
        self.assertIn("inconclusive", out)

    def test_missing_startup_exits_two(self):
        report = synthetic_report()
        del report["cases"][0]["startup_baseline"]
        self.write(report)
        code, _, err = self.run_tool()
        self.assertEqual(code, 2)
        self.assertIn("startup_baseline", err)

    def test_later_report_overrides_same_case(self):
        self.write(synthetic_report())
        rerun = synthetic_report()
        rerun["cases"] = [rerun["cases"][1]]
        rerun["cases"][0]["measurements"][1]["languages"]["myb"]["median_seconds"] = 0.5
        self.second_path.write_text(json.dumps(rerun, ensure_ascii=False), encoding="utf-8")
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = TOOL.main([str(self.path), str(self.second_path)])
        self.assertEqual(code, 0, stderr.getvalue())
        self.assertIn("| read_1m | 150.0 | 20.0 |", stdout.getvalue())


if __name__ == "__main__":
    unittest.main()
