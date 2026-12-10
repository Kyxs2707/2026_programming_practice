"""以隐藏 Win32 控制台验证实际 MYB 控制台输入和输出。"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import time


class COORD(ctypes.Structure):
    _fields_ = [("X", w.SHORT), ("Y", w.SHORT)]


class KEY_EVENT(ctypes.Structure):
    _fields_ = [("down", w.BOOL), ("repeat", w.WORD), ("virtual_key", w.WORD),
                ("scan_code", w.WORD), ("character", w.WCHAR), ("control", w.DWORD)]


class INPUT_DATA(ctypes.Union):
    _fields_ = [("key", KEY_EVENT), ("padding", ctypes.c_byte * 16)]


class INPUT_RECORD(ctypes.Structure):
    _fields_ = [("kind", w.WORD), ("data", INPUT_DATA)]


class SMALL_RECT(ctypes.Structure):
    _fields_ = [("Left", w.SHORT), ("Top", w.SHORT), ("Right", w.SHORT), ("Bottom", w.SHORT)]


class CONSOLE_SCREEN_BUFFER_INFO(ctypes.Structure):
    _fields_ = [("size", COORD), ("cursor", COORD), ("attributes", w.WORD),
                ("window", SMALL_RECT), ("maximum_window", COORD)]


class CONSOLE_CURSOR_INFO(ctypes.Structure):
    _fields_ = [("size", w.DWORD), ("visible", w.BOOL)]


GENERIC_READ_WRITE = 0x80000000 | 0x40000000
OPEN_EXISTING = 3
CTRL_C_EVENT = 0


def win32():
    """声明句柄宽度和参数类型，保留 Windows 原始错误代码。"""
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    signatures = {
        "GetStdHandle": ([w.DWORD], w.HANDLE),
        "GetConsoleMode": ([w.HANDLE, ctypes.POINTER(w.DWORD)], w.BOOL),
        "SetConsoleMode": ([w.HANDLE, w.DWORD], w.BOOL),
        "SetConsoleCP": ([w.UINT], w.BOOL),
        "SetConsoleOutputCP": ([w.UINT], w.BOOL),
        "GetConsoleCP": ([], w.UINT),
        "GetConsoleOutputCP": ([], w.UINT),
        "SetConsoleScreenBufferSize": ([w.HANDLE, COORD], w.BOOL),
        "SetConsoleWindowInfo": ([w.HANDLE, w.BOOL, ctypes.POINTER(SMALL_RECT)], w.BOOL),
        "SetConsoleCursorPosition": ([w.HANDLE, COORD], w.BOOL),
        "FillConsoleOutputCharacterW": ([w.HANDLE, w.WCHAR, w.DWORD, COORD,
                                         ctypes.POINTER(w.DWORD)], w.BOOL),
        "FillConsoleOutputAttribute": ([w.HANDLE, w.WORD, w.DWORD, COORD,
                                        ctypes.POINTER(w.DWORD)], w.BOOL),
        "ReadConsoleOutputCharacterW": ([w.HANDLE, w.LPWSTR, w.DWORD, COORD,
                                         ctypes.POINTER(w.DWORD)], w.BOOL),
        "ReadConsoleOutputAttribute": ([w.HANDLE, ctypes.POINTER(w.WORD), w.DWORD, COORD,
                                        ctypes.POINTER(w.DWORD)], w.BOOL),
        "GetConsoleScreenBufferInfo": ([w.HANDLE,
                                        ctypes.POINTER(CONSOLE_SCREEN_BUFFER_INFO)], w.BOOL),
        "GetConsoleCursorInfo": ([w.HANDLE, ctypes.POINTER(CONSOLE_CURSOR_INFO)], w.BOOL),
        "CreateFileW": ([w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD,
                         w.HANDLE], w.HANDLE),
        "CloseHandle": ([w.HANDLE], w.BOOL),
        "GenerateConsoleCtrlEvent": ([w.DWORD, w.DWORD], w.BOOL),
        "SetConsoleCtrlHandler": ([w.LPVOID, w.BOOL], w.BOOL),
        "WriteConsoleInputW": ([w.HANDLE, ctypes.POINTER(INPUT_RECORD), w.DWORD,
                                ctypes.POINTER(w.DWORD)], w.BOOL),
        "WriteConsoleW": ([w.HANDLE, w.LPCWSTR, w.DWORD, ctypes.POINTER(w.DWORD),
                            w.LPVOID], w.BOOL),
        "FlushConsoleInputBuffer": ([w.HANDLE], w.BOOL),
    }
    for name, (arguments, result) in signatures.items():
        function = getattr(kernel, name)
        function.argtypes = arguments
        function.restype = result
    return kernel


def checked(result):
    if not result:
        raise ctypes.WinError(ctypes.get_last_error())
    return result


def units(text):
    raw = text.encode("utf-16-le", errors="surrogatepass")
    return [chr(int.from_bytes(raw[i:i + 2], "little")) for i in range(0, len(raw), 2)]


def inject(kernel, handle, text):
    """按 UTF-16 单元送入按键事件，控制台行模式负责 Enter 编辑。"""
    characters = units(text)
    for start in range(0, len(characters), 256):
        chunk = characters[start:start + 256]
        records = (INPUT_RECORD * (2 * len(chunk)))()
        for index, character in enumerate(chunk):
            virtual_key = 13 if character in "\r\n" else 0
            for offset, down in enumerate((True, False)):
                records[2 * index + offset].kind = 1
                records[2 * index + offset].data.key = KEY_EVENT(
                    down, 1, virtual_key, 0, character, 0)
        written = w.DWORD()
        checked(kernel.WriteConsoleInputW(handle, records, len(records), ctypes.byref(written)))
        if written.value != len(records):
            raise AssertionError("控制台未接收全部按键事件")


def inject_repeat(kernel, handle, character, repeat):
    """注入一个带重复计数的按下事件，模拟按住键产生的重复按键。"""
    records = (INPUT_RECORD * 2)()
    for index, down in enumerate((True, False)):
        records[index].kind = 1
        records[index].data.key = KEY_EVENT(
            down, repeat if down else 1, 0, 0, character, 0)
    written = w.DWORD()
    checked(kernel.WriteConsoleInputW(handle, records, len(records), ctypes.byref(written)))
    if written.value != len(records):
        raise AssertionError("控制台未接收全部重复按键事件")


def inject_key_event(kernel, handle, virtual_key_code, character):
    """注入一个按下事件，可携带无字符的虚拟键码（如输入法处理键）。"""
    record = (INPUT_RECORD * 1)()
    record[0].kind = 1
    record[0].data.key = KEY_EVENT(True, 1, virtual_key_code, 0, character, 0)
    written = w.DWORD()
    checked(kernel.WriteConsoleInputW(handle, record, 1, ctypes.byref(written)))
    if written.value != 1:
        raise AssertionError("控制台未接收按键事件")


def inject_key_down(kernel, handle, character, virtual_key_code=0):
    """只注入按下事件，保持按住状态直到显式注入抬起。"""
    record = (INPUT_RECORD * 1)()
    record[0].kind = 1
    record[0].data.key = KEY_EVENT(True, 1, virtual_key_code, 0, character, 0)
    written = w.DWORD()
    checked(kernel.WriteConsoleInputW(handle, record, 1, ctypes.byref(written)))
    if written.value != 1:
        raise AssertionError("控制台未接收按下事件")


def inject_key_up(kernel, handle, character, virtual_key_code=0):
    """注入抬起事件；虚拟键码须与对应按下事件一致。"""
    record = (INPUT_RECORD * 1)()
    record[0].kind = 1
    record[0].data.key = KEY_EVENT(False, 1, virtual_key_code, 0, character, 0)
    written = w.DWORD()
    checked(kernel.WriteConsoleInputW(handle, record, 1, ctypes.byref(written)))
    if written.value != 1:
        raise AssertionError("控制台未接收抬起事件")


def read_screen(kernel, handle, count):
    buffer = ctypes.create_unicode_buffer(count)
    copied = w.DWORD()
    checked(kernel.ReadConsoleOutputCharacterW(handle, buffer, count, COORD(0, 0),
                                             ctypes.byref(copied)))
    return "".join(buffer[:copied.value])


def read_characters(kernel, handle, row, column, count):
    """读取指定行、起始列的一段字符单元，保留宽字符占位。"""
    buffer = ctypes.create_unicode_buffer(count)
    copied = w.DWORD()
    checked(kernel.ReadConsoleOutputCharacterW(handle, buffer, count, COORD(column, row),
                                             ctypes.byref(copied)))
    return "".join(buffer[:copied.value])


def read_attributes(kernel, handle, row, column, count):
    """读取指定行、起始列的一段控制台属性，用于核对前景/背景色。"""
    buffer = (w.WORD * count)()
    copied = w.DWORD()
    checked(kernel.ReadConsoleOutputAttribute(handle, buffer, count, COORD(column, row),
                                             ctypes.byref(copied)))
    return list(buffer[:copied.value])


def write_console(kernel, handle, text):
    """按 UTF-16 单元写入控制台，不追加换行。"""
    character_units = units(text)
    written = w.DWORD()
    checked(kernel.WriteConsoleW(handle, text, len(character_units), ctypes.byref(written), None))
    if written.value != len(character_units):
        raise AssertionError("控制台未写完文本")


def clear_screen(kernel, handle, count=40000):
    cleared = w.DWORD()
    checked(kernel.FillConsoleOutputCharacterW(handle, " ", count, COORD(0, 0),
                                             ctypes.byref(cleared)))
    checked(kernel.SetConsoleCursorPosition(handle, COORD(0, 0)))


def open_active_console(kernel):
    """打开当前活动屏幕缓冲；页面切换后标准句柄仍指向旧缓冲。"""
    handle = kernel.CreateFileW("CONOUT$", GENERIC_READ_WRITE, 3, None, OPEN_EXISTING, 0, None)
    if not handle or handle == -1 or handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    return handle


def screen_info(kernel, handle):
    info = CONSOLE_SCREEN_BUFFER_INFO()
    checked(kernel.GetConsoleScreenBufferInfo(handle, ctypes.byref(info)))
    return info


def terminal_state(kernel, handles):
    """记录恢复检查需要的控制台模式、代码页、光标与窗口位置。"""
    info = screen_info(kernel, handles["stdout"])
    cursor = CONSOLE_CURSOR_INFO()
    checked(kernel.GetConsoleCursorInfo(handles["stdout"], ctypes.byref(cursor)))
    mode = w.DWORD()
    checked(kernel.GetConsoleMode(handles["stdin"], ctypes.byref(mode)))
    return {"input_mode": mode.value, "output_cp": kernel.GetConsoleOutputCP(),
            "input_cp": kernel.GetConsoleCP(), "cursor": (info.cursor.X, info.cursor.Y),
            "cursor_visible": bool(cursor.visible), "cursor_size": cursor.size,
            "window": (info.window.Left, info.window.Top)}


def prepare_terminal(kernel, handles):
    """清空原缓冲并写入恢复标记，返回可比较的终端状态。"""
    clear_screen(kernel, handles["stdout"])
    write_console(kernel, handles["stdout"], "RESTORE-MARKER")
    return terminal_state(kernel, handles)


def restore_differences(kernel, handles, before):
    """比较子进程退出后的终端状态，返回全部不一致项。"""
    after = terminal_state(kernel, handles)
    differences = [f"{name}: {before[name]!r} != {after[name]!r}"
                   for name in before if before[name] != after[name]]
    marker = read_characters(kernel, handles["stdout"], 0, 0, len("RESTORE-MARKER"))
    if marker != "RESTORE-MARKER":
        differences.append(f"原屏幕内容未恢复: {marker!r}")
    return after, differences


def wait_for_file(path, timeout=10.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if path.exists():
            return
        time.sleep(0.02)
    raise AssertionError(f"等待文件超时: {path.name}")


def wait_for_text(path, expected, timeout=10.0):
    """等待脚本写入指定文本；文件可能被覆盖，内容不匹配时继续轮询。"""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if path.exists():
            try:
                if path.read_text(encoding="utf-8") == expected:
                    return
            except (OSError, UnicodeError):
                pass
        time.sleep(0.02)
    raise AssertionError(f"等待文件内容超时: {path.name} -> {expected!r}")


def start_myb(interpreter, script, directory):
    return subprocess.Popen([str(interpreter), str(script)], cwd=directory)


def finish_myb(process, timeout=15):
    try:
        return process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise


def send_interrupt(kernel, process):
    """向共享控制台广播 Ctrl+C；验收进程先忽略该事件，只终止子进程。"""
    if not kernel.SetConsoleCtrlHandler(None, True):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        if not kernel.GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0):
            raise ctypes.WinError(ctypes.get_last_error())
        return finish_myb(process, timeout=20)
    finally:
        kernel.SetConsoleCtrlHandler(None, False)


def run_myb(interpreter, script, directory, timeout=15):
    """子进程直接继承控制台；所有标准句柄均保持控制台类型。"""
    with subprocess.Popen([str(interpreter), str(script)], cwd=directory) as process:
        try:
            return process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise


def worker(arguments):
    kernel = win32()
    directory = arguments.output.resolve()
    report = {"platform": platform.platform(), "python": sys.version,
              "interpreter": str(arguments.interpreter),
              "creation": "CREATE_NEW_CONSOLE, SW_HIDE",
              "code_page": arguments.code_page, "cases": []}
    try:
        handles = {name: kernel.GetStdHandle(number) for name, number in
                   (("stdin", -10), ("stdout", -11), ("stderr", -12))}
        modes = {}
        for name, handle in handles.items():
            mode = w.DWORD()
            checked(kernel.GetConsoleMode(handle, ctypes.byref(mode)))
            modes[name] = mode.value
        report["console_modes_before"] = modes
        checked(kernel.SetConsoleCP(arguments.code_page))
        checked(kernel.SetConsoleOutputCP(arguments.code_page))
        # 保留行编辑和控制字符处理，关闭回显以便独立检查程序输出。
        checked(kernel.SetConsoleMode(handles["stdout"], 0x0001 | 0x0002))
        report["console_modes_used"] = {"stdin": 3, "stdout": 3}
        report["console_code_pages"] = [kernel.GetConsoleCP(), kernel.GetConsoleOutputCP()]
        # 固定 120×30 可见窗口：30 fps 验收与 D88/D87 检查使用同一尺寸。
        checked(kernel.SetConsoleScreenBufferSize(handles["stdout"], COORD(200, 200)))
        checked(kernel.SetConsoleWindowInfo(handles["stdout"], True,
                                           ctypes.byref(SMALL_RECT(0, 0, 119, 29))))
        checked(kernel.SetConsoleScreenBufferSize(handles["stdout"], COORD(120, 30)))
        report["visible_window"] = "120x30"
        input_cases = [
            ("unicode_empty_control_z", 3, "first\r中文😀\r\rA\x1aB\r\x1a\r", "first|中文😀||A\x1aB"),
            ("surrogate_boundary", 3, "a" * 4095 + "😀\r\x1a\r", "a" * 4095 + "😀"),
            ("control_z_eof", 3, "\x1a\r", ""),
        ]
        scripts = Path(__file__).resolve().parents[1] / "tests" / "console"
        for name, mode, text, expected in input_cases:
            checked(kernel.SetConsoleMode(handles["stdin"], mode))
            checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
            output_file = directory / "lines.txt"
            output_file.unlink(missing_ok=True)
            inject(kernel, handles["stdin"], text)
            exit_code = run_myb(arguments.interpreter, scripts / "read_lines.myb", directory)
            actual = output_file.read_bytes() if output_file.exists() else None
            if exit_code != 0 or actual != expected.encode("utf-8"):
                raise AssertionError(f"{name}: exit={exit_code}, actual={actual!r}")
            (directory / f"{name}.utf8.bin").write_bytes(actual)
            report["cases"].append({"name": name, "result": "PASS",
                                    "input_mode": mode, "utf8_bytes": len(actual),
                                    "input_utf16_units": len(units(text))})
        # 读屏 API 对非 BMP 字符可能只返回替代字符。使用同一宿主的一次
        # 原生宽字符写入作参考，独立比较 MYB 的多次分块写入效果。
        output = "a" * 4095 + "😀" + "中文😀" * 1200 + " END"
        (directory / "output.txt").write_bytes(output.encode("utf-8"))

        clear_screen(kernel, handles["stdout"])
        reference_text = output + "\n"
        written = w.DWORD()
        checked(kernel.WriteConsoleW(handles["stdout"], reference_text, len(units(reference_text)),
                                     ctypes.byref(written), None))
        if written.value != len(units(reference_text)):
            raise AssertionError("原生参考输出未写完")
        reference = read_screen(kernel, handles["stdout"], 20000)
        (directory / "reference-utf16.bin").write_bytes(reference.encode("utf-16-le", "surrogatepass"))
        clear_screen(kernel, handles["stdout"])
        exit_code = run_myb(arguments.interpreter, scripts / "write_unicode.myb", directory)
        screen = read_screen(kernel, handles["stdout"], 20000)
        (directory / "screen-utf16.bin").write_bytes(screen.encode("utf-16-le", "surrogatepass"))
        if exit_code != 0 or screen != reference:
            at = next((i for i, (a, b) in enumerate(zip(screen, reference)) if a != b), None)
            raise AssertionError(f"write_unicode: exit={exit_code}, first_difference={at}, "
                                 f"actual={screen[max(0, (at or 0)-4):(at or 0)+12]!r}")
        report["cases"].append({"name": "write_unicode_boundary", "result": "PASS",
                                "utf16_units": len(units(output)), "screen_width": 200,
                                "reference": "single native WriteConsoleW",
                                "screen_replacement_characters": screen.count("\ufffd")})

        # D87 控制台交互：单键、固定页面、颜色、宽字符与三种退出恢复。
        paths = {"ready": directory / "ready.txt", "keys": directory / "keys.txt"}

        def reset_outputs():
            for path in paths.values():
                path.unlink(missing_ok=True)

        def read_bytes(path):
            return path.read_bytes() if path.exists() else None

        def require_same_modes(before_state, label):
            after_state = terminal_state(kernel, handles)
            changes = [f"{name}: {before_state[name]!r} != {after_state[name]!r}"
                       for name in ("input_mode", "output_cp", "input_cp")
                       if before_state[name] != after_state[name]]
            if changes:
                raise AssertionError(label + ": " + "; ".join(changes))

        def require_page_restored(before_state, label):
            _, differences = restore_differences(kernel, handles, before_state)
            if differences:
                raise AssertionError(label + ": " + "; ".join(differences))

        def require_error_restored(before_state, label):
            # 错误路径先恢复页面再写诊断，光标会停在诊断末尾而不是进入页面前的位置。
            after_state = terminal_state(kernel, handles)
            changes = [f"{name}: {before_state[name]!r} != {after_state[name]!r}"
                       for name in ("input_mode", "output_cp", "input_cp", "cursor_visible",
                                    "cursor_size", "window")
                       if before_state[name] != after_state[name]]
            if changes:
                raise AssertionError(label + ": " + "; ".join(changes))
            row = read_characters(kernel, handles["stdout"], 0, 0, 160)
            if not row.startswith("RESTORE-MARKER"):
                raise AssertionError(f"{label}: 原屏幕内容未恢复: {row!r}")
            if "runtime error [Assertion]" not in row:
                raise AssertionError(f"{label}: 诊断未出现在恢复后的屏幕: {row!r}")

        def require_page_text(expected, row, column, label):
            active = open_active_console(kernel)
            try:
                # 宽字符需要一次读取两个单元才能返回字符本身。
                actual_character = read_characters(kernel, active, row, column, 2)[:1]
            finally:
                kernel.CloseHandle(active)
            if actual_character != expected:
                raise AssertionError(f"{label}: ({row},{column}) {actual_character!r} != {expected!r}")

        checked(kernel.SetConsoleMode(handles["stdin"], 3))

        # 单个按键不需要回车。
        reset_outputs()
        checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
        before = terminal_state(kernel, handles)
        inject(kernel, handles["stdin"], "w")
        exit_code = run_myb(arguments.interpreter, scripts / "read_one_key.myb", directory)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"w":
            raise AssertionError(f"single_key: exit={exit_code}, keys={actual!r}")
        require_same_modes(before, "single_key")
        report["cases"].append({"name": "single_key_no_enter", "result": "PASS",
                                "keys": actual.decode("utf-8"), "restore": "PASS"})

        # 按住键产生的重复事件按次返回。
        reset_outputs()
        checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
        before = terminal_state(kernel, handles)
        inject_repeat(kernel, handles["stdin"], "w", 4)
        exit_code = run_myb(arguments.interpreter, scripts / "read_keys.myb", directory)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"w|w|w|w":
            raise AssertionError(f"repeated_key: exit={exit_code}, keys={actual!r}")
        require_same_modes(before, "repeated_key")
        report["cases"].append({"name": "repeated_key", "result": "PASS",
                                "keys": actual.decode("utf-8"), "repeat": 4,
                                "restore": "PASS"})

        # WASD 序列按顺序返回；每个字符前注入输入法处理键，确认无字符事件被跳过。
        reset_outputs()
        checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
        before = terminal_state(kernel, handles)
        for character in "wasd":
            inject_key_event(kernel, handles["stdin"], 0xE5, "\x00")
            inject(kernel, handles["stdin"], character)
        exit_code = run_myb(arguments.interpreter, scripts / "read_keys.myb", directory)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"w|a|s|d":
            raise AssertionError(f"read_keys: exit={exit_code}, keys={actual!r}")
        require_same_modes(before, "read_keys")
        report["cases"].append({"name": "wasd_without_enter", "result": "PASS",
                                "keys": actual.decode("utf-8"),
                                "state_keys_ignored": True, "restore": "PASS"})

        # 行读取后立即改用单键读取，控制台缓冲中提前输入的按键不丢失。
        reset_outputs()
        checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
        before = terminal_state(kernel, handles)
        inject(kernel, handles["stdin"], "菜单\rwasd")
        exit_code = run_myb(arguments.interpreter, scripts / "read_line_then_keys.myb", directory)
        actual = read_bytes(paths["keys"])
        expected = "菜单|w|a|s|d".encode("utf-8")
        if exit_code != 0 or actual != expected:
            raise AssertionError(f"read_line_then_keys: exit={exit_code}, keys={actual!r}")
        require_same_modes(before, "read_line_then_keys")
        report["cases"].append({"name": "read_line_then_keys", "result": "PASS",
                                "keys": actual.decode("utf-8"), "restore": "PASS"})

        # 绘制位置、中文宽度、颜色与安全区。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "draw_grid.myb", directory)
        try:
            wait_for_file(paths["ready"])
            active = open_active_console(kernel)
            try:
                info = screen_info(kernel, active)
                width = info.window.Right - info.window.Left + 1
                height = info.window.Bottom - info.window.Top + 1
                reported = paths["ready"].read_text(encoding="utf-8")
                if reported != f"{width}x{height}":
                    raise AssertionError(f"screen_size: {reported!r} != {width}x{height}")
                expected_characters = {(0, 0): "首", (0, 2): "列", (0, 4): "台",
                                       (1, 1): "中", (1, 3): "文", (1, 5): "A",
                                       (2, 1): "A", (2, 2): "B",
                                       (3, 1): "中", (3, 3): "文", (3, 5): "A", (3, 6): "B",
                                       (4, 1): "色", (5, 1): "色"}
                # 宽字符的前导单元只有在同一读取跨越两个单元时才返回字符本身，
                # 因此每个位置固定读取两个单元并取第一个。
                for (row, column), expected in expected_characters.items():
                    actual_character = read_characters(kernel, active, row, column, 2)[:1]
                    if actual_character != expected:
                        raise AssertionError(
                            f"字符 ({row},{column}): {actual_character!r} != {expected!r}")
                expected_attributes = {(0, 0): 73, (1, 1): 28, (1, 3): 28, (1, 5): 28,
                                       (2, 1): 42, (2, 2): 42, (3, 1): 62, (3, 3): 62,
                                       (3, 5): 62, (3, 6): 62,
                                       (4, 1): 240, (5, 1): 127}
                for (row, column), expected in expected_attributes.items():
                    actual_attribute = read_attributes(kernel, active, row, column, 2)[0]
                    # 控制台会为双字节字符附加前导/尾随单元标志，颜色只看低 8 位。
                    if actual_attribute & 0xFF != expected:
                        raise AssertionError(
                            f"属性 ({row},{column}): {actual_attribute} != {expected}")
                if read_characters(kernel, active, height - 1, 0, width).strip():
                    raise AssertionError("最后一行不应被绘制")
                if read_characters(kernel, active, 0, width - 1, 1) != " ":
                    raise AssertionError("最后一列不应被绘制")
            finally:
                kernel.CloseHandle(active)
        except BaseException:
            process.kill()
            process.wait()
            raise
        inject(kernel, handles["stdin"], "x")
        exit_code = finish_myb(process)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"x":
            raise AssertionError(f"draw_grid: exit={exit_code}, keys={actual!r}")
        require_page_restored(before, "draw_grid")
        report["cases"].append({"name": "screen_draw_colors_width",
                                "result": "PASS", "window": f"{width}x{height}",
                                "restored": "PASS"})

        # 连续多帧绘制不滚屏，最后一行和最后一列保持空白。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "many_frames.myb", directory)
        try:
            wait_for_file(paths["ready"])
            active = open_active_console(kernel)
            try:
                info = screen_info(kernel, active)
                width = info.window.Right - info.window.Left + 1
                height = info.window.Bottom - info.window.Top + 1
                if info.window.Top != 0:
                    raise AssertionError(f"页面窗口顶部为 {info.window.Top}，应为 0")
                if read_characters(kernel, active, 0, 50, 3) != "TOP":
                    raise AssertionError("多帧绘制后首行标记丢失，页面发生滚屏")
                if read_characters(kernel, active, height - 1, 0, width).strip():
                    raise AssertionError("最后一行不应被绘制")
                for row in (0, 1, 2, height - 1):
                    if read_characters(kernel, active, row, width - 1, 1) != " ":
                        raise AssertionError(f"最后一列在第 {row} 行不应被绘制")
            finally:
                kernel.CloseHandle(active)
        except BaseException:
            process.kill()
            process.wait()
            raise
        inject(kernel, handles["stdin"], "x")
        exit_code = finish_myb(process)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"x":
            raise AssertionError(f"many_frames: exit={exit_code}, keys={actual!r}")
        require_page_restored(before, "many_frames")
        report["cases"].append({"name": "many_frames_no_scroll", "result": "PASS",
                                "frames": 10, "restored": "PASS"})

        # 双缓冲分阶段发布：B 帧绘制完成但未发布时，可见页面仍是 A 帧。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "staged_frames.myb", directory)
        try:
            wait_for_text(paths["ready"], "stage1")
            active = open_active_console(kernel)
            try:
                if read_characters(kernel, active, 0, 0, 7) != "FRAME-A":
                    raise AssertionError("首帧发布后应显示 FRAME-A")
            finally:
                kernel.CloseHandle(active)
            inject(kernel, handles["stdin"], "x")
            wait_for_text(paths["ready"], "stage2")
            active = open_active_console(kernel)
            try:
                if read_characters(kernel, active, 0, 0, 7) != "FRAME-A":
                    raise AssertionError("未发布的 FRAME-B 不应出现在可见页面")
            finally:
                kernel.CloseHandle(active)
            inject(kernel, handles["stdin"], "x")
            wait_for_text(paths["ready"], "stage3")
            active = open_active_console(kernel)
            try:
                if read_characters(kernel, active, 0, 0, 7) != "FRAME-B":
                    raise AssertionError("发布后应显示 FRAME-B")
            finally:
                kernel.CloseHandle(active)
            inject(kernel, handles["stdin"], "x")
            exit_code = finish_myb(process)
        except BaseException:
            process.kill()
            process.wait()
            raise
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"x|x|x":
            raise AssertionError(f"staged_frames: exit={exit_code}, keys={actual!r}")
        require_page_restored(before, "staged_frames")
        report["cases"].append({"name": "staged_publish_visibility", "result": "PASS",
                                "visible_before_publish": "FRAME-A",
                                "visible_after_publish": "FRAME-B", "restored": "PASS"})

        # 窗口放大后发布区域按可见页面与后台缓冲的较小值裁剪，不滚屏。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "resize_publish.myb", directory)
        try:
            wait_for_text(paths["ready"], "before")
            active = open_active_console(kernel)
            try:
                info = screen_info(kernel, active)
                width = info.window.Right - info.window.Left + 1
                height = info.window.Bottom - info.window.Top + 1
            finally:
                kernel.CloseHandle(active)
            grew_width, grew_height = width + 4, height + 2
            active = open_active_console(kernel)
            try:
                checked(kernel.SetConsoleScreenBufferSize(active, COORD(grew_width, grew_height)))
                window = SMALL_RECT(0, 0, grew_width - 1, grew_height - 1)
                checked(kernel.SetConsoleWindowInfo(active, True, ctypes.byref(window)))
            finally:
                kernel.CloseHandle(active)
            inject(kernel, handles["stdin"], "x")
            wait_for_text(paths["ready"], f"after:{grew_width}x{grew_height}")
            active = open_active_console(kernel)
            try:
                info = screen_info(kernel, active)
                if info.window.Top != 0:
                    raise AssertionError(f"缩放后窗口顶部为 {info.window.Top}，应为 0")
                if read_characters(kernel, active, 0, 0, 5) != "AFTER":
                    raise AssertionError("缩放后发布的新画面缺失")
                if read_characters(kernel, active, height - 2, 0, 7) != "OLDLAST":
                    raise AssertionError("旧缓冲最后可绘制行未发布")
                if read_characters(kernel, active, height, 0, grew_width).strip():
                    raise AssertionError("超出后台缓冲的行不应被绘制")
                if read_characters(kernel, active, 0, width, 1) != " ":
                    raise AssertionError("超出后台缓冲的列不应被绘制")
            finally:
                kernel.CloseHandle(active)
            inject(kernel, handles["stdin"], "x")
            exit_code = finish_myb(process)
        except BaseException:
            process.kill()
            process.wait()
            raise
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"x|x":
            raise AssertionError(f"resize_publish: exit={exit_code}, keys={actual!r}")
        require_page_restored(before, "resize_publish")
        report["cases"].append({"name": "resize_publish_clip", "result": "PASS",
                                "window": f"{width}x{height} -> {grew_width}x{grew_height}",
                                "published_clip": f"{width}x{height}", "restored": "PASS"})

        # 非阻塞按键状态：按住 d 时 key_down 为真，抬起后转为假。
        paths["keystate"] = directory / "keystate.txt"
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "realtime_key_state.myb", directory)
        inject_key_down(kernel, handles["stdin"], "d", 0x44)
        try:
            wait_for_text(paths["keystate"], "down", timeout=5.0)
            inject_key_up(kernel, handles["stdin"], "d", 0x44)
            wait_for_text(paths["keystate"], "up", timeout=5.0)
        except BaseException:
            process.kill()
            process.wait()
            raise
        inject(kernel, handles["stdin"], "q")
        exit_code = finish_myb(process)
        if exit_code != 0:
            raise AssertionError(f"realtime_key_state: exit={exit_code} != 0")
        require_page_restored(before, "realtime_key_state")
        report["cases"].append({"name": "realtime_key_down_state", "result": "PASS",
                                "held": "d", "released": "d", "restored": "PASS"})

        # 脏行发布：第二次只改一行，其余行的可见内容保持不变。
        paths["stage"] = directory / "stage.txt"
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "incremental_rows.myb", directory)
        try:
            wait_for_text(paths["stage"], "stage1", timeout=5.0)
            active = open_active_console(kernel)
            try:
                row0 = read_characters(kernel, active, 0, 0, 4)
                row2 = read_characters(kernel, active, 2, 0, 3)
                row4 = read_characters(kernel, active, 4, 0, 4)
            finally:
                kernel.CloseHandle(active)
            if row0 != "ROW0" or row2 != "OLD" or row4 != "KEEP":
                raise AssertionError(f"增量发布前: {row0!r} {row2!r} {row4!r}")
            inject(kernel, handles["stdin"], "x")
            wait_for_text(paths["stage"], "stage2", timeout=5.0)
            active = open_active_console(kernel)
            try:
                row0 = read_characters(kernel, active, 0, 0, 4)
                row2 = read_characters(kernel, active, 2, 0, 3)
                row4 = read_characters(kernel, active, 4, 0, 4)
            finally:
                kernel.CloseHandle(active)
            if row0 != "ROW0" or row2 != "NEW" or row4 != "KEEP":
                raise AssertionError(f"增量发布后: {row0!r} {row2!r} {row4!r}")
            inject(kernel, handles["stdin"], "q")
            exit_code = finish_myb(process)
        except BaseException:
            process.kill()
            process.wait()
            raise
        if exit_code != 0:
            raise AssertionError(f"incremental_rows: exit={exit_code} != 0")
        require_page_restored(before, "incremental_rows")
        report["cases"].append({"name": "incremental_row_publish", "result": "PASS",
                                "unchanged_rows": [0, 4], "updated_row": 2,
                                "restored": "PASS"})

        # 运行时错误退出后恢复页面、光标、模式与代码页。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "wait_error.myb", directory)
        try:
            wait_for_file(paths["ready"])
            require_page_text("错", 0, 0, "error_page")
        except BaseException:
            process.kill()
            process.wait()
            raise
        inject(kernel, handles["stdin"], "x")
        exit_code = finish_myb(process)
        if exit_code != 1:
            raise AssertionError(f"wait_error: exit={exit_code} != 1")
        require_error_restored(before, "wait_error")
        report["cases"].append({"name": "error_path_restore", "result": "PASS",
                                "exit": exit_code, "restored": "PASS",
                                "diagnostic_visible": "PASS"})

        # 控制台中断退出后恢复页面，并继续接受输入。
        reset_outputs()
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, scripts / "interrupt.myb", directory)
        try:
            wait_for_file(paths["ready"])
            require_page_text("中", 0, 0, "interrupt_page")
            exit_code = send_interrupt(kernel, process)
        except BaseException:
            process.kill()
            process.wait()
            raise
        if exit_code == 0:
            raise AssertionError("interrupt: 中断后进程正常退出")
        interrupt_exit = exit_code
        require_page_restored(before, "interrupt")
        reset_outputs()
        checked(kernel.FlushConsoleInputBuffer(handles["stdin"]))
        inject(kernel, handles["stdin"], "y")
        exit_code = run_myb(arguments.interpreter, scripts / "read_one_key.myb", directory)
        actual = read_bytes(paths["keys"])
        if exit_code != 0 or actual != b"y":
            raise AssertionError(f"interrupt 后输入失败: exit={exit_code}, keys={actual!r}")
        report["cases"].append({"name": "interrupt_restore", "result": "PASS",
                                "signal": "ctrlc", "exit": interrupt_exit,
                                "restored": "PASS", "input_after": "PASS"})

        # 验证样例：固定页面、WASD 无回车、颜色与退出恢复。
        demo = Path(__file__).resolve().parents[1] / "examples" / "console_demo.myb"

        def page_row_text(row, count=48):
            active = open_active_console(kernel)
            try:
                return read_characters(kernel, active, row, 0, count)
            finally:
                kernel.CloseHandle(active)

        def wait_until(condition, description, timeout=10.0):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                if condition():
                    return
                time.sleep(0.02)
            raise AssertionError(f"等待超时: {description}")

        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, demo, directory)

        def player_at(row, column):
            active = open_active_console(kernel)
            try:
                text = read_characters(kernel, active, row, column, 2)
                attribute = read_attributes(kernel, active, row, column, 2)[0] & 0xFF
            finally:
                kernel.CloseHandle(active)
            return text, attribute

        try:
            wait_until(lambda: "MYB" in page_row_text(0), "示例首帧")
            initial, initial_attribute = player_at(4, 4)
            if initial != "@@" or initial_attribute != 96:
                raise AssertionError(f"初始棋子: {initial!r} 属性 {initial_attribute}")
            inject(kernel, handles["stdin"], "w")
            wait_until(lambda: "最近按键 w" in page_row_text(1), "W 处理")
            up, up_attribute = player_at(3, 4)
            if up != "@@" or up_attribute != 96:
                raise AssertionError(f"上移后棋子: {up!r} 属性 {up_attribute}")
            inject(kernel, handles["stdin"], "a")
            wait_until(lambda: "最近按键 a" in page_row_text(1), "A 处理")
            left, left_attribute = player_at(3, 2)
            if left != "@@" or left_attribute != 96:
                raise AssertionError(f"左移后棋子: {left!r} 属性 {left_attribute}")
            inject(kernel, handles["stdin"], "sd")
            wait_until(lambda: "最近按键 d" in page_row_text(1), "S、D 处理")
            moved, moved_attribute = player_at(4, 4)
            if moved != "@@" or moved_attribute != 96:
                raise AssertionError(f"回到起点棋盘格: {moved!r} 属性 {moved_attribute}")
            inject(kernel, handles["stdin"], "q")
            exit_code = finish_myb(process)
        except BaseException:
            process.kill()
            process.wait()
            raise
        if exit_code != 0:
            raise AssertionError(f"console_demo: exit={exit_code} != 0")
        summary = read_characters(kernel, handles["stdout"], 0, 0, 64)
        if "RESTORE-MARKER示例结束" not in summary or "1,1" not in summary:
            raise AssertionError(f"示例结束行: {summary!r}")
        require_same_modes(before, "console_demo")
        report["cases"].append({"name": "console_demo_wasd", "result": "PASS",
                                "keys": "wasd then q without enter",
                                "board": "4x4", "player": "moved to 1,1",
                                "restored": "PASS"})

        # 30 fps 实时样例：120×30 连续 330 帧，按住 d 连续移动，松开后停止。
        realtime_demo = Path(__file__).resolve().parents[1] / "examples" / "console_realtime.myb"
        frames_file = directory / "console_realtime_frames.txt"
        summary_file = directory / "console_realtime_summary.txt"
        frames_file.unlink(missing_ok=True)
        summary_file.unlink(missing_ok=True)
        before = prepare_terminal(kernel, handles)
        process = start_myb(arguments.interpreter, realtime_demo, directory)

        def realtime_row_text(row, count=120):
            active = open_active_console(kernel)
            try:
                return read_characters(kernel, active, row, 0, count)
            finally:
                kernel.CloseHandle(active)

        def player_position():
            active = open_active_console(kernel)
            try:
                for row in range(5, 24):
                    text = read_characters(kernel, active, row, 0, 120)
                    position = text.find("@")
                    if position >= 0:
                        return row, position
            finally:
                kernel.CloseHandle(active)
            raise AssertionError("实时样例未找到角色")

        try:
            wait_until(lambda: "MYB" in realtime_row_text(0), "实时样例首帧", timeout=10.0)
            inject(kernel, handles["stdin"], "x")  # 任意键跳过逐字剧情
            time.sleep(0.6)
            start_row, start_column = player_position()
            inject_key_down(kernel, handles["stdin"], "d", 0x44)
            # 模拟真实键盘自动重复：按住 d 期间注入重复按下事件。
            for _ in range(5):
                time.sleep(0.1)
                inject_key_event(kernel, handles["stdin"], 0x44, "d")
            before_turn_row, before_turn_column = player_position()
            # 同一帧内先来一个重复 d，再按 a：换向应覆盖旧方向，而不是被队列丢弃。
            inject_key_event(kernel, handles["stdin"], 0x44, "d")
            inject_key_down(kernel, handles["stdin"], "a", 0x41)
            inject_key_up(kernel, handles["stdin"], "d", 0x44)
            time.sleep(0.5)
            turned_row, turned_column = player_position()
            inject_key_up(kernel, handles["stdin"], "a", 0x41)
            time.sleep(0.4)
            released_row, released_column = player_position()
            time.sleep(0.8)
            still_row, still_column = player_position()
            if before_turn_column <= start_column:
                raise AssertionError(
                    f"按住 d 未移动: start={start_column}, held={before_turn_column}")
            if turned_column >= before_turn_column:
                raise AssertionError(
                    f"换向延迟: before={before_turn_column}, turned={turned_column}")
            if still_column != released_column:
                raise AssertionError(
                    f"松开 a 后仍在移动: released={released_column}, later={still_column}")
            # 纵向范围：按住 s 应下移，松开后稳定；角色区域随窗口高度扩展。
            inject_key_down(kernel, handles["stdin"], "s", 0x53)
            time.sleep(0.9)
            down_row, down_column = player_position()
            inject_key_up(kernel, handles["stdin"], "s", 0x53)
            time.sleep(0.4)
            settled_row, settled_column = player_position()
            time.sleep(0.8)
            final_row, final_column = player_position()
            if down_row <= turned_row:
                raise AssertionError(f"按住 s 未下移: turned_row={turned_row}, down_row={down_row}")
            if final_row != settled_row or final_column != settled_column:
                raise AssertionError(
                    f"松开 s 后仍在移动: settled={settled_row},{settled_column} later={final_row},{final_column}")
            active = open_active_console(kernel)
            try:
                info = screen_info(kernel, active)
                if info.window.Top != 0:
                    raise AssertionError(f"实时样例发生滚屏: window.Top={info.window.Top}")
                height = info.window.Bottom - info.window.Top + 1
                width = info.window.Right - info.window.Left + 1
                if read_characters(kernel, active, height - 1, 0, width).strip():
                    raise AssertionError("实时样例绘制了最后一行")
                if read_characters(kernel, active, 0, width - 1, 1) != " ":
                    raise AssertionError("实时样例绘制了最后一列")
            finally:
                kernel.CloseHandle(active)
            exit_code = finish_myb(process, timeout=40)
        except BaseException:
            process.kill()
            process.wait()
            raise
        if exit_code != 0:
            raise AssertionError(f"console_realtime: exit={exit_code} != 0")
        require_page_restored(before, "console_realtime")
        if not frames_file.exists() or not summary_file.exists():
            raise AssertionError("实时样例未写出帧时间或摘要")
        intervals = [int(line) for line in frames_file.read_text(encoding="utf-8").split()
                     if line.strip()]
        summary = {}
        for line in summary_file.read_text(encoding="utf-8").splitlines():
            name, _, value = line.partition("=")
            summary[name] = value
        if len(intervals) < 300:
            raise AssertionError(f"实时样例帧数不足: {len(intervals)}")
        ordered = sorted(intervals)
        median = ordered[len(ordered) // 2]
        percentile_index = min(len(ordered) - 1, int(len(ordered) * 0.95))
        p95 = ordered[percentile_index]
        maximum = ordered[-1]
        if median > 34:
            raise AssertionError(f"实时样例帧间隔中位数 {median} ms > 34 ms")
        if p95 > 50:
            raise AssertionError(f"实时样例帧间隔 95 分位 {p95} ms > 50 ms")
        if summary.get("frames") != "330" or summary.get("size") != "120x30":
            raise AssertionError(f"实时样例摘要不符: {summary!r}")
        report["cases"].append({"name": "realtime_30fps_animation", "result": "PASS",
                                "window": "120x30", "frames": len(intervals),
                                "interval_median_ms": median, "interval_p95_ms": p95,
                                "interval_max_ms": maximum,
                                "direction_change_columns": [
                                    start_column, before_turn_column, turned_column,
                                    released_column, still_column],
                                "direction_change_rows": [
                                    start_row, before_turn_row, turned_row, released_row,
                                    still_row],
                                "vertical_move_rows": [turned_row, down_row, settled_row,
                                                       final_row],
                                "no_scroll": "PASS", "restored": "PASS"})

        report["result"] = "PASS"
    except BaseException as error:
        report["result"] = "FAIL"
        report["error"] = repr(error)
        if "handles" in locals():
            try:
                report["screen_on_failure"] = read_screen(kernel, handles["stdout"], 20000).rstrip()
            except OSError as screen_error:
                report["screen_error"] = repr(screen_error)
    (directory / "result.json").write_text(json.dumps(report, ensure_ascii=True, indent=2), encoding="utf-8")
    return 0 if report["result"] == "PASS" else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--interpreter", required=True, type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/m4-console"))
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--code-page", type=int, default=65001, help=argparse.SUPPRESS)
    arguments = parser.parse_args()
    arguments.interpreter = arguments.interpreter.resolve(strict=True)
    if os.name != "nt":
        parser.error("本验收需要 Windows 控制台 API")
    arguments.output.mkdir(parents=True, exist_ok=True)
    if arguments.worker:
        return worker(arguments)
    failed = False
    for code_page in (65001, 936):
        directory = arguments.output.resolve() / f"cp{code_page}"
        directory.mkdir(parents=True, exist_ok=True)
        result_file = directory / "result.json"
        result_file.unlink(missing_ok=True)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags = subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        command = [sys.executable, str(Path(__file__).resolve()), "--worker", "--interpreter",
                   str(arguments.interpreter), "--output", str(directory), "--code-page", str(code_page)]
        with subprocess.Popen(command, creationflags=subprocess.CREATE_NEW_CONSOLE,
                              startupinfo=startup) as process:
            try:
                exit_code = process.wait(timeout=180)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                exit_code = 1
        result = json.loads(result_file.read_text(encoding="utf-8")) if result_file.exists() else {}
        print(f"CP{code_page}: {result.get('result', 'FAIL')} "
              f"({len(result.get('cases', []))} cases); {result_file}")
        if result.get("error"):
            print(ascii(result["error"]))
        failed = failed or exit_code != 0 or result.get("result") != "PASS"
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
