# MYB 前端递归下降重写验收报告

> **后续状态（2026-11-30）：** 本报告记录的前端重写已合入 `dev`，远端 `windows-debug`、`windows-release` 与 CodeQL 已实际执行，本待合并 PR 会再次执行。AST 高度上限已于 2026-11-30 从 256 调整为 1024，解析递归上限 4096，主线程栈 8 MiB，见 [2026-11-30 MYB 语言 AST 增高计划](../plans/2026-11-30-MYB语言AST增高计划.md)；下文“当前状态”与“自动回归结果”保留验收当次记录。

本文记录 MYB 解释器前端从 Flex/Bison 改为手写词法分析器与递归下降解析器的实现、验证命令和验收结果，供维护者复查行为保持、构建清理和测试证据。记录日期：2026-11-24。

本次实施依据 [MYB 前端递归下降重写计划](../plans/MYB前端递归下降重写计划.md)（提交 `ce2d563` 引入）。位置与首错规则继续以[解释器设计](../specs/MYB解释器设计.md)的[源码与位置接口](../specs/MYB解释器设计.md#源码与位置接口)为准，前端工具选择由[解释器设计讨论记录](../specs/discussions/MYB解释器设计讨论记录.md)第 4.29 节替代第 4.9、4.13 节。

## 当前状态

前端重写已完成，本地 Debug 与 Release 全量验证通过，无生成器环境的干净配置、构建和测试通过。分支 `dsh/myb-rd-frontend` 基于 `dev` 的 `dd92624`，包含以下本地提交：

| 提交 | 内容 |
|---|---|
| `ce2d563` | 补入本计划文档（cherry-pick） |
| `f5b75b9` | `test: 固化前端 AST 位置与错误范围` |
| `059f8dd` | `refactor: 前端改为手写词法与递归下降解析` |
| `a4612d3` | `build: 移除 Flex/Bison 构建依赖` |
| `5009483` | `fix: 修复词法错误传播与程序节点范围`（独立审查发现的两处偏差及回归用例） |
| 本次文档提交 | 更新设计、讨论记录、计划、测试计划、项目步骤计划注记、README、需求覆盖表并新增本报告 |

远端 PR 与 GitHub Actions 的两个必需检查尚未执行；打开面向 `dev` 的 PR 后由远端 `windows-debug`、`windows-release` 复核。

## 改动范围

- 新增 `src/frontend/lexer.hpp/.cpp`（`TokenKind`、`Token`、`Lexer`）与 `src/frontend/rd_parser.hpp/.cpp`（`RdParser`）。
- `src/frontend/driver.hpp/.cpp` 改为每次 `parse()` 新建 `Lexer` 与 `RdParser`，删除 `Scanner`、`IntLexeme`、`FloatLexeme`、`accept()`。
- 删除 `src/frontend/lexer.l`、`parser.y`、`scanner.hpp/.cpp`、`flex_allocations.hpp/.cpp`。
- `CMakeLists.txt` 删除 `BISON_TARGET`、`FLEX_TARGET`、`myb_generated`、生成目录和生成头依赖；`cmake/FindMybTools.cmake` 只要求 Ninja 与 Python。
- `tools/ci.ps1`、`tools/verify_build.ps1`、`.github/workflows/ci.yml`、`.github/workflows/codeql.yml` 删除 Flex/Bison 查找、安装与生成参数；增量检查改为头文件到目标文件映射。
- 故障注入点 `FlexAllocation` 改名 `FrontendAllocation`，在 `Lexer` 的 token 文本分配前命中。
- 语言规范、AST 节点与工厂、Checker、Compiler、VM、内置函数和 CLI 未修改。

## 环境与验证方式

本机：Windows 11 `10.0.26300`；UCRT64 GCC `15.2.0`、CMake `4.1.0`、Ninja `1.13.0`、UCRT64 Python `3.12.12`。本机没有 PowerShell 7，因此未直接执行 `tools/ci.ps1` 与 `tools/verify_build.ps1`，改用等价的原生 CMake/Ninja/测试命令完成同一序列；脚本保留 `#Requires -Version 7.0`，由 GitHub Actions 的 `shell: pwsh` 执行。验证使用 `build/native_ci.ps1`（不提交，位于 `build/`）前置于 UCRT64 与仓库内 CMake/Ninja，命令要点：

```powershell
$root = 'E:\ProgramData\Project\202609_BUPT_programming_practice'
$env:PATH = 'D:\msys64\ucrt64\bin;' + $root + '\build\hosttools\bin;' +
    $root + '\build\hosttools\cmake\data\bin;' + $env:PATH
$cmake = $root + '\build\hosttools\cmake\data\bin\cmake.exe'
& $cmake -S . -B build/debug -G Ninja -DCMAKE_BUILD_TYPE=Debug `
  -DCMAKE_C_COMPILER=D:/msys64/ucrt64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/msys64/ucrt64/bin/g++.exe `
  "-DCMAKE_MAKE_PROGRAM=$root/build/hosttools/bin/ninja.exe" `
  -DPython3_EXECUTABLE=D:/msys64/ucrt64/bin/python.exe -DMYB_BUILD_INTERNAL_TESTS=ON
& $cmake --build build/debug --parallel
& build/debug/myb_internal_tests.exe
& D:/msys64/ucrt64/bin/python.exe -m unittest discover -s tests/driver -v
$env:MYB_INTERPRETER = "$root\build\debug\myb.exe"
& D:/msys64/ucrt64/bin/python.exe -m unittest discover -s tests/cli -v
& D:/msys64/ucrt64/bin/python.exe tools/run_blackbox.py --interpreter $env:MYB_INTERPRETER
```

Release 使用相同流程与 `-DCMAKE_BUILD_TYPE=Release -DMYB_BUILD_INTERNAL_TESTS=OFF`，并执行发布隔离检查与 B01、B02 性能检查。

## 自动回归结果

| 检查 | Debug | Release |
|---|---|---|
| 干净配置、并行构建 | 退出 0，73 步 | 退出 0 |
| C++ 内部测试 | 119 通过，0 失败 | 不构建 |
| 驱动自测 | 39 通过 | 按计划归 Debug |
| CLI | 14 通过 | 14 通过 |
| 正式 MYB 黑盒 | 374 通过，0 失败 | 374 通过，0 失败 |
| 发布隔离 | 不适用 | 38 条编译命令，无测试钩子或测试目录依赖 |
| B01、B02 性能 | 不适用 | 两项均通过 |

内部测试数量由 86 项变为 119 项：删除原 `flex_ledger_failure`、`flex_fatal_classification` 两项生成器专用用例，新增 `frontend_span_*` 6 项、`lexer_*` 17 项、`rd_parser_*` 12 项。独立审查后补充的回归断言并入已有用例文件，内部测试数量保持 119。新增用例名与需求映射见[需求覆盖表](需求覆盖表.md)。

日志为 `build/ci-logs/debug/native-ci.log`、`build/ci-logs/release/native-ci.log`（本地文件，不提交）。

## 行为保持证据

| 契约 | 证据 |
|---|---|
| AST 形状、节点顺序与高度 | `frontend_smoke`、`frontend_parse`、`frontend_shapes_and_spans`、`rd_parser_all_node_shapes`；`ast-capacity` 黑盒与 `rd_parser_ast_height_limits` 验证 256 层通过、257 层 Resource/Capacity |
| 程序节点范围 | 前导空白、注释与开头 BOM 不移动 `AstProgram` 起点；`frontend_span_empty_forms`、`rd_parser_empty_forms` 断言程序范围从字节 0 到末项终点 |
| 节点与符号位置 | `frontend_span_statements`、`frontend_span_expressions`、`rd_parser_statement_spans`、`rd_parser_expression_spans`；在旧前端上固定后在新的 Lexer/RdParser 上通过 |
| 词法错误类别与范围 | `frontend_span_lexical_errors`、`lexer_lexical_error_table`、`lexer_number_longest_match`、`lexer_invalid_number_spans`、`lexer_string_error_table`、`lexer_non_ascii_and_nul_spans`；覆盖 BOM、NUL、非法数字、非法转义、未闭合字符串、非法 Unicode 标量、完整码点范围 |
| 逗号后词法错误传播 | `rd_parser_syntax_errors` 覆盖参数、实参、数组、结构字段中逗号后紧跟词法非法 token；错误经 `RdParser::match` 读取下一 token 时仍以 `FrontendFailure` 正常诊断，不终止进程 |
| 语法错误类别与范围 | `frontend_span_error_ranges`、`frontend_span_parse_errors`、`rd_parser_syntax_errors`；覆盖尾随逗号、链式比较、链式赋值、块内声明、`for` 缺 `let`/`in`、空下标、缺分隔符等 |
| 解析首错终止、不恢复 | 上述错误用例均只产生一个 `FrontendFailure`；黑盒 `syntax-error`、`later-syntax-blocks-output` 验证首个错误阻止后续输出 |
| 连续解析与失败后重新解析 | `rd_parser_consecutive_parses`、`frontend_smoke`、`frontend_failure_cleanup_and_locations`、`failure_integration` |
| token 分配失败不留部分 AST | `lexer_allocation_failure`、`failure_integration` 的 `FrontendAllocation` 1～3 次命中；失败类别 Resource/Allocation、退出 3，随后可重新解析 |
| `--check` 与 CLI 语义 | 14 项 CLI 自测与 374 项黑盒；包含 `--check` 不执行、stdin 不被消费、退出码与诊断前缀 |
| 源码位置规则 | `source_positions`、`source_utf8_boundaries` 与黑盒 `source-encoding`、`source-bom-newlines`、`source-internal-nul`；BOM 仅开头允许，CRLF/单独 CR、NUL 与多字节码点范围不变 |
| 最小负整数例外 | `frontend_edges` 中 `-9223372036854775808` 通过、正幅值超界由 Checker 报 Range |
| 超深输入保护 | `rd_parser_depth_limits` 以 30000 字符深括号、深一元、未闭合深块调用解析器，均得 HostFailure(Resource, Capacity)；CLI 对同类输入退出 3，不崩溃 |

与旧实现的有意差异：

- 词法/语法错误消息文本改为具体描述，不再复刻 Bison 的 `syntax error, unexpected ...`；错误类别、原因与字节范围不变，CLI 与黑盒不断言消息正文。
- 删除 Flex 后端的 `INT_MAX` 词法缓冲上限，偏移改用 `size_t`/`uint64_t`；超大源码仍由容器与内存边界按 Resource 故障处理。
- 新增 1024 层解析深度保护；合法 256 层 AST 正常通过，超深未闭合结构以 Resource/Capacity 退出 3。

## 无生成器构建证据

静态检查：

```powershell
Select-String -Path CMakeLists.txt,cmake/*.cmake,tools/*.ps1,.github/workflows/*.yml `
  -Pattern 'FLEX|BISON|flex|bison'
```

结果零命中；`src/`、`tests/`、`README.md`、`docs/guides/构建与测试.md` 同样零命中。历史计划与历史报告中的旧工具描述按计划保留。

在不含 `D:/msys64/usr/bin` 的 PATH 中，`Get-Command flex,bison -ErrorAction SilentlyContinue` 无输出；随后配置、构建并运行 `build/no-generators`：

| 检查 | 结果 |
|---|---|
| configure | 退出 0，工具输出只含 Ninja 与 Python |
| build | 73 步，退出 0 |
| 内部测试 | 119 通过，0 失败 |
| CLI | 14 通过 |
| 黑盒 | 374 通过，0 失败 |
| 生成目录 | 无 `generated/`、`generated/parser.hpp`、`generated/lexer.cpp` |
| 编译命令 | `compile_commands.json` 68 条，均无生成器源与生成目录 |

增量头文件依赖在干净 Debug 树中逐项检查：仅更新头文件时间，确认目标对象重新生成后恢复时间，内容不变。

| 头文件 | 目标对象 | 结果 |
|---|---|---|
| `src/frontend/lexer.hpp` | `CMakeFiles/myb_core.dir/src/frontend/rd_parser.cpp.obj` | 通过 |
| `src/frontend/rd_parser.hpp` | `CMakeFiles/myb_core.dir/src/frontend/driver.cpp.obj` | 通过 |
| `src/frontend/driver.hpp` | `CMakeFiles/myb_core.dir/src/frontend/driver.cpp.obj` | 通过 |

## 独立审查

独立审查者未参与实现，按计划 Task 6.7 对照本计划完成检查，并独立执行验证：从 Flex/Bison 起点构建旧前端，以同一 AST/错误转储器对新旧实现做 2220 条语料差分；从头构建 Debug 与 Release，运行内部测试、驱动、CLI、黑盒、无生成器配置、深度保护与静态检查。审查确认本报告的验证计数与构建清理事实，并发现两处测试未覆盖的偏差：

| 编号 | 问题 | 处理 |
|---|---|---|
| B1 | `RdParser::match` 声明为 `noexcept`，其调用的 `advance()` 可抛 `FrontendFailure`；逗号后紧跟词法非法 token 时进程终止（退出码 `0xC0000409`），旧实现正常诊断 | 删除该 `noexcept`；在 `rd_parser_syntax_errors` 增加参数、实参、数组、结构字段四类逗号后词法错误用例 |
| B2 | 含前导空白、注释或开头 BOM 的非空程序，`AstProgram` 范围从首项起点开始；旧文法从字节 0 开始 | `parse_program()` 改为固定起点 0、终点取末项终点；在 `frontend_span_empty_forms`、`rd_parser_empty_forms` 增加前导 trivia 与 BOM 程序的范围断言 |

修复后重新构建并运行 Debug 与 Release 全量回归：内部测试 119、驱动 39、CLI 14、黑盒 374 全部通过；审查者复跑新旧差分后确认 2220 条语料不再有差异，B1 用例不再崩溃。审查者还在独立副本完成干净构建、无生成器配置与三处头文件增量检查（3/3 通过）。审查提出的文档与链接统计意见已并入本报告与相关文档。残余风险：解析深度 1024 下的宿主栈余量未单独测量，超深输入验证以数万字符用例覆盖；远端 CI 未执行。

## 文档与记录

- 解释器设计文档：前端章节改为手写 `Lexer`/`RdParser`/`Token` 与位置规则；文件树、构建章节、风险与验收映射同步更新。
- 讨论记录新增第 4.29 节，记录本次决定、行为保持、有意变化与验收条件；第 4.9、4.13 节标注由 4.29 节替代。
- 实施计划、测试计划、构建指南、README、需求覆盖表同步到当前实现；历史任务的完成记录与历史报告保留原文。
- 修改与新增文档的禁用词检查零命中；本分支改动与新增的 10 份文档共 546 条相对链接全部有效。全 `docs/` 扫描中另有 11 条断链位于未改写的历史报告，指向已删除的旧前端文件，按“历史报告保留原文”的约定未改写。
- 项目步骤计划顶部已加 2026-11-24 注记，说明前端改为手写并保留历史 Flex/Bison 步骤。

## 未完成项与待确认事项

1. 远端 PR 与 `windows-debug`、`windows-release` 两个必需检查未执行；本地没有 PowerShell 7，CI 脚本本身未在本机原样运行。
2. 按计划 6.2，解释器设计的前端章节更新需用户确认后再合并；本次先随分支提交草案。
3. 只读目录与文件的建议变更需用户写入：`AGENTS.md` 工具链行去掉 Flex/Bison；`docs/rules/CI与合并规则.md` 第 11、32 行去掉 Flex/Bison 描述。具体替换文本见提交说明或会话报告。
4. `.github/workflows/codeql.yml` 删除 Flex/Bison 属计划文件表之外的一致性补充，已记录并在审查中核对。
5. 历史报告（M1–M4、缺陷修复、终端验收等）未改写，旧 Flex/Bison 前端源码保留在 Git 历史中；其中 11 条指向旧前端文件的相对链接按历史保留原则未改写。
6. 设计文档保留批准时的历史状态句（例如“尚未实现或通过工具链验证”），未改写为当前状态；阅读时以顶部 2026-11-24 变更说明与讨论记录 4.29 节为准。

## 历史报告保留说明

本次只新增本报告并更新当前设计与计划类文档；`docs/reports/` 下既有报告保持原样，包括 `测试报告_v0.1.md`、`M2测试报告.md`、`M3测试报告.md`、`M4测试报告.md`、`MYB缺陷修复验收报告.md` 及审计、终端验收记录。旧前端文件已从当前工作树删除，仍可通过 Git 历史查看。
