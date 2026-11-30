"""测量 MYB AST 高度相关结构的栈峰值与崩溃边界。

用法（仓库根目录，PowerShell）：

    python tools/measure_ast_height.py --interpreter build/ast-measure/myb.exe \
        --output build/ast-height-results/measure-8m --peaks 256,512,768,1024

脚本生成深度程序到输出目录，逐例运行解释器并采集：
- 退出码分类（成功/容量拒绝/栈溢出/其他/超时）；
- 设置 MYB_STACK_REPORT=1 时 stderr 中的栈峰值；
- 每类结构的最大不崩溃深度（先指数扩大，再二分收缩）。

结果写入 output/results.json，并在 stdout 打印 Markdown 表格。解释器必须来自
打开 MYB_STACK_PROBE 的构建，否则没有峰值输出。
"""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STACK_OVERFLOW_CODES = {3221225725, -1073741571}  # 0xC00000FD
PATTERN = re.compile(r"MYB_STACK_PEAK bytes=(\d+) reserve=(\d+) margin=(\d+)")


def generate(category: str, depth: int) -> str:
    """生成指定类别与深度的完整 MYB 程序。"""
    if category == "chain":
        terms = " + ".join(["1"] * (depth + 1))
        return f"print({terms});\n"
    if category == "groups":
        return f"let x = {'(' * depth}1{')' * depth};\nprint(x);\n"
    if category == "blocks":
        return "{" * depth + "}" * depth + "\n"
    if category == "unary":
        return f"let x = {'!' * depth}true;\nprint(x);\n"
    if category == "calls":
        return "fn f(n) { return n; }\nprint(" + "f(" * depth + "1" + ")" * depth + ");\n"
    if category == "else_if":
        head = "if (false) { }"
        branches = "".join([" else if (false) { }"] * (depth - 1))
        return head + branches + "\n"
    raise ValueError(f"unknown category: {category}")


def classify(code: int, stderr: bytes) -> str:
    """把进程退出码与诊断转换为可比较的类别。"""
    if code == 0:
        return "ok"
    if code in STACK_OVERFLOW_CODES:
        return "stack_overflow"
    text = stderr.decode("utf-8", "replace")
    if code == 3 and ("AST height exceeds" in text or "parser nesting exceeds" in text):
        return "capacity"
    if code == 1 and "resource error" in text:
        return "resource"
    return f"exit_{code}"


def run_case(interpreter: Path, path: Path, timeout: float) -> dict:
    env = dict(os.environ)
    env["MYB_STACK_REPORT"] = "1"
    try:
        proc = subprocess.run(
            [str(interpreter), str(path)],
            cwd=ROOT,
            input=b"",
            capture_output=True,
            timeout=timeout,
            env=env,
        )
    except subprocess.TimeoutExpired:
        return {"kind": "timeout", "code": None, "peak": None, "reserve": None}
    stderr = proc.stderr
    match = PATTERN.search(stderr.decode("utf-8", "replace"))
    return {
        "kind": classify(proc.returncode, stderr),
        "code": proc.returncode,
        "peak": int(match.group(1)) if match else None,
        "reserve": int(match.group(2)) if match else None,
        "stderr_tail": stderr.decode("utf-8", "replace").strip().splitlines()[-1:] or [],
    }


def find_boundary(interpreter: Path, programs: Path, category: str, max_depth: int,
                  timeout: float, log) -> dict:
    """指数扩大找到首个失败深度，再二分得到最大成功深度。"""
    cache = {}

    def probe(depth: int) -> dict:
        if depth not in cache:
            path = programs / category / f"{depth}.myb"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(generate(category, depth), encoding="utf-8")
            cache[depth] = run_case(interpreter, path, timeout)
            log(f"  {category} depth={depth} -> {cache[depth]['kind']}"
                f"{' peak=' + str(cache[depth]['peak']) if cache[depth]['peak'] else ''}")
        return cache[depth]

    low, high = 1, None
    step = 64
    while step <= max_depth:
        result = probe(step)
        if result["kind"] != "ok":
            high = step
            break
        low = step
        step *= 2
    if high is None:
        return {"category": category, "max_ok": low, "first_fail": None,
                "first_fail_kind": None, "note": "max-depth reached without failure"}

    while low + 1 < high:
        middle = (low + high) // 2
        if probe(middle)["kind"] == "ok":
            low = middle
        else:
            high = middle
    first_fail = probe(high)
    return {
        "category": category,
        "max_ok": low,
        "max_ok_peak": probe(low)["peak"],
        "first_fail": high,
        "first_fail_kind": first_fail["kind"],
        "first_fail_code": first_fail["code"],
        "first_fail_stderr": first_fail["stderr_tail"],
        "runs": len(cache),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--interpreter", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--categories", default="chain,groups,blocks,unary,calls,else_if")
    parser.add_argument("--max-depth", type=int, default=131072)
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("--peaks", default="", help="逗号分隔的深度列表，测量栈峰值")
    parser.add_argument("--skip-boundary", action="store_true")
    parser.add_argument("--skip-peaks", action="store_true")
    args = parser.parse_args()

    interpreter = args.interpreter.resolve()
    if not interpreter.is_file():
        print(f"解释器不存在：{interpreter}", file=sys.stderr)
        return 2
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    programs = output / "programs"
    categories = [item.strip() for item in args.categories.split(",") if item.strip()]
    peaks_depths = [int(item) for item in args.peaks.split(",") if item.strip()]

    def log(message: str) -> None:
        print(message, flush=True)

    log(f"解释器：{interpreter}")
    log(f"输出：{output}")
    results = {"interpreter": str(interpreter), "categories": {}, "peaks": {}}

    if not args.skip_peaks and peaks_depths:
        log("== 栈峰值 ==")
        for category in categories:
            columns = []
            for depth in peaks_depths:
                path = programs / category / f"{depth}.myb"
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(generate(category, depth), encoding="utf-8")
                case = run_case(interpreter, path, args.timeout)
                columns.append({"depth": depth, **case})
            results["peaks"][category] = columns
            log(f"  {category}: " + ", ".join(
                f"{c['depth']}={c['peak'] if c['peak'] is not None else c['kind']}"
                for c in columns))

    if not args.skip_boundary:
        log("== 崩溃边界 ==")
        for category in categories:
            boundary = find_boundary(interpreter, programs, category, args.max_depth,
                                     args.timeout, log)
            results["categories"][category] = boundary
            log(f"  {category}: max_ok={boundary['max_ok']} "
                f"first_fail={boundary['first_fail']} kind={boundary['first_fail_kind']}")

    (output / "results.json").write_text(
        json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
    log(f"结果：{output / 'results.json'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
