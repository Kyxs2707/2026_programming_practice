#!/usr/bin/env python3
"""生成 MYB 标识符字符码点表。

用法：
    python tools/gen_unicode_id.py            # 重新生成
    python tools/gen_unicode_id.py --check    # 只校验已提交文件与生成结果一致

数据来源是本机 CPython 的 unicodedata 与 str.isidentifier()。脚本固定要求
Unicode 15.1.0；升级 Unicode 时需要同步语言规范与版本号，重新生成并提交。
"""

from __future__ import annotations

import argparse
import sys
import unicodedata
from pathlib import Path

EXPECTED_UNICODE_VERSION = "15.1.0"
OUTPUT_RELATIVE_PATH = Path("src/frontend/unicode_id_tables.hpp")

# E1：不可见变体与连接符。区间与分类固定为 D78 决定的内容。
E1_RANGES = [
    (0x034F, 0x034F, "FormatCharacter"),
    (0x115F, 0x1160, "FormatCharacter"),
    (0x17B4, 0x17B5, "FormatCharacter"),
    (0x180B, 0x180D, "VariationSelector"),
    (0x180F, 0x180F, "VariationSelector"),
    (0x200C, 0x200D, "JoinControl"),
    (0x3164, 0x3164, "FormatCharacter"),
    (0xFE00, 0xFE0F, "VariationSelector"),
    (0xFFA0, 0xFFA0, "FormatCharacter"),
    (0xE0100, 0xE01EF, "VariationSelector"),
]

# E2：两个 CJK 兼容汉字块。只排除有规范分解的重复码位。
E2_BLOCKS = [(0xF900, 0xFAFF), (0x2F800, 0x2FA1D)]

# E3：全角 ASCII 变体，映射目标为 source - 0xFEE0。
E3_RANGES = [
    (0xFF10, 0xFF19),
    (0xFF21, 0xFF3A),
    (0xFF3F, 0xFF3F),
    (0xFF41, 0xFF5A),
]

EXCLUSION_KINDS = [
    "VariationSelector",
    "JoinControl",
    "FormatCharacter",
    "CompatibilityIdeograph",
    "FullwidthForm",
]


def is_identifier_start(code_point: int) -> bool:
    if 0xD800 <= code_point <= 0xDFFF:
        return False
    return chr(code_point).isidentifier()


def is_identifier_continue(code_point: int) -> bool:
    if 0xD800 <= code_point <= 0xDFFF:
        return False
    return ("a" + chr(code_point)).isidentifier()


def collect_compatibility_mappings() -> dict[int, int]:
    mappings: dict[int, int] = {}
    for first, last in E2_BLOCKS:
        for code_point in range(first, last + 1):
            if not is_identifier_start(code_point):
                continue
            decomposition = unicodedata.decomposition(chr(code_point))
            if not decomposition or decomposition.startswith("<"):
                continue
            parts = decomposition.split()
            if len(parts) != 1:
                raise SystemExit(
                    f"unexpected non-singleton decomposition at U+{code_point:04X}: "
                    f"{decomposition!r}"
                )
            target = int(parts[0], 16)
            target_char = chr(target)
            if not target_char.isidentifier() or unicodedata.decomposition(target_char):
                raise SystemExit(
                    f"decomposition target U+{target:04X} is not a stable unified code point"
                )
            mappings[code_point] = target
    return mappings


def collect_ranges(code_points: set[int]) -> list[tuple[int, int]]:
    ranges: list[tuple[int, int]] = []
    for code_point in sorted(code_points):
        if ranges and ranges[-1][1] + 1 == code_point:
            ranges[-1] = (ranges[-1][0], code_point)
        else:
            ranges.append((code_point, code_point))
    return ranges


def format_entries(entries: list[str], per_line: int = 3) -> str:
    lines = []
    for index in range(0, len(entries), per_line):
        chunk = entries[index : index + per_line]
        lines.append("    " + " ".join(chunk))
    return "\n".join(lines)


