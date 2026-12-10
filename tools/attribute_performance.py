"""从 benchmark 的 results.json 输出归因分析所需的三张 Markdown 表。

读取驱动固定字段，输出模块对比、差分操作成本与规模指数。字段缺失时报错
退出 2，不静默跳过；工作量为零时每元素耗时写 ``n/a``。
"""

import argparse
import json
import math
from pathlib import Path
import sys

MIN_MEDIAN_SECONDS = 0.1
MAX_VARIATION = 0.2
DEFAULT_OPS_CASE = "merge_ops"
DEFAULT_SCALE_CASE = "mergesort"


class AnalysisError(ValueError):
    """results.json 缺少本工具需要的字段或结构。"""


def require(condition, message):
    if not condition:
        raise AnalysisError(message)


def load_report(path):
    """读取并做最低限度的结构检查。"""
    try:
        root = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise AnalysisError(f"cannot read {path}: {error}") from error
    require(isinstance(root, dict), "results.json root must be an object")
    require(isinstance(root.get("cases"), list) and root["cases"],
            "results.json has no cases")
    return root


def merge_reports(paths):
    """按顺序读取多份结果；同名用例以后给出的文件为准。"""
    merged = {"cases": []}
    positions = {}
    for path in paths:
        for case in load_report(path)["cases"]:
            require(isinstance(case, dict), f"{path}: case must be an object")
            name = case.get("name")
            require(isinstance(name, str) and bool(name), f"{path}: case has no name")
            if name in positions:
                merged["cases"][positions[name]] = case
            else:
                positions[name] = len(merged["cases"])
                merged["cases"].append(case)
    return merged


def find_case(root, name):
    for case in root["cases"]:
        if isinstance(case, dict) and case.get("name") == name:
            return case
    raise AnalysisError(f"results.json has no case: {name}")


def measurements(case_data):
    items = case_data.get("measurements")
    require(isinstance(items, list) and items,
            f"case {case_data.get('name')} has no measurements")
    for index, item in enumerate(items):
        require(isinstance(item, dict), f"measurement[{index}] must be an object")
        require(isinstance(item.get("label"), str) and bool(item["label"]),
                f"measurement[{index}] has no label")
    return items


def language(item, name):
    languages = item.get("languages")
    require(isinstance(languages, dict) and name in languages,
            f"{item.get('label')}: missing languages.{name}")
    row = languages[name]
    require(isinstance(row, dict), f"{item.get('label')}: languages.{name} must be an object")
    value = row.get("median_seconds")
    require(isinstance(value, (int, float)) and math.isfinite(value) and value > 0,
            f"{item.get('label')}: languages.{name}.median_seconds must be positive")
    variation = row.get("variation")
    require(isinstance(variation, (int, float)) and math.isfinite(variation),
            f"{item.get('label')}: languages.{name}.variation must be a number")
    return row


def startup_seconds(case_data, name):
    startup = case_data.get("startup_baseline")
    require(isinstance(startup, dict),
            f"case {case_data.get('name')}: missing startup_baseline")
    row = startup.get(name)
    require(isinstance(row, dict),
            f"case {case_data.get('name')}: missing startup_baseline.{name}")
    value = row.get("median_seconds")
    require(isinstance(value, (int, float)) and math.isfinite(value) and value > 0,
            f"case {case_data.get('name')}: startup_baseline.{name}.median_seconds invalid")
    return value


def work_of(item):
    work = item.get("work")
    if work is None:
        return None
    require(type(work) is int and work >= 0,
            f"{item.get('label')}: work must be a non-negative integer")
    return work


def ratio_of(item, field):
    ratio = item.get("ratio")
    require(isinstance(ratio, dict), f"{item.get('label')}: missing ratio")
    value = ratio.get(field)
    if field == "startup_adjusted" and value is None:
        return None
    require(isinstance(value, (int, float)) and math.isfinite(value) and value > 0,
            f"{item.get('label')}: ratio.{field} must be positive")
    return value


def row_status(item, myb, python):
    """按驱动阈值给出状态；测量本身已失败时保留 failed。"""
    given = item.get("status")
    if given == "failed":
        return "failed"
    for row in (myb, python):
        if row["median_seconds"] < MIN_MEDIAN_SECONDS:
            return "inconclusive"
        if row["variation"] > MAX_VARIATION:
            return "inconclusive"
    return "passed"


def per_element_ns(median, work):
    if not work:
        return "n/a"
    return f"{median / work * 1e9:,.1f}"


