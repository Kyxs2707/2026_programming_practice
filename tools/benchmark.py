"""MYB 与 Python 的多用例性能对比驱动。

从 benchmarks/cases/ 发现用例，先验证两种语言输出一致，再在 Windows 受控测量
条件下交替运行、统计耗时与内存，结果写入 results.json。用例格式见
docs/guides/性能测试指南.md。
"""

import argparse
import contextlib
import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
CASES_DIR = ROOT / "benchmarks/cases"
MIN_MEDIAN_SECONDS = 0.1
MAX_VARIATION = 0.2
DEFAULT_ROUNDS = 10
DEFAULT_TIMEOUT = 120.0
MAX_TIMEOUT = 3600.0
MODULES = {
    "dispatch_arithmetic",
    "objects_arrays",
    "calls_frames",
    "strings_text",
    "builtins_io",
    "startup_frontend",
}


class BenchmarkConfigError(ValueError):
    """用例、参数或输出目录不满足契约。"""


class BenchmarkRunError(RuntimeError):
    """被测进程失败、超时或输出不符。"""


class BenchmarkMeasureError(RuntimeError):
    """测量所需的进程信息不可用。"""


@dataclass(frozen=True)
class InputSpec:
    """一条输入及其期望输出；work 为可选的工作量，用于计算吞吐量。"""

    label: str
    stdin: bytes
    expect_stdout: bytes
    work: int | None = None


@dataclass(frozen=True)
class InvalidInput:
    """一条只要求两种语言都非零退出的输入。"""

    stdin: bytes


@dataclass(frozen=True)
class Case:
    """一个完整用例。"""

    name: str
    module: str
    description: str
    directory: Path
    myb_script: Path
    python_script: Path
    timeout: float | None
    startup: InputSpec
    inputs: tuple[InputSpec, ...]
    boundary: tuple[InputSpec, ...]
    invalid: tuple[InvalidInput, ...]


@dataclass
class Execution:
    """一次进程执行的原始结果。"""

    seconds: float
    exit: int | None
    stdout: bytes
    stderr: bytes
    cpu_user: float | None = None
    cpu_kernel: float | None = None
    peak_working_set: int | None = None
    error: str | None = None


@dataclass(frozen=True)
class Settings:
    """本次运行的全局测量设置。"""

    rounds: int = DEFAULT_ROUNDS
    timeout: float = DEFAULT_TIMEOUT


def _require(condition, message):
    if not condition:
        raise BenchmarkConfigError(message)


def _strict_fields(value, allowed, required, where):
    _require(isinstance(value, dict), f"{where} must be an object")
    unknown = set(value) - set(allowed)
    _require(not unknown, f"{where} has unknown fields: {sorted(unknown)}")
    missing = set(required) - set(value)
    _require(not missing, f"{where} is missing fields: {sorted(missing)}")


def _nonempty_text(value, where):
    _require(isinstance(value, str) and bool(value) and "\0" not in value,
             f"{where} must be a nonempty string without NUL")
    return value


def _relative_file(base, value, where):
    text = _nonempty_text(value, where)
    posix = Path(text.replace("\\", "/"))
    _require(not Path(text).is_absolute() and not posix.drive and ".." not in posix.parts,
             f"{where} must be a path inside the case directory")
    target = (base / text).resolve()
    _require(target.is_file(), f"{where} does not exist: {target}")
    return target


def _read_bytes(base, value, where):
    target = _relative_file(base, value, where)
    return target.read_bytes()


def _stdin_of(value, base, where):
    fields = {"stdin", "stdin_file"} & set(value)
    _require(len(fields) == 1, f"{where} needs exactly one of stdin or stdin_file")
    if "stdin" in value:
        _require(isinstance(value["stdin"], str) and "\0" not in value["stdin"],
                 f"{where}.stdin must be a string without NUL")
        return value["stdin"].encode("utf-8")
    return _read_bytes(base, value["stdin_file"], f"{where}.stdin_file")


