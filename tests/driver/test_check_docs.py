"""验证 tools/check_docs.py 的链接、锚点、禁用词与历史例外检查。"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "check_docs.py"
TERM = "文档检查测试占位词"


class CheckDocsTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="myb-docs-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        (self.root / "docs").mkdir()
        (self.root / "docs" / "forbidden_terms.yaml").write_text(
            "forbidden_terms:\n"
            f"  - {TERM}\n"
            "scope:\n"
            "  - title\n"
            "on_hit: rewrite_or_delete\n",
            encoding="utf-8",
        )

    def write(self, rel, text):
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")

    def run_check(self):
        return subprocess.run(
            [sys.executable, "-X", "utf8", str(TOOL), "--root", str(self.root)],
            capture_output=True, text=True, encoding="utf-8", timeout=15,
        )

    def test_valid_local_and_external_links_pass(self):
        self.write(
            "README.md",
            "# 首页\n\n"
            "## 1.2 使用 说明\n\n"
            "见[章节](#12-使用-说明)、[源码](lib/code.cpp)与"
            "[首页](README.md#12-使用-说明)，外部链接 <https://example.invalid/a> 不检查。\n\n"
            "`[行内代码示例](missing.md)` 不按链接检查。\n\n"
            "```text\n[代码块示例](missing.md)\n```\n",
        )
        self.write("lib/code.cpp", "int first = 1;\nint second = 2;\nint third = 3;\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("文档检查通过", result.stdout)

    def test_missing_local_file_and_heading_anchor_are_reported(self):
        self.write(
            "README.md",
            "# 首页\n\n"
            "[缺失文件](missing.md)\n\n"
            "[不存在的标题](#不存在)\n",
        )
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[missing-link]", result.stderr)
        self.assertIn("[missing-anchor]", result.stderr)

    def test_current_doc_line_anchor_is_rejected(self):
        self.write("README.md", "# 首页\n\n[越界](lib/code.cpp#L4)\n")
        self.write("lib/code.cpp", "first\nsecond\nthird\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[volatile-line-anchor]", result.stderr)

    def test_archived_line_anchor_is_range_checked(self):
        self.write("lib/code.cpp", "first\nsecond\nthird\n")
        report = "docs/reports/C++文件组织与注释审查报告.md"
        self.write(report, "# 历史报告\n\n[第三行](../../lib/code.cpp#L3)\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.write(report, "# 历史报告\n\n[越界](../../lib/code.cpp#L4)\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[missing-line-anchor]", result.stderr)

    def test_forbidden_term_is_reported_in_body_and_code_fence(self):
        self.write(
            "README.md",
            "# 首页\n\n"
            f"正文包含{TERM}。\n\n"
            "```text\n"
            f"代码块也包含{TERM}。\n"
            "```\n",
        )
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        errors = [line for line in result.stderr.splitlines() if "[forbidden-term]" in line]
        self.assertEqual(len(errors), 2, result.stderr)

    def test_forbidden_term_covers_source_comments_and_filenames(self):
        self.write("src/comment.cpp", f"// 含有{TERM}\nint value = 0;\n")
        self.write(f"src/{TERM}.hpp", "int value = 0;\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        errors = [line for line in result.stderr.splitlines() if "[forbidden-term]" in line]
        self.assertEqual(len(errors), 2, result.stderr)
        self.assertTrue(any("src/comment.cpp:1:" in line for line in errors), result.stderr)
        self.assertTrue(any(f"src/{TERM}.hpp:0:0" in line for line in errors), result.stderr)

    def test_trailing_whitespace_is_reported(self):
        self.write("README.md", "# 首页\n\n正文末尾有空格 \t\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[trailing-whitespace]", result.stderr)

    def test_html_anchor_passes(self):
        self.write("README.md", "# 首页\n\n<a id=\"custom\"></a>\n\n[跳转](#custom)\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_historical_missing_links_are_explicit_exceptions(self):
        self.write(
            "docs/reports/C++文件组织与注释审查报告.md",
            "# 历史报告\n\n"
            "[旧词法文件](../../src/frontend/scanner.cpp)\n\n"
            "[构建日志](../../build/historical.log)\n",
        )
        self.write(
            "docs/reports/需求覆盖表.md",
            "# 覆盖表\n\n[旧词法文件](../../src/frontend/scanner.cpp)\n",
        )
        result = self.run_check()
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stderr.count("[missing-link]"), 1, result.stderr)
        self.assertIn("docs/reports/需求覆盖表.md", result.stderr)
        self.assertNotIn("C++文件组织与注释审查报告.md", result.stderr)

        self.write("docs/reports/需求覆盖表.md", "# 覆盖表\n\n[现行说明](../guides/readme.md)\n")
        self.write("docs/guides/readme.md", "# 说明\n")
        result = self.run_check()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("历史归档例外 1", result.stdout)
        self.assertIn("build/ 证据 1", result.stdout)

    def test_invalid_root_returns_usage_error(self):
        with tempfile.TemporaryDirectory(prefix="myb-docs-empty-") as empty:
            result = subprocess.run(
                [sys.executable, "-X", "utf8", str(TOOL), "--root", empty],
                capture_output=True, text=True, encoding="utf-8", timeout=15,
            )
        self.assertEqual(result.returncode, 2)
        self.assertIn("not a MYB repository root", result.stderr)


if __name__ == "__main__":
    unittest.main()
