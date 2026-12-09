#!/usr/bin/env python3
"""Read MYB frame records and virtual frame times for human and agent review."""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import sys
from typing import TextIO

FRAME_HEADER = "myb-frames 1"
TIMES_HEADER = "myb-frame-times 1"
MAX_COLUMNS = 1000
MAX_ROWS = 1000
MAX_CELLS = 100000
INT64_MAX = (1 << 63) - 1
WIDE_RANGES = (
    (0x1100, 0x115F), (0x2E80, 0x303E), (0x3041, 0x33FF), (0x3400, 0x4DBF),
    (0x4E00, 0x9FFF), (0xA000, 0xA4CF), (0xAC00, 0xD7A3), (0xF900, 0xFAFF),
    (0xFE30, 0xFE4F), (0xFF00, 0xFF60), (0xFFE0, 0xFFE6),
    (0x20000, 0x2FFFD), (0x30000, 0x3FFFD),
)
COMBINING_RANGES = (
    (0x0300, 0x036F), (0x1AB0, 0x1AFF), (0x1DC0, 0x1DFF),
    (0x20D0, 0x20FF), (0xFE20, 0xFE2F),
)


class FrameFormatError(ValueError):
    """The frame record or time record is not in the documented format."""


def display_width(character: str) -> int:
    """Return the display columns of one Unicode scalar, following spec 9.4.4."""
    codepoint = ord(character)
    if any(low <= codepoint <= high for low, high in COMBINING_RANGES):
        return 0
    if any(low <= codepoint <= high for low, high in WIDE_RANGES):
        return 2
    return 1


def text_width(text: str) -> int:
    """Return the display width of a whole string."""
    return sum(display_width(character) for character in text)


@dataclass(frozen=True)
class Cell:
    """One displayed character cell: start column, text and width."""

    column: int
    text: str
    width: int


@dataclass(frozen=True)
class Frame:
    """One published screen: number, size and rendered rows."""

    number: int
    width: int
    height: int
    rows: tuple[str, ...]

    @property
    def size(self) -> str:
        return f"{self.width}x{self.height}"


def cells(row: str) -> tuple[Cell, ...]:
    """Split a rendered row into display cells, merging combining marks."""
    result: list[Cell] = []
    column = 0
    for character in row:
        width = display_width(character)
        if width == 0:
            if result:
                previous = result[-1]
                result[-1] = Cell(previous.column, previous.text + character, previous.width)
            continue
        result.append(Cell(column, character, width))
        column += width
    return tuple(result)


def _lines(text: str, description: str) -> list[str]:
    if "\r" in text:
        raise FrameFormatError(f"{description}: CR is not allowed; the file must use LF")
    lines = text.split("\n")
    if lines[-1] != "":
        raise FrameFormatError(f"{description}: missing final LF")
    lines.pop()
    return lines


def _read_text(path: Path) -> str:
    try:
        raw = path.read_bytes()
    except OSError as error:
        raise FrameFormatError(f"cannot read {path}: {error}") from error
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError as error:
        raise FrameFormatError(f"{path}: not valid UTF-8: {error}") from error


def load_frames(path: Path) -> list[Frame]:
    """Parse a `myb-frames 1` file and return frames in recorded order."""
    lines = _lines(_read_text(path), str(path))
    if not lines or lines[0] != FRAME_HEADER:
        raise FrameFormatError(f"{path}: expected first line {FRAME_HEADER!r}")
    frames: list[Frame] = []
    index = 1
    while index < len(lines):
        header = re.fullmatch(r"frame ([1-9][0-9]*) ([1-9][0-9]*)x([1-9][0-9]*)", lines[index])
        if header is None:
            raise FrameFormatError(f"{path}:{index + 1}: invalid frame header")
        number, width, height = (int(group) for group in header.groups())
        expected = len(frames) + 1
        if number != expected:
            raise FrameFormatError(
                f"{path}:{index + 1}: frame number {number} should be {expected}")
        if width > MAX_COLUMNS or height > MAX_ROWS or width * height > MAX_CELLS:
            raise FrameFormatError(f"{path}:{index + 1}: frame size {width}x{height} is too large")
        rows_start = index + 1
        rows_end = rows_start + height
        if rows_end > len(lines):
            raise FrameFormatError(
                f"{path}:{index + 1}: frame {number} needs {height} rows, file ends early")
        rows = tuple(lines[rows_start:rows_end])
        for row_index, row in enumerate(rows):
            if any(ord(character) < 0x20 or ord(character) == 0x7F for character in row):
                raise FrameFormatError(
                    f"{path}:{rows_start + row_index + 1}: row contains a control character")
            if text_width(row) > width - 1:
                raise FrameFormatError(
                    f"{path}:{rows_start + row_index + 1}: row is wider than the safe area")
        frames.append(Frame(number, width, height, rows))
        index = rows_end
    return frames