def _expected_of(value, base, where):
    fields = {"expect_stdout", "expect_stdout_file"} & set(value)
    _require(len(fields) == 1,
             f"{where} needs exactly one of expect_stdout or expect_stdout_file")
    if "expect_stdout" in value:
        _require(isinstance(value["expect_stdout"], str)
                 and "\0" not in value["expect_stdout"],
                 f"{where}.expect_stdout must be a string without NUL")
        return value["expect_stdout"].encode("utf-8")
    return _read_bytes(base, value["expect_stdout_file"], f"{where}.expect_stdout_file")


def _positive_int(value, where):
    _require(type(value) is int and value > 0, f"{where} must be a positive integer")
    return value


def _valid_timeout(value, where):
    _require(type(value) in (int, float) and math.isfinite(value)
             and 0 < value <= MAX_TIMEOUT, f"{where} must be a finite positive timeout")
    return float(value)


def load_case(directory):
    """读取并严格校验一个用例目录。"""
    _require(directory.is_dir(), f"case directory does not exist: {directory}")
    manifest = directory / "case.json"
    _require(manifest.is_file(), f"case manifest does not exist: {manifest}")
    try:
        root = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise BenchmarkConfigError(f"cannot read {manifest}: {error}") from error
    _require(isinstance(root, dict), f"{manifest} root must be an object")
    allowed = {"schema_version", "name", "module", "description", "myb_script",
               "python_script", "timeout_seconds", "startup", "inputs",
               "boundary_inputs", "invalid_inputs"}
    required = {"schema_version", "name", "module", "description", "myb_script",
                "python_script", "startup", "inputs"}
    _strict_fields(root, allowed, required, f"{manifest}")
    _require(root["schema_version"] == 1, f"{manifest}: schema_version must be 1")
    name = _nonempty_text(root["name"], f"{manifest}.name")
    _require(name == directory.name, f"{manifest}.name must match directory name")
    module = _nonempty_text(root["module"], f"{manifest}.module")
    _require(module in MODULES, f"{manifest}.module is not a known module: {module}")
    description = _nonempty_text(root["description"], f"{manifest}.description")
    timeout = _valid_timeout(root["timeout_seconds"], f"{manifest}.timeout_seconds") \
        if "timeout_seconds" in root else None
    myb_script = _relative_file(directory, root["myb_script"], f"{manifest}.myb_script")
    python_script = _relative_file(directory, root["python_script"], f"{manifest}.python_script")
    startup = _load_input(root["startup"], directory, f"{manifest}.startup",
                          label=None, allow_work=False)
    _require(not isinstance(root["inputs"], (str, bytes)) and isinstance(root["inputs"], list),
             f"{manifest}.inputs must be a list")
    _require(root["inputs"], f"{manifest}.inputs must not be empty")
    inputs = []
    labels = set()
    for index, raw in enumerate(root["inputs"]):
        item = _load_input(raw, directory, f"{manifest}.inputs[{index}]",
                           label=f"inputs[{index}]", allow_work=True)
        _require(item.label not in labels, f"{manifest}: duplicate input label: {item.label}")
        labels.add(item.label)
        inputs.append(item)
    boundary = []
    for index, raw in enumerate(root.get("boundary_inputs", [])):
        item = _load_input(raw, directory, f"{manifest}.boundary_inputs[{index}]",
                           label=f"boundary[{index}]", allow_work=False)
        _require(item.label not in labels,
                 f"{manifest}: duplicate input label: {item.label}")
        labels.add(item.label)
        boundary.append(item)
    invalid = []
    for index, raw in enumerate(root.get("invalid_inputs", [])):
        where = f"{manifest}.invalid_inputs[{index}]"
        _strict_fields(raw, {"stdin", "stdin_file"}, set(), where)
        invalid.append(InvalidInput(stdin=_stdin_of(raw, directory, where)))
    return Case(name=name, module=module, description=description, directory=directory,
                myb_script=myb_script, python_script=python_script,
                timeout=timeout, startup=startup, inputs=tuple(inputs),
                boundary=tuple(boundary), invalid=tuple(invalid))


