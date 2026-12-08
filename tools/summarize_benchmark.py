"""汇总 tools/benchmark.py 生成的 results.json。

读取一个或多个运行目录或 results.json 文件，校验 benchmark 结果结构，
去掉体积很大的原始输出字段（*_hex）后写入 results.summary.json，
并在标准输出打印用例、测量项与中位数表。

汇总只读取结果，不重新运行基准，也不把汇总文件当作新的测量证据。
"""

from __future__ import annotations

import argparse
import json
import math
import os
import sys
from pathlib import Path

SCHEMA_VERSION = 1
DRIVER_NAME = "tools/benchmark.py"
RESULTS_NAME = "results.json"
SUMMARY_NAME = "results.summary.json"
STATUSES = {"passed", "inconclusive", "failed"}


class SummaryError(ValueError):
    """输入不是可汇总的 benchmark 结果或无法写出汇总。"""


def _require(condition: bool, message: str) -> None:
    if not condition:
        raise SummaryError(message)


def locate_results(path: Path) -> Path:
    """把运行目录或 results.json 路径统一为 results.json 文件路径。"""
    if path.is_dir():
        candidate = path / RESULTS_NAME
        _require(candidate.is_file(), f"missing {RESULTS_NAME} in {path}")
        return candidate
    _require(path.is_file(), f"results file does not exist: {path}")
    return path


def load_results(path: Path) -> dict:
    """读取并校验 benchmark 结果；结构错误时抛出 SummaryError。"""
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SummaryError(f"cannot read {path}: {error}") from error
    validate_results(data, path)
    return data


def validate_results(data: object, path: Path) -> None:
    """校验与具体用例无关的稳定结构；允许失败或中途停止的结果。"""
    where = str(path)
    _require(isinstance(data, dict), f"{where}: root must be an object")
    version = data.get("schema_version")
    _require(isinstance(version, int) and not isinstance(version, bool)
             and version == SCHEMA_VERSION,
             f"{where}: schema_version must be {SCHEMA_VERSION}")
    _require(data.get("tool") == DRIVER_NAME,
             f"{where}: not a results file written by {DRIVER_NAME}")
    status = data.get("status")
    _require(isinstance(status, str) and status in STATUSES,
             f"{where}: invalid top-level status")
    settings = data.get("settings")
    _require(isinstance(settings, dict), f"{where}: settings must be an object")
    rounds = settings.get("rounds")
    _require(isinstance(rounds, int) and not isinstance(rounds, bool) and rounds > 0,
             f"{where}: settings.rounds must be a positive integer")
    cases = data.get("cases")
    _require(isinstance(cases, list) and cases, f"{where}: cases must be a non-empty list")
    for index, case in enumerate(cases):
        case_where = f"{where}.cases[{index}]"
        _require(isinstance(case, dict), f"{case_where}: must be an object")
        name = case.get("name")
        _require(isinstance(name, str) and name, f"{case_where}: name must be non-empty text")
        case_status = case.get("status")
        _require(isinstance(case_status, str) and case_status in STATUSES,
                 f"{case_where}.status is invalid")
        measurements = case.get("measurements", [])
        _require(isinstance(measurements, list), f"{case_where}.measurements must be a list")
        for position, measurement in enumerate(measurements):
            measurement_where = f"{case_where}.measurements[{position}]"
            _require(isinstance(measurement, dict), f"{measurement_where}: must be an object")
            label = measurement.get("label")
            _require(isinstance(label, str) and label,
                     f"{measurement_where}: label must be non-empty text")
            measurement_status = measurement.get("status")
            _require(isinstance(measurement_status, str) and measurement_status in STATUSES,
                     f"{measurement_where}.status is invalid")
            languages = measurement.get("languages", {})
            _require(isinstance(languages, dict),
                     f"{measurement_where}.languages must be an object")


def strip_raw_output(value: object) -> object:
    """递归删除 *_hex 原始输出，并把非有限浮点转成合法 JSON 字符串。"""
    if isinstance(value, dict):
        return {key: strip_raw_output(item) for key, item in value.items()
                if not key.endswith("_hex")}
    if isinstance(value, list):
        return [strip_raw_output(item) for item in value]
    if isinstance(value, float) and not math.isfinite(value):
        return repr(value)
    return value


def summary_path(results_path: Path) -> Path:
    """沿用运行目录的固定汇总文件名；自定义文件按 stem 派生。"""
    if results_path.name == RESULTS_NAME:
        return results_path.with_name(SUMMARY_NAME)
    return results_path.with_name(results_path.stem + ".summary.json")


def write_summary(path: Path, data: dict) -> None:
    """写入汇总；先写临时文件再替换，避免留下半截文件。"""
    text = json.dumps(strip_raw_output(data), ensure_ascii=False, indent=2,
                      allow_nan=False) + "\n"
    temporary = path.with_name(path.name + ".tmp")
    try:
        temporary.write_text(text, encoding="utf-8")
        os.replace(temporary, path)
    except OSError as error:
        try:
            temporary.unlink()
        except OSError:
            pass
        raise SummaryError(f"cannot write {path}: {error}") from error