def format_module_table(root):
    lines = [
        "## 模块对比", "",
        "| 用例 | 输入 | 工作量 | MYB 中位数 | Python 中位数 | 比值 | 扣除启动后比值 "
        "| MYB 纳秒/元素 | Python 纳秒/元素 | 波动 MYB / Python | 状态 |",
        "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|",
    ]
    for case_data in root["cases"]:
        name = case_data.get("name")
        require(isinstance(name, str) and bool(name), "case has no name")
        for item in measurements(case_data):
            myb = language(item, "myb")
            python = language(item, "python")
            work = work_of(item)
            adjusted = ratio_of(item, "startup_adjusted")
            lines.append(
                f"| {name} | {item['label']} | "
                f"{format(work, ',') if work is not None else 'n/a'} | "
                f"{myb['median_seconds']:.4f} s | {python['median_seconds']:.4f} s | "
                f"{ratio_of(item, 'wall'):.4f} | "
                f"{f'{adjusted:.4f}' if adjusted is not None else 'n/a'} | "
                f"{per_element_ns(myb['median_seconds'], work)} | "
                f"{per_element_ns(python['median_seconds'], work)} | "
                f"{myb['variation']:.2%} / {python['variation']:.2%} | "
                f"{row_status(item, myb, python)} |")
    return "\n".join(lines)


def ops_costs(case_data):
    """返回 [(label, myb_ns, python_ns)]；只比较与 baseline 同工作量的模式。"""
    items = measurements(case_data)
    baseline = next((item for item in items if item["label"].startswith("baseline")), None)
    require(baseline is not None, f"{case_data.get('name')}: no baseline measurement")
    base_myb = language(baseline, "myb")["median_seconds"]
    base_python = language(baseline, "python")["median_seconds"]
    base_work = work_of(baseline)
    require(base_work is not None and base_work > 0,
            f"{baseline['label']}: baseline work must be positive")
    rows = []
    for item in items:
        if item is baseline:
            continue
        if work_of(item) != base_work:
            continue
        myb = language(item, "myb")["median_seconds"]
        python = language(item, "python")["median_seconds"]
        rows.append((item["label"],
                     (myb - base_myb) / base_work * 1e9,
                     (python - base_python) / base_work * 1e9))
    require(rows, f"{case_data.get('name')}: no comparable operators at baseline work")
    return rows


def format_ops_table(case_data):
    rows = ops_costs(case_data)
    lines = [
        "## 差分操作成本", "",
        "| 模式 | MYB 纳秒/次 | Python 纳秒/次 |",
        "|---|---:|---:|",
    ]
    for label, myb_ns, python_ns in rows:
        lines.append(f"| {label} | {myb_ns:,.1f} | {python_ns:,.1f} |")
    return "\n".join(lines)


def scale_rows(case_data):
    items = sorted(measurements(case_data), key=lambda item: work_of(item) or 0)
    start_myb = startup_seconds(case_data, "myb")
    start_python = startup_seconds(case_data, "python")
    rows = []
    previous = None
    for item in items:
        work = work_of(item)
        require(work is not None and work > 0,
                f"{item['label']}: work must be positive for scale analysis")
        myb = language(item, "myb")["median_seconds"] - start_myb
        python = language(item, "python")["median_seconds"] - start_python
        require(myb > 0 and python > 0,
                f"{item['label']}: time minus startup must be positive")
        if previous is not None:
            prev_work, prev_myb, prev_python = previous
            rows.append((prev_work, work,
                         math.log(myb / prev_myb) / math.log(work / prev_work),
                         math.log(python / prev_python) / math.log(work / prev_work)))
        previous = (work, myb, python)
    require(rows, f"{case_data.get('name')}: fewer than two measurements")
    return rows


def format_scale_table(case_data):
    lines = [
        "## 规模指数", "",
        "| 区间 | MYB α | Python α | 差值 |",
        "|---|---:|---:|---:|",
    ]
    for previous, current, myb_alpha, python_alpha in scale_rows(case_data):
        lines.append(
            f"| {previous:,}→{current:,} | {myb_alpha:.4f} | {python_alpha:.4f} | "
            f"{myb_alpha - python_alpha:+.4f} |")
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("results", type=Path, nargs="+",
                        help="一个或多个 results.json；同名用例以后给出的文件为准")
    parser.add_argument("--ops-case", default=DEFAULT_OPS_CASE, help="差分操作用例名")
    parser.add_argument("--scale-case", default=DEFAULT_SCALE_CASE, help="规模指数用例名")
    args = parser.parse_args(argv)
    try:
        root = merge_reports(args.results)
        blocks = [
            format_module_table(root),
            format_ops_table(find_case(root, args.ops_case)),
            format_scale_table(find_case(root, args.scale_case)),
        ]
    except AnalysisError as error:
        print(str(error), file=sys.stderr)
        return 2
    print("\n\n".join(blocks))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