def generate(unicode_version: str, python_version: str) -> str:
    starts = {code_point for code_point in range(0x110000) if is_identifier_start(code_point)}
    continues = {
        code_point for code_point in range(0x110000) if is_identifier_continue(code_point)
    }
    if 0x5F not in starts:
        raise SystemExit("underscore is missing from identifier start characters")

    excluded: set[int] = set()
    for first, last, _kind in E1_RANGES:
        excluded.update(range(first, last + 1))

    compatibility = collect_compatibility_mappings()
    excluded.update(compatibility)

    fullwidth = set()
    for first, last in E3_RANGES:
        for code_point in range(first, last + 1):
            fullwidth.add(code_point)
            excluded.add(code_point)

    expected_exceptions = {
        0xFA0E,
        0xFA0F,
        0xFA11,
        0xFA13,
        0xFA14,
        0xFA1F,
        0xFA21,
        0xFA23,
        0xFA24,
        0xFA27,
        0xFA28,
        0xFA29,
    }
    block_identifiers = {
        code_point
        for first, last in E2_BLOCKS
        for code_point in range(first, last + 1)
        if is_identifier_start(code_point)
    }
    if len(excluded - fullwidth - set(compatibility)) != 269:
        raise SystemExit("E1 must contain 269 code points")
    if len(compatibility) != 1002:
        raise SystemExit("E2 must contain 1002 code points")
    if len(fullwidth) != 63:
        raise SystemExit("E3 must contain 63 code points")
    if block_identifiers - set(compatibility) != expected_exceptions:
        raise SystemExit("compatibility block exceptions do not match D78")

    start_ranges = collect_ranges(starts - excluded)
    continue_ranges = collect_ranges(continues - excluded)
    exclusion_ranges = [(first, last, kind) for first, last, kind in E1_RANGES]
    compatibility_entries = sorted(compatibility.items())
    fullwidth_ranges = collect_ranges(fullwidth)

    comments = [
        "// 本文件由 tools/gen_unicode_id.py 生成，请勿手工修改。",
        f"// 数据来源：Unicode {unicode_version}，CPython {python_version} 的 unicodedata 与 str.isidentifier()。",
        "// 重新生成：python tools/gen_unicode_id.py；校验：python tools/gen_unicode_id.py --check",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace myb::unicode_id {",
        "",
        "/** @brief 一个左闭右闭的码点区间。 */",
        "struct CodePointRange {",
        "    std::uint32_t first;",
        "    std::uint32_t last;",
        "};",
        "",
        "/** @brief 标识符起始码点区间，按码点升序排列。 */",
        "inline constexpr CodePointRange kIdentifierStart[] = {",
        format_entries([f"{{0x{first:04X}, 0x{last:04X}}}," for first, last in start_ranges]),
        "};",
        "",
        "/** @brief 标识符续接码点区间，按码点升序排列。 */",
        "inline constexpr CodePointRange kIdentifierContinue[] = {",
        format_entries([f"{{0x{first:04X}, 0x{last:04X}}}," for first, last in continue_ranges]),
        "};",
        "",
        "/** @brief 排除字符的分类，供词法错误提示使用。 */",
        "enum class ExclusionKind : std::uint8_t {",
        "    VariationSelector = 1,",
        "    JoinControl = 2,",
        "    FormatCharacter = 3,",
        "    CompatibilityIdeograph = 4,",
        "    FullwidthForm = 5,",
        "};",
        "",
        "/** @brief E1 不可见变体与连接符的码点区间。 */",
        "struct ExclusionRange {",
        "    std::uint32_t first;",
        "    std::uint32_t last;",
        "    ExclusionKind kind;",
        "};",
        "inline constexpr ExclusionRange kExclusionRanges[] = {",
        format_entries(
            [
                f"{{0x{first:04X}, 0x{last:04X}, ExclusionKind::{kind}}},"
                for first, last, kind in exclusion_ranges
            ]
        ),
        "};",
        "",
        "/** @brief 兼容汉字重复码位到统一码位的映射，按 source 升序排列。 */",
        "struct CodePointMapping {",
        "    std::uint32_t source;",
        "    std::uint32_t target;",
        "};",
        "inline constexpr CodePointMapping kCompatibilityMappings[] = {",
        format_entries(
            [f"{{0x{source:04X}, 0x{target:04X}}}," for source, target in compatibility_entries]
        ),
        "};",
        "",
        "/** @brief 全角 ASCII 变体的码点区间；目标码点为 source - 0xFEE0。 */",
        "inline constexpr CodePointRange kFullwidthRanges[] = {",
        format_entries([f"{{0x{first:04X}, 0x{last:04X}}}," for first, last in fullwidth_ranges]),
        "};",
        "",
        "} // namespace myb::unicode_id",
        "",
    ]
    return "\n".join(comments)


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 MYB 标识符字符码点表")
    parser.add_argument(
        "--check",
        action="store_true",
        help="只校验已提交文件与生成结果一致，不写入文件",
    )
    args = parser.parse_args()

    if unicodedata.unidata_version != EXPECTED_UNICODE_VERSION:
        print(
            f"expect Unicode {EXPECTED_UNICODE_VERSION}, got {unicodedata.unidata_version}",
            file=sys.stderr,
        )
        return 1

    repository_root = Path(__file__).resolve().parents[1]
    output_path = repository_root / OUTPUT_RELATIVE_PATH
    content = generate(
        unicodedata.unidata_version, f"{sys.version_info[0]}.{sys.version_info[1]}"
    )

    if args.check:
        try:
            existing = output_path.read_text(encoding="utf-8")
        except FileNotFoundError:
            print(f"missing generated file: {output_path}", file=sys.stderr)
            return 1
        if existing != content:
            print(f"generated file is out of date: {output_path}", file=sys.stderr)
            return 1
        print(f"generated file is up to date: {OUTPUT_RELATIVE_PATH.as_posix()}")
        return 0

    output_path.write_text(content, encoding="utf-8", newline="\n")
    print(
        f"wrote {OUTPUT_RELATIVE_PATH.as_posix()} "
        f"({len(content.encode('utf-8'))} bytes)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