def load_times(path: Path) -> list[int]:
    """Parse a `myb-frame-times 1` file and return one millisecond per frame."""
    lines = _lines(_read_text(path), str(path))
    if not lines or lines[0] != TIMES_HEADER:
        raise FrameFormatError(f"{path}: expected first line {TIMES_HEADER!r}")
    times: list[int] = []
    for index, line in enumerate(lines[1:], start=2):
        header = re.fullmatch(r"frame ([1-9][0-9]*) (0|[1-9][0-9]*)", line)
        if header is None:
            raise FrameFormatError(f"{path}:{index}: invalid frame time line")
        number, milliseconds = int(header.group(1)), int(header.group(2))
        expected = len(times) + 1
        if number != expected:
            raise FrameFormatError(f"{path}:{index}: frame number {number} should be {expected}")
        if milliseconds > INT64_MAX:
            raise FrameFormatError(f"{path}:{index}: time exceeds Int64")
        if times and milliseconds < times[-1]:
            raise FrameFormatError(f"{path}:{index}: times must not decrease")
        times.append(milliseconds)
    return times


def load_pair(frames_path: Path, times_path: Path | None) -> tuple[list[Frame], list[int] | None]:
    """Load frames and, when given, the aligned time record."""
    frames = load_frames(frames_path)
    if times_path is None:
        return frames, None
    times = load_times(times_path)
    if len(times) != len(frames):
        raise FrameFormatError(
            f"{times_path}: {len(times)} time records for {len(frames)} frames")
    return frames, times


def _quoted(text: str) -> str:
    return json.dumps(text, ensure_ascii=False)


def _slice(row: dict[int, Cell], start: int, end: int) -> str:
    text: list[str] = []
    column = start
    while column < end:
        cell = row.get(column)
        if cell is None:
            text.append(" ")
            column += 1
        else:
            text.append(cell.text)
            column += cell.width
    return "".join(text)


def _frame_cells(frame: Frame) -> list[dict[int, Cell]]:
    return [{cell.column: cell for cell in cells(row)} for row in frame.rows]


def _changed_runs(old: dict[int, Cell], new: dict[int, Cell]) -> list[tuple[int, int, str, str]]:
    columns = sorted(set(old) | set(new))
    changed = [column for column in columns if old.get(column) != new.get(column)]
    if not changed:
        return []
    runs: list[tuple[int, int, str, str]] = []
    start = changed[0]
    endpoint = start + max(old.get(start, Cell(start, " ", 1)).width,
                           new.get(start, Cell(start, " ", 1)).width)
    for column in changed[1:]:
        width = max(old.get(column, Cell(column, " ", 1)).width,
                    new.get(column, Cell(column, " ", 1)).width)
        if column > endpoint:
            runs.append((start, endpoint, _slice(old, start, endpoint),
                         _slice(new, start, endpoint)))
            start = column
        endpoint = max(endpoint, column + width)
    runs.append((start, endpoint, _slice(old, start, endpoint), _slice(new, start, endpoint)))
    return runs


def _position(frame: Frame, character: str) -> tuple[int, int] | None:
    for row_index, row in enumerate(frame.rows):
        for cell in cells(row):
            if cell.text == character or cell.text.startswith(character) or character in cell.text:
                return row_index, cell.column
    return None


def _print_list(frames: list[Frame], times: list[int] | None, out: TextIO) -> None:
    if not frames:
        print(f"{FRAME_HEADER}: 0 frames", file=out)
        return
    sizes = {frame.size for frame in frames}
    summary = f"{FRAME_HEADER}: {len(frames)} frames" + (f", {sizes.pop()}" if len(sizes) == 1 else "")
    print(summary, file=out)
    header = f"{'frame':<6}{'size':<7}" + (f"{'ms':<6}" if times else "") + "nonempty"
    print(header, file=out)
    for frame, milliseconds in zip(frames, times if times is not None else [None] * len(frames)):
        nonempty = sum(1 for row in frame.rows if row.strip())
        line = f"{frame.number:<6}{frame.size:<7}"
        if times is not None:
            line += f"{milliseconds:<6}"
        print(line + str(nonempty), file=out)