def _number(value: object, digits: int = 4) -> str:
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if math.isfinite(float(value)):
            return f"{float(value):.{digits}f}"
        return repr(value)
    if value is None:
        return "-"
    return str(value)


def _seconds(value: object) -> str:
    return f"{_number(value)}s"


def _percent(value: object) -> str:
    if isinstance(value, (int, float)) and not isinstance(value, bool) \
            and math.isfinite(float(value)):
        return f"{float(value):.1%}"
    return _number(value)


def _language_line(name: str, entry: object) -> str | None:
    if not isinstance(entry, dict):
        return None
    memory = entry.get("median_peak_working_set_bytes")
    if memory is None:
        memory_text = "-"
    elif isinstance(memory, (int, float)) and not isinstance(memory, bool) \
            and math.isfinite(float(memory)):
        memory_text = f"{float(memory) / (1024 * 1024):.1f}MiB"
    else:
        memory_text = str(memory)
    return (f"    {name}: median={_seconds(entry.get('median_seconds'))}"
            f" var={_percent(entry.get('variation'))}"
            f" min={_seconds(entry.get('min_seconds'))}"
            f" max={_seconds(entry.get('max_seconds'))}"
            f" cpu={_seconds(entry.get('median_cpu_seconds'))}"
            f" mem={memory_text}"
            f" throughput={_number(entry.get('throughput'), 1)}")


def _print_case(case: dict) -> None:
    print(f"[{case['name']}] {case['status']}")
    for reason in case.get("reasons", []):
        print(f"  reason: {reason}")
    correctness = case.get("correctness")
    if isinstance(correctness, dict):
        for key in ("inputs", "boundary", "invalid"):
            items = correctness.get(key, [])
            if not isinstance(items, list) or not items:
                continue
            passed = sum(1 for item in items if isinstance(item, dict) and item.get("ok"))
            print(f"  correctness {key}: {passed}/{len(items)} ok")
        if correctness.get("invalid_skipped"):
            print("  correctness invalid: skipped")
    startup = case.get("startup_baseline")
    if isinstance(startup, dict):
        for language in ("myb", "python"):
            entry = startup.get(language)
            if isinstance(entry, dict):
                print(f"  startup {language}: median={_seconds(entry.get('median_seconds'))}")
    else:
        print("  startup: not measured")
    for measurement in case.get("measurements", []):
        print(f"  {measurement['label']}: {measurement['status']}")
        for reason in measurement.get("reasons", []):
            print(f"    reason: {reason}")
        languages = measurement.get("languages", {})
        if not isinstance(languages, dict):
            languages = {}
        for language in ("myb", "python"):
            line = _language_line(language, languages.get(language))
            if line:
                print(line)
        ratio = measurement.get("ratio")
        if isinstance(ratio, dict):
            print(f"    ratio: wall={_number(ratio.get('wall'))}"
                  f" startup_adjusted={_number(ratio.get('startup_adjusted'))}")


def print_report(results_path: Path, data: dict) -> None:
    """打印人类可读摘要；用例和测量项按结果文件中的实际顺序输出。"""
    settings = data.get("settings", {})
    environment = data.get("environment", {})
    if not isinstance(environment, dict):
        environment = {}
    myb = environment.get("myb", {})
    if not isinstance(myb, dict):
        myb = {}
    print(f"results: {results_path}")
    print(f"status: {data['status']} rounds: {settings.get('rounds')}"
          f" cases: {len(data['cases'])}")
    print(f"commit: {environment.get('commit', '-')}")
    print(f"myb: {myb.get('path', '-')}")
    controls = data.get("execution_controls")
    if isinstance(controls, dict) and controls.get("selected_cpu") is not None:
        print(f"selected_cpu: {controls.get('selected_cpu')}")
    for case in data["cases"]:
        _print_case(case)


def summarize(results_path: Path, output: Path | None, write: bool) -> Path:
    """读取、打印并按需写出一个结果的汇总。"""
    data = load_results(results_path)
    print_report(results_path, data)
    destination = output if output is not None else summary_path(results_path)
    if write:
        write_summary(destination, data)
        print(f"summary: {destination}")
    return destination


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path,
                        help="运行目录或 results.json；可重复")
    parser.add_argument("--output", type=Path, help="只允许一个输入的汇总输出路径")
    parser.add_argument("--no-write", action="store_true", help="只打印，不写汇总文件")
    args = parser.parse_args(argv)
    if args.output is not None and len(args.paths) != 1:
        parser.error("--output requires exactly one input")
    failed = False
    for index, path in enumerate(args.paths):
        if index:
            print()
        try:
            results_path = locate_results(path)
            summarize(results_path, args.output, not args.no_write)
        except SummaryError as error:
            print(f"error: {error}", file=sys.stderr)
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