def _load_input(value, base, where, *, label, allow_work):
    allowed = {"stdin", "stdin_file", "expect_stdout", "expect_stdout_file"}
    if label is not None:
        allowed.add("label")
    if allow_work:
        allowed.add("work")
    _strict_fields(value, allowed, set(), where)
    item_label = ""
    if label is not None:
        item_label = _nonempty_text(value.get("label"), f"{where}.label")
    stdin = _stdin_of(value, base, where)
    expected = _expected_of(value, base, where)
    work = _positive_int(value["work"], f"{where}.work") if "work" in value else None
    return InputSpec(label=item_label, stdin=stdin, expect_stdout=expected, work=work)


def load_cases(cases_dir=CASES_DIR):
    """按目录名顺序读取全部用例。"""
    _require(cases_dir.is_dir(), f"cases directory does not exist: {cases_dir}")
    cases = []
    for directory in sorted(path for path in cases_dir.iterdir() if path.is_dir()):
        if not (directory / "case.json").is_file():
            raise BenchmarkConfigError(f"case directory has no case.json: {directory}")
        cases.append(load_case(directory))
    _require(cases, f"no cases found in {cases_dir}")
    return cases


def select_cases(cases, names):
    """按名称筛选用例；名称不存在时报错。"""
    if not names:
        return list(cases)
    by_name = {case.name: case for case in cases}
    missing = [name for name in names if name not in by_name]
    _require(not missing, f"unknown case names: {missing}")
    selected = []
    for name in names:
        if by_name[name] not in selected:
            selected.append(by_name[name])
    return selected


def read_build_config(myb):
    """读取可执行文件同级的 CMake 构建配置。"""
    cache = Path(myb).resolve().parent / "CMakeCache.txt"
    if not cache.is_file():
        return {"status": "unavailable", "cache": str(cache)}
    build_type = None
    try:
        for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("CMAKE_BUILD_TYPE:"):
                build_type = line.split("=", 1)[1].strip() if "=" in line else ""
                break
    except OSError as error:
        return {"status": "unavailable", "cache": str(cache), "error": str(error)}
    if build_type is None:
        return {"status": "unavailable", "cache": str(cache)}
    if build_type.lower() != "release":
        raise BenchmarkConfigError(
            f"myb must be a Release build: {myb} has CMAKE_BUILD_TYPE={build_type}")
    return {"status": "release", "cache": str(cache), "value": build_type}


def fresh_output(path):
    """要求输出目录不存在或为空，然后创建它。"""
    path = Path(path).resolve()
    if path.exists() and (not path.is_dir() or any(path.iterdir())):
        raise BenchmarkConfigError(f"output directory must be new or empty: {path}")
    path.mkdir(parents=True, exist_ok=True)
    return path


def _sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def _git_commit():
    try:
        result = subprocess.run(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True,
                                timeout=5, capture_output=True)
        if result.returncode == 0:
            return result.stdout.strip()
    except (OSError, subprocess.SubprocessError):
        pass
    return "unavailable"


class _MemoryStatus(ctypes.Structure):
    _fields_ = [
        ("dwLength", wintypes.DWORD),
        ("dwMemoryLoad", wintypes.DWORD),
        ("ullTotalPhys", ctypes.c_ulonglong),
        ("ullAvailPhys", ctypes.c_ulonglong),
        ("ullTotalPageFile", ctypes.c_ulonglong),
        ("ullAvailPageFile", ctypes.c_ulonglong),
        ("ullTotalVirtual", ctypes.c_ulonglong),
        ("ullAvailVirtual", ctypes.c_ulonglong),
        ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
    ]


def memory_total_bytes():
    """返回物理内存总量；不可用时返回 None。"""
    if sys.platform != "win32":
        return None
    try:
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        status = _MemoryStatus()
        status.dwLength = ctypes.sizeof(_MemoryStatus)
        if not kernel.GlobalMemoryStatusEx(ctypes.byref(status)):
            return None
        return int(status.ullTotalPhys)
    except (OSError, AttributeError):
        return None


class _Filetime(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wintypes.DWORD),
                ("dwHighDateTime", wintypes.DWORD)]