def _print_show(frame: Frame, milliseconds: int | None, out: TextIO) -> None:
    when = f" at {milliseconds} ms" if milliseconds is not None else ""
    print(f"frame {frame.number} {frame.size}{when}", file=out)
    tens = "".join(" " if column < 10 else str((column // 10) % 10)
                   for column in range(frame.width))
    units = "".join(str(column % 10) for column in range(frame.width))
    print("    " + tens, file=out)
    print("    " + units, file=out)
    for row_index, row in enumerate(frame.rows):
        print(f"{row_index:2d} |{row}", file=out)


def _pair_header(first: Frame, second: Frame, first_ms: int | None,
                 second_ms: int | None) -> str:
    header = f"frames {first.number} -> {second.number}"
    if first_ms is not None and second_ms is not None:
        header += f": {first_ms} -> {second_ms} ms, delta {second_ms - first_ms} ms"
    if first.size != second.size:
        header += f", size {first.size} -> {second.size}"
    return header


def _print_diff(frames: list[Frame], times: list[int] | None, track: str | None,
                out: TextIO) -> None:
    for index in range(len(frames) - 1):
        first, second = frames[index], frames[index + 1]
        first_ms = times[index] if times is not None else None
        second_ms = times[index + 1] if times is not None else None
        header = _pair_header(first, second, first_ms, second_ms)
        old_rows = _frame_cells(first)
        new_rows = _frame_cells(second)
        changes: list[str] = []
        rows = max(len(old_rows), len(new_rows))
        for row_index in range(rows):
            old = old_rows[row_index] if row_index < len(old_rows) else {}
            new = new_rows[row_index] if row_index < len(new_rows) else {}
            for start, end, before, after in _changed_runs(old, new):
                changes.append(
                    f"row {row_index} col {start}: {_quoted(before)} -> {_quoted(after)}")
        if changes:
            print(header, file=out)
            for change in changes:
                print(f"  {change}", file=out)
        else:
            print(f"{header}: no cell changes", file=out)
    if track is None:
        return
    print(f"track {_quoted(track)}", file=out)
    previous: tuple[int, int] | None = None
    previous_ms: int | None = None
    for index, frame in enumerate(frames):
        milliseconds = times[index] if times is not None else None
        position = _position(frame, track)
        if position is None:
            print(f"  frame {frame.number}: not found", file=out)
        else:
            row, column = position
            detail = f"row {row} col {column}"
            if previous is not None:
                detail += f", delta {column - previous[1]:+d} col, row {row - previous[0]:+d}"
            if milliseconds is not None and previous_ms is not None:
                detail += f", {milliseconds - previous_ms} ms"
            print(f"  frame {frame.number}: {detail}", file=out)
        previous = position
        previous_ms = milliseconds


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="frames.py",
        description="Read MYB frame records and virtual frame times.")
    commands = parser.add_subparsers(dest="command", required=True)
    listing = commands.add_parser("list", help="list frames, sizes and virtual times")
    listing.add_argument("frames", type=Path)
    listing.add_argument("--times", type=Path)
    show = commands.add_parser("show", help="show one frame with row and column numbers")
    show.add_argument("frames", type=Path)
    show.add_argument("--times", type=Path)
    show.add_argument("--frame", type=int, default=1)
    diff = commands.add_parser("diff", help="compare adjacent frames and track a character")
    diff.add_argument("frames", type=Path)
    diff.add_argument("--times", type=Path)
    diff.add_argument("--track", metavar="CHAR")
    return parser


def main(argv: list[str] | None = None, out: TextIO | None = None) -> int:
    """Run one viewer command; return 0 on success and 2 on format or usage errors."""
    stream = out if out is not None else sys.stdout
    arguments = _parser().parse_args(argv)
    try:
        frames, times = load_pair(arguments.frames, arguments.times)
        if arguments.command == "list":
            _print_list(frames, times, stream)
        elif arguments.command == "show":
            if not frames:
                raise FrameFormatError(f"{arguments.frames}: no frames to show")
            if arguments.frame < 1 or arguments.frame > len(frames):
                raise FrameFormatError(
                    f"{arguments.frames}: frame {arguments.frame} is outside 1..{len(frames)}")
            frame = frames[arguments.frame - 1]
            _print_show(frame, times[arguments.frame - 1] if times is not None else None, stream)
        else:
            _print_diff(frames, times, arguments.track, stream)
    except FrameFormatError as error:
        print(f"frames.py: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    # 帧内容可能包含任意 Unicode 文本；固定按 UTF-8 写出，避免控制台代码页
    # 或管道 locale 改变工具输出字节。
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8")
    exit_status = 0
    try:
        exit_status = main()
        sys.stdout.flush()
    except OSError:
        # 下游提前关闭管道（例如分页器）时不输出二次错误；把标准输出转到空设备，
        # 让解释器退出时的缓冲刷新也成功。
        exit_status = 0
        try:
            devnull = os.open(os.devnull, os.O_WRONLY)
            os.dup2(devnull, sys.stdout.fileno())
            os.close(devnull)
        except OSError:
            pass
    raise SystemExit(exit_status)
