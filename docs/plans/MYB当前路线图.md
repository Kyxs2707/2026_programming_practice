# MYB 当前路线图与交付台账

> 文档状态：现行。最后核对：2026-12-15。
>
> 本文件是项目当前状态、原始需求交付和未完成事项的入口。历史计划只用于追溯；新的进展、阻塞和待办统一写入本文件。

## 1. 当前版本与验证入口

- 当前解释器版本：`myb 0.9.0 (language 0.7)`；语言规范为 0.7、D01–D91，见 [MYB 语言规范](../specs/MYB语言规范.md) 与 [CLI 版本定义](../../src/cli/options.hpp)（`version_text` 常量）。
- 实现入口：[README](../../README.md)、[解释器设计](../specs/MYB解释器设计.md)、[构建与测试](../guides/构建与测试.md)。
- 当前核心能力：手写词法分析器与递归下降解析器、导入加载器、全文件结构检查、字节码生成与核验、显式帧 VM、37 个内置、`stdlib/sort.myb`、控制台交互与实时循环、帧记录与动画查看。
- 最近一次两配置验收为 2026-12-15 本轮文档与检查工具修复后的本地完整运行：Debug 为 206 项内部测试、92 项驱动测试、29 项 CLI 测试、550 项默认黑盒与文档检查通过；Release 为 46 条编译命令隔离核验、29 项 CLI、550 项黑盒、文档检查与 B01/B02 性能回归通过。日志位于 `build/ci-logs/debug/ci.log` 与 `build/ci-logs/release/ci.log`（构建产物与日志不纳入版本控制）。此前应用阶段验收见[应用开发记录](<../reports/天干数字1-12应用开发记录.md>)。测试数量随用例增加，引用前以 [默认黑盒清单](../../tests/blackbox/manifest.json)、[内部测试](../../tests/internal)、[驱动测试](../../tests/driver) 与 [CLI 测试](../../tests/cli) 的当前内容为准。

| 当前核对项 | 结果 | 来源 |
|---|---:|---|
| 默认黑盒用例 | 550 项 | [manifest.json](../../tests/blackbox/manifest.json) |
| 内部测试注册 | 206 项 | `tests/internal/*.cpp` 的 `MYB_TEST` |
| 驱动测试 | 92 项 | `unittest discover -s tests/driver` |
| CLI 测试 | 29 项 | `unittest discover -s tests/cli` |
| 文档检查 | 通过（62 个 Markdown 文档及项目文本，0 项问题） | [check_docs.py](../../tools/check_docs.py) |
| 隐藏控制台检查 | 36 项（18 项 × 2 代码页） | [MYB 实时控制台验收](../reports/MYB实时控制台验收.md) |

跨语言性能结论见[性能测试报告](../reports/性能测试报告.md)；语言决定与测试的逐条对应见[需求覆盖表](../reports/需求覆盖表.md)。这两份报告分别回答“实测性能如何”和“语言决定由什么用例覆盖”；原始需求是否交付看本文的交付台账。

## 2. 原始需求交付台账

下表按[原始需求文档](../requirements/原始需求文档.md)第 2 节的交付清单核对。R1–R7 沿用原项目步骤的编号，答辩材料列为第 8 项。

| 原始交付 | 状态 | 交付物与证据 | 说明与下一步 |
|---|---|---|---|
| R1 语法规则文档 | 已交付 | [MYB 语言规范](../specs/MYB语言规范.md)（v0.7，D01–D91） | 规范正文与实现的主要契约已于 2026-12-15 对齐 D89–D91 |
| R2 解释器源程序 | 已交付 | `src/`、[README](../../README.md)、[构建与测试](../guides/构建与测试.md) | 当前入口 `myb 0.9.0 (language 0.7)`，37 个内置 |
| R3 完整黑盒测试与一键执行 | 已交付 | [默认清单](../../tests/blackbox/manifest.json) 550 项、[run_blackbox.py](../../tools/run_blackbox.py)、[需求覆盖表](../reports/需求覆盖表.md) | 逐条决定覆盖见覆盖表；应用用例已纳入默认清单 |
| R4 性能测试报告 | 已交付 | [性能测试报告](../reports/性能测试报告.md)、8 个用例（[integer_dispatch](../../benchmarks/cases/integer_dispatch/GUIDE.md)、[mergesort](../../benchmarks/cases/mergesort/GUIDE.md)、[mergesort_zh](../../benchmarks/cases/mergesort_zh/GUIDE.md)、[merge_ops](../../benchmarks/cases/merge_ops/GUIDE.md)、[quicksort](../../benchmarks/cases/quicksort/GUIDE.md)、[quicksort_ops](../../benchmarks/cases/quicksort_ops/GUIDE.md)、[implicit_tree_sum](../../benchmarks/cases/implicit_tree_sum/GUIDE.md)、[recursion_controls](../../benchmarks/cases/recursion_controls/GUIDE.md)） | 报告汇总现有 8 个用例；已覆盖 3 个模块，其余模块为可选扩展，见 D5 |
| R5 开发指南与 AI 使用文档 | 已交付，持续维护 | [解释器开发指南](../guides/解释器开发指南.md)、[性能测试指南](../guides/性能测试指南.md)、[构建与测试](../guides/构建与测试.md)、[myb-script skill](../../.dsh/skills/myb-script/SKILL.md) | 2026-12-15 已同步已知不一致并增加[文档检查工具](../../tools/check_docs.py)；后续随语言与工具变化持续维护 |
| R6 不少于 200 行的应用与真实开发记录 | 已交付 | [天干数字 1-12](../../apps/stems12/README.md)、[应用开发记录](<../reports/天干数字1-12应用开发记录.md>)、[stems12.myb](../../apps/stems12/stems12.myb) | 开发记录载明主程序 4 个源文件共 1296 行（非空非注释 1163 行）；开发记录已随本轮提交纳入版本控制 |
| R7 全部工作的 Git 历史 | 已交付 | 当前 Git 历史 | 性能测试报告、应用开发记录、答辩材料、原始测量结果与文档检查工具均已随本轮提交纳入版本控制；超大的本地临时结果继续按报告说明留在仓库外 |
| 第 8 项 系统介绍 PPT | 已交付 | [20261215_程序设计实践答辩.pptx](../reports/20261215_程序设计实践答辩.pptx) | 答辩演示及配套图片附件已随本轮提交纳入版本控制 |