class _ProcessMemoryCounters(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("PageFaultCount", wintypes.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
    ]


class ProcessMetrics:
    """读取已退出但句柄仍打开的 Windows 子进程 CPU 时间与峰值工作集。"""

    def __init__(self):
        if sys.platform != "win32":
            raise BenchmarkMeasureError("process metrics need Windows")
        self.kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        self.psapi = ctypes.WinDLL("psapi", use_last_error=True)
        self.kernel.GetProcessTimes.argtypes = [
            wintypes.HANDLE, ctypes.POINTER(_Filetime), ctypes.POINTER(_Filetime),
            ctypes.POINTER(_Filetime), ctypes.POINTER(_Filetime)]
        self.kernel.GetProcessTimes.restype = wintypes.BOOL
        self.psapi.GetProcessMemoryInfo.argtypes = [
            wintypes.HANDLE, ctypes.POINTER(_ProcessMemoryCounters), wintypes.DWORD]
        self.psapi.GetProcessMemoryInfo.restype = wintypes.BOOL

    def read(self, handle):
        """返回 (用户 CPU, 内核 CPU, 峰值工作集)。"""
        try:
            handle = wintypes.HANDLE(int(handle))
        except (TypeError, ValueError) as error:
            raise BenchmarkMeasureError(f"invalid process handle: {error}") from error
        creation, exit_time, kernel_time, user_time = (_Filetime(), _Filetime(),
                                                       _Filetime(), _Filetime())
        if not self.kernel.GetProcessTimes(handle, ctypes.byref(creation),
                                           ctypes.byref(exit_time), ctypes.byref(kernel_time),
                                           ctypes.byref(user_time)):
            raise BenchmarkMeasureError(
                f"GetProcessTimes failed: {ctypes.get_last_error()}")
        counters = _ProcessMemoryCounters()
        counters.cb = ctypes.sizeof(_ProcessMemoryCounters)
        if not self.psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters),
                                               ctypes.sizeof(_ProcessMemoryCounters)):
            raise BenchmarkMeasureError(
                f"GetProcessMemoryInfo failed: {ctypes.get_last_error()}")
        return (_filetime_seconds(user_time), _filetime_seconds(kernel_time),
                int(counters.PeakWorkingSetSize))


def _filetime_seconds(value):
    ticks = (int(value.dwHighDateTime) << 32) | int(value.dwLowDateTime)
    return ticks / 10_000_000


_METRICS = None


def _metrics():
    global _METRICS
    if _METRICS is None:
        _METRICS = ProcessMetrics()
    return _METRICS


