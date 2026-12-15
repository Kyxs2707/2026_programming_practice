#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""MYB 文档检查：本地链接、标题锚点、禁用词、行尾空白与源码行号策略。

在仓库根目录运行：
    python tools/check_docs.py
    python tools/check_docs.py --root <其他仓库根>

扫描根目录下全部 Markdown 文档用于链接检查，并扫描项目文本文件与全部文件名用于词表检查；
跳过 .git、build、tmp、third_party 等非项目文档目录。
检查规则：
  1. 相对链接目标存在；#片段对应当前文件的标题 slug 或手写 HTML 锚点。
  2. 禁用词表（docs/forbidden_terms.yaml）的词项不得出现在文件名或项目文本的任意一行中。
  3. 行尾不得有空格或制表符。
  4. 现行文档不使用可变的源码行号锚点；只有下列已归档报告可保留源码行号，且须在文件行数内。
明确的历史例外：
  - 指向 build/ 的链接是构建时证据，不要求干净检出存在，只统计不报错。
  - 下列已归档报告指向重写前已删除的 Flex 文件，只在目标缺失时跳过；
    其他文件或新增链接不享受该例外。
退出码：0 表示全部通过，1 表示发现问题，2 表示参数或配置错误。
"""
from __future__ import annotations

import argparse
import html
import os
import posixpath
import re
import sys
import unicodedata
from bisect import bisect_right
from dataclasses import dataclass, field
from pathlib import Path
from urllib.parse import unquote


EXCLUDED_DIRS = {
    ".git", ".agents", ".superpowers", ".vscode", "build", "tmp",
    "third_party", "__pycache__",
}
FENCE_RE = re.compile(r"^ {0,3}(`{3,}|~{3,})(.*)$")
ATX_RE = re.compile(r"^ {0,3}(#{1,6})(?:[ \t]+(.*?)|[ \t]*)$")
SETEXT_RE = re.compile(r"^ {0,3}(=+|-+)[ \t]*$")
LINE_ANCHOR_RE = re.compile(r"^L(\d+)(?:-L(\d+))?$")
CONTENT_SUFFIXES = {
    ".md", ".txt", ".cpp", ".hpp", ".h", ".c", ".py", ".ps1", ".psm1",
    ".json", ".yml", ".yaml", ".cmake", ".toml", ".myb", ".input",
}
CONTENT_FILENAMES = {".gitignore", ".gitattributes", ".clang-format"}
TERM_CONFIG = "docs/forbidden_terms.yaml"

# 两个历史报告冻结前指向已经删除的 Flex 前端文件。键为报告相对路径，值为缺失目标相对路径。
# 这里的例外只忽略“目标不存在”，仍检查其余链接、锚点、词表与行尾空白。
HISTORICAL_MISSING_LINKS = {
    "docs/reports/C++文件组织与注释审查报告.md": {
        "src/frontend/flex_allocations.hpp",
        "src/frontend/scanner.cpp",
        "src/frontend/scanner.hpp",
    },
    "docs/reports/前端文件拆分与产品注释调整记录.md": {
        "src/frontend/flex_allocations.hpp",
        "src/frontend/flex_allocations.cpp",
        "src/frontend/scanner.cpp",
    },
}
# 已冻结的报告中保留了当时的源码行号，只对它们允许 #Lnn；其他文档不得使用可变的源码行号链接。
ARCHIVED_LINE_ANCHOR_DOCS = {
    "docs/reports/C++文件组织与注释审查报告.md",
    "docs/reports/MYB归并排序性能归因报告.md",
    "docs/reports/MYB快速排序性能归因报告.md",
    "docs/reports/缺陷审计报告_2026-10-27.md",
}


@dataclass(frozen=True)
class Issue:
    file: str
    line: int
    column: int
    rule: str
    message: str


@dataclass(frozen=True)
class Link:
    file: str
    line: int
    column: int
    kind: str
    label: str
    target: str


@dataclass
class Document:
    rel: str
    text: str
    lines: list[str]
    in_code: list[bool]
    anchors: dict[str, dict] = field(default_factory=dict)


@dataclass
class Summary:
    documents: int = 0
    text_files: int = 0
    links: int = 0
    local_links: int = 0
    external_links: int = 0
    checked_links: int = 0
    skipped_build_links: int = 0
    historical_missing_links: int = 0
    forbidden_hits: int = 0
    trailing_whitespace: int = 0


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8-sig")


def repository_entries(root: Path) -> tuple[list[str], list[str]]:
    files: list[str] = []
    directories: list[str] = []
    for current, dirnames, filenames in os.walk(root):
        relative = Path(current).relative_to(root)
        dirnames[:] = sorted(name for name in dirnames if name not in EXCLUDED_DIRS)
        for name in dirnames:
            directories.append((relative / name).as_posix())
        for name in sorted(filenames):
            files.append((relative / name).as_posix())
    return sorted(files), sorted(directories)


def discover_documents(root: Path) -> list[str]:
    files, _ = repository_entries(root)
    return [rel for rel in files if rel.lower().endswith(".md")]


def mark_fences(lines: list[str]) -> list[bool]:
    in_code = [False] * len(lines)
    open_char: str | None = None
    open_len = 0
    for i, line in enumerate(lines):
        match = FENCE_RE.match(line)
        if open_char is None:
            if match:
                open_char = match.group(1)[0]
                open_len = len(match.group(1))
                in_code[i] = True
        else:
            in_code[i] = True
            if (
                match
                and match.group(1)[0] == open_char
                and len(match.group(1)) >= open_len
                and not match.group(2).strip()
            ):
                open_char = None
    return in_code


def mask_inline_code(line: str) -> str:
    """把反引号代码跨度替换为等长 x，保持列位置不变。"""
    out = list(line)
    i = 0
    while i < len(line):
        if line[i] != "`":
            i += 1
            continue
        end = i
        while end < len(line) and line[end] == "`":
            end += 1
        ticks = line[i:end]
        close = line.find(ticks, end)
        if close == -1:
            i = end
            continue
        for pos in range(i, close + len(ticks)):
            out[pos] = "x"
        i = close + len(ticks)
    return "".join(out)


def blank_html_comments(text: str) -> str:
    def replace(match: re.Match[str]) -> str:
        return "".join("\n" if ch == "\n" else " " for ch in match.group(0))

    return re.sub(r"<!--.*?-->", replace, text, flags=re.S)


def line_starts_of(lines: list[str]) -> list[int]:
    starts: list[int] = []
    offset = 0
    for line in lines:
        starts.append(offset)
        offset += len(line) + 1
    return starts


def plain_heading(raw: str) -> str:
    text = re.sub(r"<[^>]+>", "", raw)
    text = re.sub(r"!\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"(`+)(.+?)\1", lambda match: match.group(2).strip(), text)
    text = re.sub(r"(\*\*|__|\*|~~)", "", text)
    return re.sub(r"\s+", " ", html.unescape(text)).strip()


def github_slug(text: str) -> str:
    kept: list[str] = []
    for char in text.strip().lower():
        if char in "-_ ":
            kept.append(char)
        elif char.isspace():
            kept.append(" ")
        else:
            category = unicodedata.category(char)
            if category[0] in "LMN" or category == "Pc":
                kept.append(char)
    return "".join(kept).replace(" ", "-")


def load_document(rel: str, text: str) -> tuple[Document, str, list[int]]:
    lines = text.splitlines()
    in_code = mark_fences(lines)
    masked_lines = [
        " " * len(line) if in_code[i] else mask_inline_code(line)
        for i, line in enumerate(lines)
    ]
    masked_text = blank_html_comments("\n".join(masked_lines))
    starts = line_starts_of(lines)
    document = Document(rel=rel, text=text, lines=lines, in_code=in_code)
    add_heading_anchors(document)
    add_html_anchors(document, masked_text, starts)
    return document, masked_text, starts


def add_heading_anchors(document: Document) -> None:
    counts: dict[str, int] = {}

    def add_anchor(raw: str) -> None:
        visible = plain_heading(raw)
        base = github_slug(visible)
        if not base:
            return
        count = counts.get(base, 0)
        counts[base] = count + 1
        slug = base if count == 0 else f"{base}-{count}"
        document.anchors.setdefault(slug, {"type": "heading", "text": visible})

    skip_next = False
    for index, line in enumerate(document.lines):
        if document.in_code[index]:
            continue
        if skip_next:
            skip_next = False
            continue
        match = ATX_RE.match(line)
        if match:
            raw = (match.group(2) or "").strip()
            raw = re.sub(r"[ \t]+#+[ \t]*$", "", raw)
            add_anchor(raw)
            continue
        if (
            index + 1 < len(document.lines)
            and not document.in_code[index + 1]
            and line.strip()
            and SETEXT_RE.match(document.lines[index + 1])
            and not line.lstrip().startswith(("|", ">", "- ", "* ", "+ ", "<"))
        ):
            add_anchor(line.strip())
            skip_next = True


def add_html_anchors(document: Document, masked_text: str, starts: list[int]) -> None:
    tag_re = re.compile(
        r"<[A-Za-z][^>]*?\b(?:id|name)\s*=\s*(?:\"([^\"]*)\"|'([^']*)'|([^\s>]+))",
        re.I,
    )
    for match in tag_re.finditer(masked_text):
        value = html.unescape(next(group for group in match.groups() if group is not None))
        if value:
            line = bisect_right(starts, match.start())
            document.anchors.setdefault(value, {"type": "html", "line": line})


def offset_line(starts: list[int], offset: int) -> int:
    return bisect_right(starts, offset)


def label_start(text: str, close_index: int) -> int:
    depth = 0
    cursor = close_index - 1
    stop = max(0, close_index - 600)
    while cursor >= stop:
        char = text[cursor]
        if char == "]":
            depth += 1
        elif char == "[":
            if depth == 0:
                return cursor
            depth -= 1
        cursor -= 1
    return -1


def extract_links(document: Document, masked_text: str, starts: list[int]) -> list[Link]:
    links: list[Link] = []
    text = masked_text
    cursor = 0
    while True:
        close = text.find("](", cursor)
        if close == -1:
            break
        start = label_start(text, close)
        if start == -1:
            cursor = close + 2
            continue
        is_image = start > 0 and text[start - 1] == "!"
        label = text[start + 1:close]
        pos = close + 2
        while pos < len(text) and text[pos] in " \t\r\n":
            pos += 1
        if pos >= len(text):
            cursor = close + 2
            continue
        if text[pos] == "<":
            end = text.find(">", pos + 1)
            if end == -1 or "\n" in text[pos + 1:end]:
                cursor = close + 2
                continue
            dest = text[pos + 1:end]
            pos = end + 1
        else:
            begin = pos
            depth = 0
            while pos < len(text):
                char = text[pos]
                if char == "\\" and pos + 1 < len(text):
                    pos += 2
                    continue
                if char == "(":
                    depth += 1
                elif char == ")":
                    if depth == 0:
                        break
                    depth -= 1
                elif char in " \t\r\n" and depth == 0:
                    break
                pos += 1
            dest = text[begin:pos]
        after = pos
        while after < len(text) and text[after] in " \t\r\n":
            after += 1
        if after < len(text) and text[after] in "\"'(":
            closing = {"\"": "\"", "'": "'", "(": ")"}[text[after]]
            title_end = text.find(closing, after + 1)
            if title_end != -1 and "\n\n" not in text[after:title_end] and len(text[after:title_end]) < 300:
                after = title_end + 1
        while after < len(text) and text[after] in " \t\r\n":
            after += 1
        if after >= len(text) or text[after] != ")":
            cursor = close + 2
            continue
        dest = re.sub(r"\\([\\()\[\]])", r"\1", dest.strip())
        line = offset_line(starts, start)
        links.append(Link(
            file=document.rel,
            line=line,
            column=start - starts[max(line - 1, 0)] + 1,
            kind="image" if is_image else "inline",
            label=label.strip(),
            target=dest,
        ))
        cursor = after + 1

    for match in re.finditer(
        r"<(a|img)\b[^>]*?\b(href|src)\s*=\s*(?:\"([^\"]*)\"|'([^']*)'|([^\s>]+))",
        text,
        re.I,
    ):
        tag = match.group(1).lower()
        target = next(group for group in match.groups()[2:] if group is not None)
        line = offset_line(starts, match.start())
        links.append(Link(
            file=document.rel,
            line=line,
            column=match.start() - starts[max(line - 1, 0)] + 1,
            kind=f"html-{tag}",
            label="",
            target=html.unescape(target.strip()),
        ))

    for match in re.finditer(r"^ {0,3}\[([^\]\n]+)\]:[ \t]*(<[^>\n]+>|\S+)", text, re.M):
        target = match.group(2)
        if target.startswith("<") and target.endswith(">"):
            target = target[1:-1]
        line = offset_line(starts, match.start())
        links.append(Link(
            file=document.rel,
            line=line,
            column=match.start() - starts[max(line - 1, 0)] + 1,
            kind="definition",
            label=match.group(1),
            target=target,
        ))
    return links


def load_terms(root: Path) -> list[str]:
    path = root / "docs" / "forbidden_terms.yaml"
    if not path.is_file():
        raise ValueError(f"missing forbidden-term configuration: {path}")
    terms: list[str] = []
    section: str | None = None
    for raw in read_text(path).splitlines():
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        if not raw[0].isspace():
            section = raw.split(":", 1)[0].strip()
            continue
        match = re.match(r"\s*-\s*(.+?)\s*$", raw)
        if match and section == "forbidden_terms":
            terms.append(match.group(1).strip("\"'"))
    if not terms:
        raise ValueError(f"no forbidden terms found in {path}")
    return terms


def scan_term_lines(rel: str, lines: list[str], terms: list[str], issues: list[Issue]) -> int:
    hits = 0
    for line_no, line in enumerate(lines, 1):
        for term in terms:
            start = 0
            while True:
                index = line.find(term, start)
                if index == -1:
                    break
                hits += 1
                issues.append(Issue(rel, line_no, index + 1, "forbidden-term", "文本命中禁用词"))
                start = index + len(term)
    return hits


def check_forbidden_repository(
    root: Path,
    docs: dict[str, tuple[Document, str, list[int]]],
    terms: list[str],
    issues: list[Issue],
) -> tuple[int, int]:
    files, directories = repository_entries(root)
    hits = 0
    for node in directories + files:
        name = posixpath.basename(node)
        for term in terms:
            if term in name:
                hits += 1
                issues.append(Issue(node, 0, 0, "forbidden-term", "文件名命中禁用词"))
    scanned = 0
    for rel in files:
        if rel == TERM_CONFIG:
            continue
        path = root.joinpath(*rel.split("/"))
        if rel in docs:
            lines = docs[rel][0].lines
        else:
            suffix = path.suffix.lower()
            if suffix not in CONTENT_SUFFIXES and path.name not in CONTENT_FILENAMES:
                continue
            try:
                lines = read_text(path).splitlines()
            except UnicodeDecodeError:
                continue
        scanned += 1
        hits += scan_term_lines(rel, lines, terms, issues)
    return hits, scanned


def check_trailing_whitespace(rel: str, document: Document, issues: list[Issue]) -> int:
    hits = 0
    for line_no, line in enumerate(document.lines, 1):
        stripped = line.rstrip(" \t")
        if stripped != line:
            hits += 1
            issues.append(Issue(rel, line_no, len(stripped) + 1, "trailing-whitespace", "行尾有空白"))
    return hits


def split_target(target: str) -> tuple[str, str, bool]:
    value = target.strip()
    if value.startswith("#"):
        return "", value[1:], False
    if re.match(r"^[A-Za-z][A-Za-z0-9+.-]*:", value):
        return value, "", True
    if value.startswith("//"):
        return value, "", True
    path, _, fragment = value.partition("#")
    return path.split("?", 1)[0], fragment, False


def resolve_target(source: str, raw_path: str) -> str | None:
    decoded = unquote(raw_path).replace("\\", "/")
    if not decoded:
        return source
    if decoded.startswith("/"):
        joined = posixpath.normpath(decoded.lstrip("/"))
    else:
        joined = posixpath.normpath(posixpath.join(posixpath.dirname(source), decoded))
    if joined in (".", "..") or joined.startswith("../"):
        return None
    return joined


def line_count(path: Path) -> int:
    data = path.read_bytes()
    if not data:
        return 0
    return data.count(b"\n") + (0 if data.endswith(b"\n") else 1)


def check_links(
    root: Path,
    docs: dict[str, tuple[Document, str, list[int]]],
    links: list[Link],
    issues: list[Issue],
    summary: Summary,
) -> dict[str, Document]:
    cache: dict[str, Document] = {rel: data[0] for rel, data in docs.items()}

    def document_for(rel: str) -> Document:
        if rel not in cache:
            cache[rel] = load_document(rel, read_text(root.joinpath(*rel.split("/"))))[0]
        return cache[rel]

    for link in links:
        summary.links += 1
        raw_path, fragment, external = split_target(link.target)
        if external:
            summary.external_links += 1
            continue
        summary.local_links += 1
        resolved = resolve_target(link.file, raw_path)
        if resolved is None:
            issues.append(Issue(link.file, link.line, link.column, "link-outside-repo", link.target))
            continue
        if resolved.startswith("build/"):
            summary.skipped_build_links += 1
            continue
        target = root.joinpath(*resolved.split("/"))
        if not target.exists():
            allowed = HISTORICAL_MISSING_LINKS.get(link.file, set())
            if resolved in allowed:
                summary.historical_missing_links += 1
                continue
            issues.append(Issue(link.file, link.line, link.column, "missing-link", link.target))
            continue
        summary.checked_links += 1
        if not fragment:
            continue
        fragment = unquote(fragment)
        if target.is_dir():
            issues.append(Issue(link.file, link.line, link.column, "directory-anchor", link.target))
            continue
        line_match = LINE_ANCHOR_RE.match(fragment)
        if target.suffix.lower() == ".md" and not line_match:
            target_doc = document_for(resolved)
            if fragment not in target_doc.anchors:
                issues.append(Issue(link.file, link.line, link.column, "missing-anchor", f"{link.target} (#{fragment})"))
            continue
        if line_match:
            if link.file not in ARCHIVED_LINE_ANCHOR_DOCS:
                issues.append(Issue(
                    link.file, link.line, link.column, "volatile-line-anchor",
                    f"{link.target} (现行文档改用文件、标题锚点或测试名定位)",
                ))
                continue
            first = int(line_match.group(1))
            last = int(line_match.group(2) or first)
            total = line_count(target)
            if not (1 <= first <= last <= total):
                issues.append(Issue(link.file, link.line, link.column, "missing-line-anchor", f"{link.target} (file has {total} lines)"))
            continue
        issues.append(Issue(link.file, link.line, link.column, "unverified-anchor", link.target))
    return cache


def check(root: Path) -> tuple[list[Issue], Summary]:
    terms = load_terms(root)
    files = discover_documents(root)
    docs: dict[str, tuple[Document, str, list[int]]] = {}
    for rel in files:
        document, masked_text, starts = load_document(rel, read_text(root.joinpath(*rel.split("/"))))
        docs[rel] = (document, masked_text, starts)
    issues: list[Issue] = []
    summary = Summary(documents=len(files))
    all_links: list[Link] = []
    for rel, (document, masked_text, starts) in docs.items():
        summary.trailing_whitespace += check_trailing_whitespace(rel, document, issues)
        all_links.extend(extract_links(document, masked_text, starts))
    summary.forbidden_hits, summary.text_files = check_forbidden_repository(root, docs, terms, issues)
    check_links(root, docs, all_links, issues, summary)
    issues.sort(key=lambda item: (item.file, item.line, item.column, item.rule))
    return issues, summary


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="检查 MYB 文档的链接、锚点、禁用词与行尾空白。")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1], help="仓库根目录")
    args = parser.parse_args(argv)
    root = args.root.resolve()
    if not (root / "docs" / "forbidden_terms.yaml").is_file():
        print(f"check_docs: not a MYB repository root: {root}", file=sys.stderr)
        return 2
    try:
        issues, summary = check(root)
    except (OSError, UnicodeError, ValueError) as error:
        print(f"check_docs: {error}", file=sys.stderr)
        return 2
    if issues:
        for issue in issues:
            location = f"{issue.file}:{issue.line}:{issue.column}"
            print(f"{location}: [{issue.rule}] {issue.message}", file=sys.stderr)
        print(f"文档检查失败：{len(issues)} 项问题。", file=sys.stderr)
        return 1
    print(
        "文档检查通过："
        f"{summary.documents} 个 Markdown 文档、{summary.text_files} 个项目文本文件，{summary.links} 条链接"
        f"（本地 {summary.local_links}，外部 {summary.external_links}；"
        f"检查本地 {summary.checked_links}，build/ 证据 {summary.skipped_build_links}，"
        f"历史归档例外 {summary.historical_missing_links}）；"
        f"禁用词 {summary.forbidden_hits} 命中，行尾空白 {summary.trailing_whitespace} 处。"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