## 3. 未完成事项与完成记录

### 3.1 可选后续事项

阻断性交付、文档同步与归档已经完成；下表仅保留可选扩展。

| 编号 | 优先级 | 事项 | 完成标准 |
|---|---|---|---|
| D5 | 低（可选） | 扩展跨语言性能用例 | 如需覆盖全部模块，为 `strings_text`、`builtins_io`、`startup_frontend` 各增至少一个同算法用例并更新[性能测试报告](../reports/性能测试报告.md)；若暂不扩展，在报告中保留当前“3/6 模块”的适用边界 |

### 3.2 已完成的关键修订

- 2026-12-15：完成规范与设计对齐，[语言规范](../specs/MYB语言规范.md) 与[解释器设计](../specs/MYB解释器设计.md) 对 D89–D91 的状态、内置名单、依据版本和驱动验收项已对齐当前实现。
- 2026-12-15：完成[性能测试报告](../reports/性能测试报告.md)，汇总 8 个用例、两轮优化、控制台数据、局限与原始结果索引。
- 2026-12-15：完成计划归档与入口收敛，[MYB 解释器实施计划](MYB解释器实施计划.md) 与 [MYB 项目实施步骤](<../superpowers/plans/2026-10-11-myb-implementation.md>) 已冻结为历史归档；本文件成为现行状态入口。
- 2026-12-15：完成 D1–D4。[CI 与合并规则](../rules/CI与合并规则.md) 已分出现行规则与 2026-10-23 历史验收，写明 B01/B02、`-SkipPerformance` 与 CodeQL；技能参考和操作指南的已知不一致已修正，标准库导入与 WASD 边界示例已用解释器复验；[需求覆盖表](../reports/需求覆盖表.md) 已明确角色并移除 21 个漂移源码行号锚点；新增 [tools/check_docs.py](../../tools/check_docs.py) 与驱动自测并接入 `tools/ci.ps1` 的两配置流程。检查工具覆盖 Markdown 链接与标题锚点、项目文本及文件名词表、行尾空白；现行文档禁止可变的源码行号锚点，只允许四份已归档报告按文件行数范围保留。
- 2026-12-15：处理原审查报告剩余低优先级项：[README](../../README.md) 区分默认宿主与 `--frames` 下的 `screen_size`；[解释器设计](../specs/MYB解释器设计.md) 的 `--help` 说明改为与实际输出一致；[语言设计讨论记录](../specs/discussions/MYB语言设计讨论记录.md) 的有效决定索引补入 D90；[语言规范](../specs/MYB语言规范.md) 第 12.4、12.6 节阅读示例改为已按当前解释器运行核对并链接对应黑盒分组。
- 2026-12-15：完成 D6 交付归档与最终验收。[性能测试报告](../reports/性能测试报告.md)、[应用开发记录](<../reports/天干数字1-12应用开发记录.md>)、[答辩 PPT](../reports/20261215_程序设计实践答辩.pptx)及附件、文档检查工具与测试、首次运行结果摘要等未跟踪交付物已随本轮提交纳入版本控制。Debug、Release 与文档检查的最终结果见第 1 节；超大的本地临时结果继续按报告说明留在仓库外。

## 4. 维护约定

1. **本文件是现行状态入口。** 版本、交付状态、未完成事项和下一步只在这里更新；README、AGENTS 和开发指南链接到本文件。
2. **历史文档不再回填现状。** 实施计划、项目步骤、M1–M4 报告保留原日期与原记录；如需记录新的执行结果，写入本文件或新报告，不修改旧记录冒充当时已知。
3. **完成项要有证据。** 标记“已交付”时链接到实际文件、测试或验收记录；未完成或待归档的交付物如实标注，不用“基本完成”等模糊状态。
4. **容易变化的数字不单独成为契约。** 测试数量以清单或测试发现结果为准；报告引用数量时注明核对日期与来源。
5. **文档检查前置。** 更新本文件或相关文档后运行 `python tools/check_docs.py` 与 `git diff --check`；脚本检查本地链接、标题与行号锚点、禁用词和行尾空白，无法执行时不得将会话记为完成。
