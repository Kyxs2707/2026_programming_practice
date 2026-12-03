"""运行开启 MYB_OPCODE_STATS 的诊断构建，汇总一次执行的操作码计数。

统计构建只服务归因分析，不参与耗时测量。用法示例：

    python tools/opcode_stats.py --myb build/stats/myb.exe \
        --script benchmarks/cases/mergesort/mergesort.myb \
        --stdin benchmarks/cases/mergesort/data/case11.in \
        --expect benchmarks/cases/mergesort/data/case11.out
"""

import argparse
import json
from pathlib import Path
import subprocess
import sys


class StatsError(RuntimeError):
    """统计构建、执行结果或 stderr 内容不满足契约。"""


def require_stats_build(executable):
    """确认可执行文件同级的 CMake 缓存打开了统计选项。"""
    cache = Path(executable).resolve().parent / "CMakeCache.txt"
    if not cache.is_file():
        raise StatsError(f"missing CMake cache beside stats build: {cache}")
    try:
        text = cache.read_text(encoding="utf-8", errors="replace")
    except OSError as error:
        raise StatsError(f"cannot read {cache}: {error}") from error
    for line in text.splitlines():
        if line.startswith("MYB_OPCODE_STATS:BOOL="):
            value = line.split("=", 1)[1].strip().upper()
            if value != "ON":
                raise StatsError("myb was not built with -DMYB_OPCODE_STATS=ON")
            return
    raise StatsError("CMake cache has no MYB_OPCODE_STATS entry")


def parse_counts(stderr):
    """把 stderr 中的 ``opcode 名称 次数`` 行解析为字典。"""
    counts = {}
    for line in stderr.decode("utf-8", errors="replace").splitlines():
        fields = line.split()
        if len(fields) != 3 or fields[0] != "opcode":
            raise StatsError(f"unexpected stderr line: {line}")
        name = fields[1]
        try:
            count = int(fields[2])
        except ValueError as error:
            raise StatsError(f"invalid opcode count: {line}") from error
        if count < 0:
            raise StatsError(f"negative opcode count: {line}")
        if name in counts:
            raise StatsError(f"duplicate opcode entry: {line}")
        counts[name] = count
    if not counts:
        raise StatsError("no opcode counts on stderr")
    return counts


def collect(executable, script, stdin_path, expect_path=None, timeout=600.0):
    """运行一次统计构建，返回 opcode 计数与标准输出。"""
    executable = Path(executable).resolve()
    script = Path(script).resolve()
    stdin_bytes = Path(stdin_path).read_bytes()
    try:
        result = subprocess.run(
            [str(executable), str(script)], input=stdin_bytes,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
    except OSError as error:
        raise StatsError(f"cannot launch stats build: {error}") from error
    except subprocess.TimeoutExpired as error:
        raise StatsError(f"stats build timed out after {timeout} s") from error
    if result.returncode != 0:
        raise StatsError(f"stats build exited {result.returncode}")
    counts = parse_counts(result.stderr)
    if expect_path is not None:
        expected = Path(expect_path).read_bytes()
        if result.stdout != expected:
            raise StatsError("stdout does not match expected output")
    return counts, result.stdout


def format_table(counts):
    """按次数降序输出 Markdown 表格。"""
    total = sum(counts.values())
    entries = sorted(counts.items(), key=lambda item: (-item[1], item[0]))
    lines = ["| opcode | 次数 | 占比 |", "|---|---:|---:|"]
    for name, count in entries:
        lines.append(f"| {name} | {count:,} | {count / total:.2%} |")
    lines.append(f"| 合计 | {total:,} | 100.00% |")
    return "\n".join(lines)


def summary(counts):
    """返回可直接写入 JSON 的汇总。"""
    total = sum(counts.values())
    entries = sorted(counts.items(), key=lambda item: (-item[1], item[0]))
    return {
        "total": total,
        "opcodes": [{"name": name, "count": count, "share": count / total}
                    for name, count in entries],
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--myb", type=Path, required=True,
                        help="开启 MYB_OPCODE_STATS 的 myb.exe")
    parser.add_argument("--script", type=Path, required=True, help="入口脚本")
    parser.add_argument("--stdin", type=Path, required=True, help="stdin 数据文件")
    parser.add_argument("--expect", type=Path, help="期望 stdout 文件，提供时逐字节核对")
    parser.add_argument("--timeout", type=float, default=600.0, help="单次执行超时秒数")
    parser.add_argument("--json", type=Path, help="同时写出 JSON 汇总")
    args = parser.parse_args(argv)
    try:
        require_stats_build(args.myb)
        counts, _ = collect(args.myb, args.script, args.stdin, args.expect, args.timeout)
    except StatsError as error:
        print(str(error), file=sys.stderr)
        return 1
    print(format_table(counts))
    if args.json is not None:
        payload = summary(counts)
        payload.update({
            "script": str(args.script),
            "stdin": str(args.stdin),
        })
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(
            json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