def execute_process(command, stdin_bytes, cwd, timeout, require_metrics):
    """运行一个子进程并采集时间、CPU 与峰值内存。"""
    started = time.perf_counter()
    try:
        with subprocess.Popen(command, cwd=str(cwd), stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
            try:
                stdout, stderr = process.communicate(input=stdin_bytes, timeout=timeout)
            except subprocess.TimeoutExpired:
                process.kill()
                process.communicate()
                return Execution(seconds=time.perf_counter() - started, exit=None,
                                 stdout=b"", stderr=b"", error="timeout")
            elapsed = time.perf_counter() - started
            execution = Execution(seconds=elapsed, exit=process.returncode,
                                  stdout=stdout, stderr=stderr)
            if require_metrics:
                try:
                    execution.cpu_user, execution.cpu_kernel, execution.peak_working_set = \
                        _metrics().read(process._handle)
                except BenchmarkMeasureError as error:
                    execution.error = str(error)
            return execution
    except OSError as error:
        return Execution(seconds=time.perf_counter() - started, exit=None,
                         stdout=b"", stderr=b"", error=f"process launch failed: {error}")


def _run(executor, command, stdin_bytes, cwd, timeout, require_metrics):
    return executor(command, stdin_bytes, cwd, timeout, require_metrics)


def _validate_success(execution, expected_stdout, where):
    if execution.error:
        raise BenchmarkRunError(f"{where}: {execution.error}")
    if execution.exit != 0:
        raise BenchmarkRunError(f"{where}: exit {execution.exit}")
    if execution.stderr:
        raise BenchmarkRunError(f"{where}: stderr is not empty")
    if execution.stdout != expected_stdout:
        raise BenchmarkRunError(f"{where}: stdout does not match expected output")


def _run_summary(execution, expected_stdout):
    return {
        "exit": execution.exit,
        "stdout_hex": execution.stdout.hex(),
        "expected_hex": expected_stdout.hex(),
        "stderr_hex": execution.stderr.hex(),
        "seconds": execution.seconds,
        "error": execution.error,
    }


def _row(execution, command):
    return {
        "command": [str(part) for part in command],
        "seconds": execution.seconds,
        "exit": execution.exit,
        "cpu_user_seconds": execution.cpu_user,
        "cpu_kernel_seconds": execution.cpu_kernel,
        "peak_working_set_bytes": execution.peak_working_set,
        "stdout_hex": execution.stdout.hex(),
        "stderr_hex": execution.stderr.hex(),
        "error": execution.error,
    }


def _command(case, language, executable, python):
    if language == "myb":
        return [str(executable), str(case.myb_script)]
    return [str(python), str(case.python_script)]


def _run_pair(executor, case, input_spec, executable, python, timeout, require_metrics):
    myb = _run(executor, [str(executable), str(case.myb_script)],
               input_spec.stdin, ROOT, timeout, require_metrics)
    py = _run(executor, [str(python), str(case.python_script)],
              input_spec.stdin, ROOT, timeout, require_metrics)
    return myb, py


def check_case(case, executable, python, settings, executor, skip_stress):
    """执行一个用例的全部正确性检查。"""
    correctness = {"startup": None, "inputs": [], "boundary": [], "invalid": [],
                   "invalid_skipped": skip_stress}
    errors = []

    def compare(item, where):
        expected = item.expect_stdout
        try:
            myb, py = _run_pair(executor, case, item, executable, python,
                                case.timeout or settings.timeout, False)
            _validate_success(myb, expected, f"{where} myb")
            _validate_success(py, expected, f"{where} python")
            return {"label": item.label, "ok": True,
                    "myb": _run_summary(myb, expected), "python": _run_summary(py, expected)}
        except BenchmarkRunError as error:
            errors.append(str(error))
            return {"label": item.label, "ok": False, "error": str(error)}

    correctness["startup"] = compare(case.startup, f"{case.name} startup")
    for item in case.inputs:
        correctness["inputs"].append(compare(item, f"{case.name} input {item.label}"))
    for item in case.boundary:
        correctness["boundary"].append(compare(item, f"{case.name} boundary {item.label}"))
    if not skip_stress:
        for index, item in enumerate(case.invalid):
            where = f"{case.name} invalid[{index}]"
            try:
                myb, py = _run_pair(executor, case, InputSpec(label=f"invalid[{index}]",
                                                              stdin=item.stdin,
                                                              expect_stdout=b""),
                                    executable, python, case.timeout or settings.timeout, False)
                ok = (myb.error is None and py.error is None
                      and myb.exit not in (None, 0) and py.exit not in (None, 0))
                if not ok:
                    errors.append(f"{where}: expected both languages to exit non-zero")
                correctness["invalid"].append({
                    "stdin_hex": item.stdin.hex(),
                    "ok": ok,
                    "myb": {"exit": myb.exit, "error": myb.error},
                    "python": {"exit": py.exit, "error": py.error},
                })
            except BenchmarkRunError as error:
                errors.append(f"{where}: {error}")
                correctness["invalid"].append({"stdin_hex": item.stdin.hex(), "ok": False,
                                              "error": str(error)})
    return correctness, errors


def measure_startup(case, executable, python, settings, executor):
    """用 startup 输入测量两种语言的启动对照中位数。"""
    runs = {"myb": [], "python": []}
    for index in range(settings.rounds):
        order = ("myb", "python") if index % 2 == 0 else ("python", "myb")
        for language in order:
            command = _command(case, language, executable, python)
            execution = _run(executor, command, case.startup.stdin,
                             ROOT, case.timeout or settings.timeout, True)
            _validate_success(execution, case.startup.expect_stdout,
                              f"{case.name} startup {language}")
            if execution.cpu_user is None or execution.peak_working_set is None:
                raise BenchmarkMeasureError(f"{case.name} startup {language}: missing metrics")
            runs[language].append(_row(execution, command))
    baseline = {}
    for language, rows in runs.items():
        values = [row["seconds"] for row in rows]
        baseline[language] = {"runs": rows, "median_seconds": statistics.median(values)}
    return baseline


def measure_input(case, item, executable, python, settings, startup, executor):
    """测量一个输入下两种语言的耗时、CPU 与峰值内存。"""
    result = {"label": item.label, "work": item.work, "languages": {},
              "warmup": {}, "ratio": {}, "status": "passed", "reasons": []}
    for language in ("myb", "python"):
        result["warmup"][language] = []

    def one(language):
        command = _command(case, language, executable, python)
        execution = _run(executor, command, item.stdin, ROOT,
                         case.timeout or settings.timeout, True)
        _validate_success(execution, item.expect_stdout, f"{case.name} {item.label} {language}")
        if execution.cpu_user is None or execution.peak_working_set is None:
            raise BenchmarkMeasureError(f"{case.name} {item.label} {language}: missing metrics")
        return command, execution

    for language in ("myb", "python"):
        command, execution = one(language)
        result["warmup"][language].append(_row(execution, command))
    rows = {"myb": [], "python": []}
    for index in range(settings.rounds):
        order = ("myb", "python") if index % 2 == 0 else ("python", "myb")
        for language in order:
            try:
                command, execution = one(language)
                rows[language].append(_row(execution, command))
            except BenchmarkRunError as error:
                result["status"] = "failed"
                result["reasons"].append(str(error))
                return result
    for language, language_rows in rows.items():
        values = [row["seconds"] for row in language_rows]
        median = statistics.median(values)
        low, high = min(values), max(values)
        variation = (high - low) / median if median > 0 else math.inf
        cpu = statistics.median(
            [row["cpu_user_seconds"] + row["cpu_kernel_seconds"] for row in language_rows])
        memory = statistics.median([row["peak_working_set_bytes"] for row in language_rows])
        result["languages"][language] = {
            "runs": language_rows,
            "median_seconds": median,
            "min_seconds": low,
            "max_seconds": high,
            "variation": variation,
            "median_cpu_seconds": cpu,
            "median_peak_working_set_bytes": memory,
            "throughput": (item.work / median) if item.work else None,
        }
        if median < MIN_MEDIAN_SECONDS:
            result["reasons"].append(f"{language} median {median:.3f}s is below 100 ms")
        if not math.isfinite(variation) or variation > MAX_VARIATION:
            result["reasons"].append(f"{language} variation {variation:.1%} exceeds 20%")
    if result["reasons"]:
        result["status"] = "inconclusive"
    myb_median = result["languages"]["myb"]["median_seconds"]
    python_median = result["languages"]["python"]["median_seconds"]
    result["ratio"]["wall"] = myb_median / python_median if python_median > 0 else math.inf
    myb_work = myb_median - startup["myb"]["median_seconds"]
    python_work = python_median - startup["python"]["median_seconds"]
    result["ratio"]["myb_minus_startup_seconds"] = myb_work
    result["ratio"]["python_minus_startup_seconds"] = python_work
    result["ratio"]["startup_adjusted"] = (myb_work / python_work
                                           if myb_work > 0 and python_work > 0 else None)
    return result


def run_case(case, executable, python, settings, executor, skip_stress):
    """正确性检查与测量一个用例，返回可直接写入 JSON 的结果。"""
    result = {"name": case.name, "module": case.module, "description": case.description,
              "scripts": {"myb": str(case.myb_script), "python": str(case.python_script)},
              "status": "failed", "reasons": [], "correctness": None,
              "startup_baseline": None, "measurements": []}
    try:
        correctness, errors = check_case(case, executable, python, settings,
                                         executor, skip_stress)
        result["correctness"] = correctness
        if errors:
            result["reasons"].extend(errors)
            return result
        baseline = measure_startup(case, executable, python, settings, executor)
        result["startup_baseline"] = baseline
        for item in case.inputs:
            measurement = measure_input(case, item, executable, python, settings,
                                       baseline, executor)
            result["measurements"].append(measurement)
            if measurement["status"] == "failed":
                result["reasons"].extend(measurement["reasons"])
            elif measurement["status"] == "inconclusive":
                result["reasons"].extend(
                    [f"{item.label}: {reason}" for reason in measurement["reasons"]])
        if any(item["status"] == "failed" for item in result["measurements"]):
            result["status"] = "failed"
        elif any(item["status"] == "inconclusive" for item in result["measurements"]):
            result["status"] = "inconclusive"
        else:
            result["status"] = "passed"
        return result
    except (BenchmarkRunError, BenchmarkMeasureError) as error:
        result["reasons"].append(str(error))
        return result


def overall_status(results):
    """汇总用例状态：failed 优先，其次 inconclusive。"""
    statuses = [item["status"] for item in results]
    if "failed" in statuses:
        return "failed"
    if "inconclusive" in statuses:
        return "inconclusive"
    return "passed"


def status_exit(status):
    return {"passed": 0, "failed": 1, "inconclusive": 2}[status]


def environment(executable, python, build_config):
    """记录运行环境与可执行文件身份。"""
    return {
        "platform": platform.platform(),
        "os_version": platform.version(),
        "cpu": os.environ.get("PROCESSOR_IDENTIFIER") or platform.processor(),
        "logical_cpus": os.cpu_count(),
        "memory_total_bytes": memory_total_bytes(),
        "python": {"path": str(Path(python).resolve()), "version": sys.version,
                   "version_info": list(sys.version_info[:3])},
        "myb": {"path": str(Path(executable).resolve()), "sha256": _sha256(executable),
                "build_config": build_config,
                "dlls": [{"path": str(path), "sha256": _sha256(path)}
                         for path in sorted(Path(executable).resolve().parent.glob("*.dll"))]},
        "driver": {"path": str(Path(__file__).resolve()), "sha256": _sha256(__file__)},
        "commit": _git_commit(),
        "clock": {"name": "perf_counter", "resolution": time.get_clock_info("perf_counter").resolution},
    }


def build_report(cases, results, settings, args, build_config, controls_details):
    """组装完整的 results.json。"""
    return {
        "schema_version": 1,
        "tool": "tools/benchmark.py",
        "started_at": args.started_at,
        "finished_at": datetime.now(timezone.utc).isoformat(),
        "status": overall_status(results),
        "settings": {
            "rounds": settings.rounds,
            "timeout_seconds": settings.timeout,
            "min_median_seconds": MIN_MEDIAN_SECONDS,
            "max_variation": MAX_VARIATION,
            "cases": [case.name for case in cases],
        },
        "environment": environment(Path(args.myb), Path(args.python), build_config),
        "execution_controls": controls_details,
        "cases": results,
    }


def _load_check_performance():
    path = ROOT / "tools/check_performance.py"
    spec = importlib.util.spec_from_file_location("myb_check_performance_shared", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _print_cases(cases):
    for case in cases:
        labels = ",".join(item.label for item in case.inputs)
        print(f"{case.name}\t{case.module}\t{case.description}\tinputs={labels}")


def _configure(args, cases_dir=CASES_DIR):
    cases = load_cases(cases_dir)
    selected = select_cases(cases, args.cases)
    executable = Path(args.myb).resolve() if args.myb else None
    python = Path(args.python).resolve()
    _require(python.is_file(), f"python interpreter does not exist: {python}")
    if executable is not None:
        _require(executable.is_file(), f"myb executable does not exist: {executable}")
    settings = Settings(rounds=args.rounds, timeout=args.timeout)
    return selected, executable, python, settings


def main(argv=None, executor=execute_process, check_performance=None, cases_dir=CASES_DIR):
    """命令行入口；executor、check_performance 与 cases_dir 供测试注入。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--myb", type=Path, help="Release myb.exe")
    parser.add_argument("--python", type=Path, default=Path(sys.executable),
                        help="对照 Python 解释器")
    parser.add_argument("--list", action="store_true", help="列出用例后退出")
    parser.add_argument("--case", action="append", dest="cases", default=[],
                        metavar="NAME", help="只运行指定用例，可重复")
    parser.add_argument("--all", action="store_true", help="运行全部用例（默认）")
    parser.add_argument("--rounds", type=int, default=DEFAULT_ROUNDS,
                        help="每个输入的测量轮数，最少 10")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT,
                        help="单进程超时秒数")
    parser.add_argument("--output", type=Path, help="结果目录，必须新或为空")
    parser.add_argument("--only-correctness", action="store_true",
                        help="只运行正确性检查")
    parser.add_argument("--skip-stress", action="store_true",
                        help="跳过非法输入检查")
    args = parser.parse_args(argv)
    args.started_at = datetime.now(timezone.utc).isoformat()
    try:
        cases, executable, python, settings = _configure(args, cases_dir)
        _require(not (args.all and args.cases), "--all and --case cannot be combined")
        if args.list:
            _print_cases(cases)
            return 0
        _require(settings.rounds >= 10, "--rounds must be at least 10")
        _require(executable is not None, "--myb is required")
        build_config = read_build_config(executable) if not args.only_correctness else \
            {"status": "not-checked", "reason": "correctness only"}
        if args.only_correctness:
            failures = 0
            for case in cases:
                correctness, errors = check_case(case, executable, python, settings,
                                                 executor, args.skip_stress)
                status = "passed" if not errors else "failed"
                print(f"{case.name}: {status}")
                for error in errors:
                    print(f"  {error}", file=sys.stderr)
                failures += len(errors)
            return 0 if failures == 0 else 1
        _require(args.output is not None, "--output is required when measuring")
        output = fresh_output(args.output)
        perf = check_performance or (_load_check_performance()
                                     if sys.platform == "win32" else None)
        if perf is None:
            _require(sys.platform == "win32", "measurement requires Windows")
            controls = contextlib.nullcontext()
            controls_details = {"status": "not-applied"}
        else:
            scope = perf.MeasurementScope()
            controls_details = scope.details
            controls = scope
        results = []
        try:
            with controls:
                for case in cases:
                    result = run_case(case, executable, python, settings,
                                      executor, args.skip_stress)
                    print(f"{case.name}: {result['status']}")
                    results.append(result)
        except Exception as error:  # 控制失败或意外异常时保留已完成记录
            names = {item["name"] for item in results}
            results = [dict(item) for item in results]
            for case in cases:
                if case.name in names:
                    continue
                results.append({"name": case.name, "module": case.module,
                                "description": case.description, "scripts": {},
                                "status": "failed", "reasons": [f"{type(error).__name__}: {error}"],
                                "correctness": None, "startup_baseline": None,
                                "measurements": []})
            controls_details = getattr(controls_details, "details", controls_details)
            if isinstance(controls_details, dict):
                controls_details["status"] = "failed"
                controls_details.setdefault("errors", []).append(str(error))
        report = build_report(cases, results, settings, args, build_config, controls_details)
        report["arguments"] = {
            "myb": str(executable), "python": str(python),
            "cases": [case.name for case in cases],
            "rounds": settings.rounds, "timeout_seconds": settings.timeout,
            "only_correctness": False, "skip_stress": args.skip_stress,
        }
        perf_module = perf or _load_check_performance_without_windows()
        if perf_module is not None:
            perf_module.write_report(output / "results.json", report)
        else:
            (output / "results.json").write_bytes(
                (json.dumps(report, ensure_ascii=False, indent=2) + "\n").encode("utf-8"))
        status = report["status"]
        print(f"{status}: {output / 'results.json'}")
        return status_exit(status)
    except BenchmarkConfigError as error:
        print(str(error), file=sys.stderr)
        return 2


def _load_check_performance_without_windows():
    try:
        return _load_check_performance()
    except Exception:
        return None


if __name__ == "__main__":
    raise SystemExit(main())
