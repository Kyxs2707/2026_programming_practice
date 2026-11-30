"""改写 PE 可执行文件的主线程栈 reserve，用于对照测量或部署验证。

只支持 PE32+（x64）。工具按输入复制字节后修改 IMAGE_OPTIONAL_HEADER 的
SizeOfStackReserve，并把 SizeOfStackCommit 设为 4096；不修改其他字段。

示例（仓库根目录）：

    python tools/patch_stack_reserve.py `
        --input build/ast-measure/myb.exe `
        --output build/ast-measure-2m/myb.exe `
        --reserve-bytes 2097152

输出目录必须已存在；同目录的 GCC 运行库需要另行复制。
"""

import argparse
import struct
import sys
from pathlib import Path

PE32_PLUS = 0x20B
SIZE_OF_STACK_RESERVE_OFFSET = 72
SIZE_OF_STACK_COMMIT_OFFSET = 80
DEFAULT_COMMIT = 4096


def patch(input_path: Path, output_path: Path, reserve: int) -> tuple[int, int]:
    data = bytearray(input_path.read_bytes())
    if data[:2] != b"MZ":
        raise ValueError("not a PE file: missing MZ header")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset : pe_offset + 4] != b"PE\0\0":
        raise ValueError("not a PE file: missing PE signature")
    optional = pe_offset + 4 + 20
    magic = struct.unpack_from("<H", data, optional)[0]
    if magic != PE32_PLUS:
        raise ValueError("only PE32+ (x64) images are supported")
    old_reserve = struct.unpack_from("<Q", data, optional + SIZE_OF_STACK_RESERVE_OFFSET)[0]
    struct.pack_into("<Q", data, optional + SIZE_OF_STACK_RESERVE_OFFSET, reserve)
    struct.pack_into("<Q", data, optional + SIZE_OF_STACK_COMMIT_OFFSET, DEFAULT_COMMIT)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(data)
    return old_reserve, reserve


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--reserve-bytes", required=True, type=int)
    args = parser.parse_args()
    if args.reserve_bytes < DEFAULT_COMMIT:
        print("reserve must be at least 4096 bytes", file=sys.stderr)
        return 2
    try:
        old, new = patch(args.input, args.output, args.reserve_bytes)
    except (OSError, ValueError, struct.error) as error:
        print(f"patch failed: {error}", file=sys.stderr)
        return 1
    print(f"patched {args.input} -> {args.output}: stack reserve {old} -> {new}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
