# MYB 归并排序性能归因报告

> 2026-12-04 追记：解释器优化已按第 12 节分步实施并复测，mergesort n=1M 中位数从 9.5257 s 降到 2.6158 s。同日第二轮从 dev `7fd4aea` 继续 S6a、S6b、S7，进一步降到 1.9689 s；S8 尝试因负收益回退，见第 13 节。

## 1. 结论摘要

- **瓶颈模块**：`objects_arrays`。整数循环用例 `integer_dispatch` 的 MYB/Python 比值只有 1.08–1.15，而归并排序为 2.15–2.29；差距集中在数组下标读写与比较循环，而不是分派和 Int64 算术。
- **瓶颈操作**：`GET_INDEX`、`SET_INDEX`、`COMPARE` 与配套的 `JUMP_FALSE`/`JUMP`。n=1,000,000 时共执行 11.67 亿条指令，其中数组下标读 7,743 万次、下标写 4,000 万次、比较 8,693 万次。
- **代码位置**：分派在 [src/vm/vm.cpp](../../src/vm/vm.cpp#L498) 的 `GET_INDEX`、[src/vm/vm.cpp](../../src/vm/vm.cpp#L541) 的 `SET_INDEX`、[src/vm/vm.cpp](../../src/vm/vm.cpp#L398) 的 `COMPARE`；具体数组语义在 [src/runtime/sequence_ops.cpp](../../src/runtime/sequence_ops.cpp#L53) 的 `get_index` 与 [src/runtime/sequence_ops.cpp](../../src/runtime/sequence_ops.cpp#L99) 的 `set_index`；指令由 [src/bytecode/compiler.cpp](../../src/bytecode/compiler.cpp#L247) 的 `emit(Op::GET_INDEX, ...)` 与 [src/bytecode/compiler.cpp](../../src/bytecode/compiler.cpp#L256) 的 `emit(Op::SET_INDEX, ...)` 生成。
- **估算收益**：数组读路径 MYB 每次比 Python 多 20.2 ns，7,743 万次约合 1.56 s；比较路径扣除两次读后每次多 35.8 ns，按约 1,893 万次数据比较估算约合 0.68 s。两项合计约 **2.24 s**，约占 n=1M 档 10.46 s 的 21.4%；若保持其余部分不变，耗时约降至 8.22 s。`SET_INDEX` 的单项成本未能从差分实验中分离，未计入该估算。

## 2. 测量环境与命令

| 项目 | 值 |
|---|---|
| 机器 | Windows 11 `10.0.26300`，AMD Ryzen 7 8845H（8 核 16 线程，标称 3.8 GHz），32 GB |
| 电源方案 | 平衡；正式测量时机器空闲 |
| 构建 | Release `build/release/myb.exe`，提交 `4505a94`；Debug、Release `ci.ps1` 均通过 |
| 对照 | UCRT64 Python 3.12.12 |
| 控制 | 单逻辑 CPU（掩码 16384）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出恢复 |
| 轮次 | 每个输入预热 1 次，两种语言交替 10 轮 |

正式测量：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261203T1416-4505a94
```

- 全量结果：[results.summary.json](../../benchmarks/results/20261203T1416-4505a94/results.summary.json)。`mergesort`、`integer_dispatch` 为 passed；`merge_ops` 首次判定 inconclusive。
- `merge_ops` 重跑：[20261203T1424-4505a94/results.json](../../benchmarks/results/20261203T1424-4505a94/results.json)，passed。本报告的差分表采用最后一次重跑数据；全量运行的摘要与两次重跑的记录都保留（[1416 摘要](../../benchmarks/results/20261203T1416-4505a94/results.summary.json)、[1423](../../benchmarks/results/20261203T1423-4505a94/results.json)、[1424](../../benchmarks/results/20261203T1424-4505a94/results.json)）。
- opcode 计数：[opcode_stats/mergesort_1m.json](../../benchmarks/results/20261203T1416-4505a94/opcode_stats/mergesort_1m.json) 与 [opcode_stats/merge_ops/](../../benchmarks/results/20261203T1416-4505a94/opcode_stats/merge_ops/)。

体积说明：驱动为每轮保存完整 stdout 的十六进制，单份 `results.json` 约 648 MB。两份完整文件已移至本地 `tmp/big-results/`，不进版本库；仓库保留 `results.summary.json`，它删除所有 `*_hex` 字段，保留环境、统计、每轮耗时、CPU 与内存字段。报告中的表格由该摘要与 1424 重跑生成。

## 3. 第 1 步：模块对比

数据来自 [results.summary.json](../../benchmarks/results/20261203T1416-4505a94/results.summary.json)。“扣除启动后比值”= (MYB 中位数 − MYB 启动对照) / (Python 中位数 − Python 启动对照)。

| 用例 | 输入 | 工作量 | MYB 中位数 | Python 中位数 | 比值 | 扣除启动后比值 | MYB 纳秒/元素 | Python 纳秒/元素 |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| integer_dispatch | n_1m | 1,000,000 | 0.2415 s | 0.2235 s | 1.0805 | 1.1662 | 241.5 | 223.5 |
| integer_dispatch | n_2m | 2,000,000 | 0.4702 s | 0.4155 s | 1.1316 | 1.1786 | 235.1 | 207.7 |
| integer_dispatch | n_3m | 3,000,000 | 0.6953 s | 0.6058 s | 1.1478 | 1.1801 | 231.8 | 201.9 |
| mergesort | n_100k | 100,000 | 0.8726 s | 0.3813 s | 2.2887 | 2.4554 | 8,725.9 | 3,812.6 |
| mergesort | n_200k | 200,000 | 1.7657 s | 0.8124 s | 2.1735 | 2.2433 | 8,828.6 | 4,062.0 |
| mergesort | n_500k | 500,000 | 4.6752 s | 2.1716 s | 2.1529 | 2.1781 | 9,350.5 | 4,343.1 |
| mergesort | n_1m | 1,000,000 | 10.4629 s | 4.7603 s | 2.1979 | 2.2096 | 10,462.9 | 4,760.3 |

启动对照中位数：MYB 0.0158 s，Python 0.0323 s（`mergesort` 用例）。

观测：

1. 整数循环比值 1.08–1.15，与计划中“分派与 Int64 算术不是瓶颈”的判断一致。
2. 归并排序每元素耗时从 8.7 µs 增至 10.5 µs，Python 从 3.8 µs 增至 4.8 µs；两者都随 n log n 增长，但 MYB 的绝对值始终约为 Python 的 2.2 倍。
3. CPU 中位数与完整进程耗时接近（n=1M：10.4375 s 对 10.4629 s），本负载是计算受限，不靠 I/O 等待。

## 4. 第 2 步：差分操作

`merge_ops` 在同一函数内先构造 `a[i] = i`，再执行一个模式的循环体；构造开销在两种语言、所有模式中相同，差分时互相抵消。成本 =（该模式中位数 − `baseline_1m` 中位数）/ 工作量，单位纳秒/次。

数据来自 [重跑 results.json](../../benchmarks/results/20261203T1424-4505a94/results.json)。

| 模式 | 循环体相对 baseline 的差异 | MYB 纳秒/次 | Python 纳秒/次 |
|---|---|---:|---:|
| add | `s += i`，操作数由常量改为局部变量 | −0.6 | 1.4 |
| branch | 增加 `i % 2` 与一个分支，只有一半迭代执行 `s += 1` | 40.6 | −2.8 |
| read | 增加 `a[i]` 下标读 | 24.3 | 4.1 |
| write | 删除 `s += 1`，增加 `a[i] = i` 与一次末尾读取 | −11.9 | −21.7 |
| compare | 增加 `a[i] <= a[i+1]` 与分支 | 112.3 | 36.1 |
| call | 增加一次用户函数 `inc(i)` 调用 | 57.6 | 11.0 |

七个模式在 n=1M 的 opcode 增量（每次迭代，由统计构建实测）：

| 模式 | 相对 baseline 的主要 opcode 变化 |
|---|---|
| add | `LOAD_LOCAL +1`、`CONST −1` |
| branch | `COMPARE +1`、`JUMP_FALSE +1`、`BINARY +0.5`、`CONST +1.5`、`JUMP +0.5` |
| read | `GET_INDEX +1`、`LOAD_LOCAL +2`、`CONST −1` |
| write | `SET_INDEX +1`、`LOAD_LOCAL +2`、`BINARY −1`、`CONST −1`、`STORE_LOCAL −1` |
| compare | `GET_INDEX +2`、`LOAD_LOCAL +4`、`COMPARE +1`、`BINARY +1`、`CONST +1`、`JUMP_FALSE +1`、`JUMP +1` |
| call | `PRECALL +1`、`CALL +1`、`RETURN +1`、`LOAD_LOCAL +1` |

观测：

1. `add` 与 baseline 的 opcode 数量几乎相同，MYB 差值为 −0.6 ns，说明局部槽与常量的取值成本接近，差分表没有被这类噪声主导。
2. `read` 的 MYB 增量 24.3 ns，是 Python 4.1 ns 的约 5.9 倍；`compare` 扣除两次读后，MYB 63.7 ns、Python 27.9 ns，约 2.3 倍；`call` 为 57.6 对 11.0 ns，约 5.2 倍。
3. `write` 与 `branch` 的值为负，因为这两个模式删除了 baseline 的 `s += 1`，只保留部分写入。它们只能说明“数组写 + 更少算术”的净差，不能当作单项成本的绝对值。

## 5. 第 3 步：规模指数

`α = ln(t2 / t1) / ln(n2 / n1)`，`t` 取扣除启动对照后的中位数。

| 区间 | MYB α | Python α | 差值 |
|---|---:|---:|---:|
| 100,000→200,000 | 1.0303 | 1.1607 | −0.1304 |
| 200,000→500,000 | 1.0688 | 1.1010 | −0.0322 |
| 500,000→1,000,000 | 1.1649 | 1.1441 | +0.0207 |
| 100,000→1,000,000（总） | 1.0861 | 1.1319 | −0.0458 |

观测：

1. 理论 `n log n` 在 100k→1M 区间约 1.13；MYB 总指数 1.0861、Python 1.1319，两者都处于该量级，没有出现接近 2.0 的平方路径。
2. 500k→1M 的 MYB α 比 Python 高 0.0207，远低于计划中 0.15 的判定阈值，不能视为额外退化。
3. `compare` 模式在 500k→1M、1M→2M 的 MYB α 分别为 0.9562、0.9424，接近线性；每次迭代的数组访问与比较成本没有随规模上升。

## 6. 第 4 步：opcode 分布与代码位置

统计构建：`cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON`，再由 [tools/opcode_stats.py](../../tools/opcode_stats.py) 运行 n=1M 的 `mergesort`。统计构建只用于计数，不参与耗时测量。

该统计能力是本轮为第 4 步新增的默认关闭诊断选项 `MYB_OPCODE_STATS`：[CMakeLists.txt](../../CMakeLists.txt#L17) 增加 `option(... OFF)`，只有显式打开时才定义宏；[src/vm/vm.cpp](../../src/vm/vm.cpp#L14) 的计数、重置与 stderr 输出全部在 `#ifdef MYB_OPCODE_STATS` 内。正常 Release、CI 和 benchmark 构建都不定义该宏，计数代码在预处理阶段被移除。

| opcode | 次数 | 占比 | 主要来源 |
|---|---:|---:|---|
| LOAD_LOCAL | 465,298,786 | 39.88% | `i`、`j`、`k`、`left`、`mid`、`right`、`nums`、`temp` 等局部变量读取 |
| STORE_LOCAL | 89,000,121 | 7.63% | `i += 1`、`temp[k] = ...` 等写入 |
| JUMP_FALSE | 87,433,224 | 7.49% | `while`、`if` 条件为假时的跳转 |
| CONST | 87,000,073 | 7.46% | 常量 `0`、`1`、`2`、`n` 的装入 |
| COMPARE | 86,932,777 | 7.45% | `i < mid`、`j < right`、`nums[i] <= nums[j]` 等比较 |
| BINARY | 86,000,055 | 7.37% | `width * 2`、`i + 1`、`k + 1` 等算术 |
| GET_INDEX | 77,433,126 | 6.64% | `nums[i]`、`temp[t]` 等下标读 |
| JUMP | 55,464,341 | 4.75% | 循环回边与 `if` 后的合并跳转 |
| SET_INDEX | 40,000,000 | 3.43% | `temp[k] = ...`、`nums[o] = ...` 下标写 |
| DROP | 23,216,125 | 1.99% | 表达式语句结果出栈 |
| DUP | 19,716,570 | 1.69% | 复合赋值与自增的目标读取 |
| CHECK_BOOL | 19,216,123 | 1.65% | `&&` 与条件表达式的 Bool 检查 |
| 其余 13 项 | 10,000,000 级以下 | 2.57% | `CALL`/`PRECALL`、`CLEAR_LOCALS`、`ITER_*` 等 |
| 合计 | 1,166,711,464 | 100.00% | |

代码位置：

| opcode | 分派位置 | 语义实现 | 生成位置 |
|---|---|---|---|
| GET_INDEX | [vm.cpp](../../src/vm/vm.cpp#L498) | [sequence_ops.cpp](../../src/runtime/sequence_ops.cpp#L53) `get_index` | [compiler.cpp](../../src/bytecode/compiler.cpp#L247) |
| SET_INDEX | [vm.cpp](../../src/vm/vm.cpp#L541) | [sequence_ops.cpp](../../src/runtime/sequence_ops.cpp#L99) `set_index` | [compiler.cpp](../../src/bytecode/compiler.cpp#L256) |
| COMPARE | [vm.cpp](../../src/vm/vm.cpp#L398) | `ValueOps::compare` | [compiler.cpp](../../src/bytecode/compiler.cpp#L268) |
| LOAD_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L344) | `store_.value(index)` | 绑定布局与编译器 |

opcode 次数与单项成本相乘的量级估算（只对能对应的路径给出）：

| 路径 | 次数 | MYB 单次增量 | 估算耗时 | 占 n=1M 的 10.4629 s |
|---|---:|---:|---:|---:|
| 数组读（GET_INDEX 及地址计算） | 77,433,126 | 24.3 ns | 1.88 s | 18.0% |
| 用户函数调用（CALL/PRECALL/RETURN） | 7,000,008 | 57.6 ns | 0.40 s | 3.9% |
| 数组写（SET_INDEX） | 40,000,000 | 未能分离 | 未估算 | — |
| 比较/分支 | 86,932,777 | 112.3 ns（含两次读） | 不能直接相乘 | — |

说明：

- `LOAD_LOCAL` 占比最高，但它是每次读取局部槽的固定成本，不能直接乘 24.3 ns；`24.3 ns` 只是 `read` 模式相对 baseline 的增量，已包含两次额外的局部读取。
- `CALL` 的 7,000,008 次大部分是 `int`、`split`、`str`、`append`、`join` 等内置调用，57.6 ns 来自用户函数 `inc`，只能作为调用路径的上限参考，不能直接套到内置调用。
- `COMPARE` 的 8,693 万次包含循环条件比较与数据比较；`112.3 ns` 是 `compare` 模式相对 baseline 的净增量，不能按全部 8,693 万次相乘。

## 7. 收益估算

以 n=1,000,000 档、MYB 10.4629 s 为基准：

1. **数组读路径**：`(24.3 − 4.1) ns × 77,433,126 ≈ 1.56 s`。假设 `GET_INDEX` 路径的成本降到 Python 的差分水平，其余不变。
2. **比较/分支路径**：`compare` 模式含两次数组读，扣除后 MYB 为 `112.3 − 2 × 24.3 = 63.7 ns`，Python 为 `36.1 − 2 × 4.1 = 27.9 ns`。数据比较次数按 `n log2 n − n + 1 ≈ 1,893 万` 估算，`(63.7 − 27.9) ns × 1,893 万 ≈ 0.68 s`。
3. 两项合计约 **2.24 s**，占 10.4629 s 的 **21.4%**；若只改这两条路径，MYB 耗时可降到约 **8.22 s**，与 Python 的比值从 2.20 降到约 1.73。
4. `SET_INDEX` 与内置调用没有可分离的单项成本，未计入上述估算；实际可省时间可能更高，也可能被写入路径的成本抵消一部分。上述数字是对“单项路径降到 Python 水平”的估算，不是已经实现的优化。

## 8. 未做项与风险

- 未做函数级采样。Windows Performance Toolkit 未在本轮使用；即使使用，函数级结果会把大部分时间归到 `VM::execute`，无法区分 opcode。
- 内置调用内部的成本（`int` 解析、`split`、`str`、`append`、`join`）没有按 opcode 拆分；`CALL` 计数只能说明调用次数。
- `write` 模式的循环体替换了 baseline 的工作，净增量为负，`SET_INDEX` 的单项成本没有分离。
- 数据比较次数是按 `n log2 n − n + 1` 的公式估算，不是实测计数；比较路径的 0.68 s 依赖这个估算。
- 单机、单负载、平衡电源方案下的结果；比值不能直接外推到函数调用、字符串、浮点或 I/O 等其他模块。
- opcode 计数构建有计数开销，只用于分布统计，耗时数据全部来自正常 Release 构建。
- 全量运行中 `merge_ops` 出现 50% 以上波动；第一次重跑仍有部分档位超过 20%。判断与测量期间并行执行的分析命令有关，机器空闲后第二次重跑通过。三次记录都保留在结果目录中。

## 9. 复现

```powershell
# 1. 正常 Release 与统计构建
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64
cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON
cmake --build build/stats --parallel

# 2. 正式测量
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/<UTC时间>-<提交号>

# 3. opcode 计数
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/mergesort/mergesort.myb --stdin benchmarks/cases/mergesort/data/case11.in --expect benchmarks/cases/mergesort/data/case11.out

# 4. 三张表
python tools/attribute_performance.py benchmarks/results/<全量目录>/results.summary.json benchmarks/results/<merge_ops 重跑目录>/results.json
```

## 10. 参考

- [性能测试指南](../guides/性能测试指南.md)
- [mergesort 测试记录](../../benchmarks/cases/mergesort/GUIDE.md)
- [merge_ops 测试记录](../../benchmarks/cases/merge_ops/GUIDE.md)
- [benchmark.py](../../tools/benchmark.py)、[attribute_performance.py](../../tools/attribute_performance.py)、[opcode_stats.py](../../tools/opcode_stats.py)
- 原始数据：[全量运行摘要](../../benchmarks/results/20261203T1416-4505a94/results.summary.json)、[merge_ops 重跑](../../benchmarks/results/20261203T1424-4505a94/results.json)、[opcode 计数](../../benchmarks/results/20261203T1416-4505a94/opcode_stats/mergesort_1m.json)

## 11. 附录：第 4 步改动记录

本轮没有修改词法、语法、AST、语义检查或字节码生成；只新增了默认关闭的诊断统计能力。

| 文件 | 改动 | 说明位置 |
|---|---|---|
| [CMakeLists.txt](../../CMakeLists.txt#L17) | 新增 `MYB_OPCODE_STATS` 选项；仅在打开时定义宏 | [构建与测试](../guides/构建与测试.md)第 3 节变量表、[解释器开发指南](../guides/解释器开发指南.md)第 4.4 节 |
| [src/vm/vm.cpp](../../src/vm/vm.cpp#L14) | 宏内 opcode 计数、重置与 `execute` 结束时的 stderr 输出 | [解释器开发指南](../guides/解释器开发指南.md)第 4.4 节、本报告第 6 节 |
| [tools/opcode_stats.py](../../tools/opcode_stats.py) | 运行统计构建、校验 stdout、汇总并输出 Markdown/JSON | 本报告第 6、9 节 |
| [tools/attribute_performance.py](../../tools/attribute_performance.py) | 读取 `results.json`，输出模块、差分与规模指数三张表 | 本报告第 3–5、9 节 |
| [tests/driver/test_attribute_performance.py](../../tests/driver/test_attribute_performance.py) | 正常、缺字段、零工作量、波动超限、多文件覆盖五种情形的测试 | 本报告第 9 节复现命令 |

正常构建与 CI 不定义 `MYB_OPCODE_STATS`，因此上述计数代码不进入发布产物；统计构建只存在于 `build/stats`。

## 12. 优化实施记录（2026-12-04）

本轮在不修改用例脚本、`case.json`、输入数据、期望输出和测量阈值的前提下，优化数组下标与字节码执行路径。分支 `feat/mergesort-interpreter-optimization` 从 `dev` 的 `b58fc5a` 创建，按“数组下标 → 局部自增融合 → 标量快路径 → 条件分支化 → 分派固定开销 → 槽位访问”分步实施。每一项单独提交，提交后运行 Debug 与 Release 的 `tools/ci.ps1`，再用 Release 构建、新结果目录、10 轮测量。

实际顺序与任务优先级列表的对应关系：第 1 项 = S1；第 2 项拆成 S2a（`INC_LOCAL`/`DEC_LOCAL`）与 S2b（条件分支化）；第 3 项 = S3；第 4 项 = S4，提前到 S2b 之前，使条件融合比较直接复用整数快分支；第 5 项 = S5；第 6 项为阶段测量。S4 与第 4 项顺序不同，原因是 S2a 之后 mergesort 的普通 `COMPARE` 仍占 7.45%，先补整数比较分支可以让后续融合直接受益。

### 12.1 结果摘要

| 指标 | 优化前复测（run2） | 优化后（S5） | 变化 |
|---|---:|---:|---:|
| mergesort n=1M 中位数 | 9.5257 s | 2.6158 s | −72.5% |
| mergesort n=500k 中位数 | 4.5869 s | 1.2952 s | −71.8% |
| mergesort n=200k 中位数 | 1.7562 s | 0.5035 s | −71.3% |
| mergesort n=100k 中位数 | 0.8460 s | 0.2477 s | −70.7% |
| 1M 的 MYB/Python 完整进程比值 | 2.0615 | 0.5625 | MYB 快于 Python |
| integer_dispatch n=1M 中位数 | 0.2413 s | 0.1580 s | −34.5% |
| 1M 执行的操作码条数 | 1,166,711,464 | 778,129,424 | −33.3% |

两次优化前复测的 1M 中位数分别为 10.3074 s 与 9.5257 s（相差 7.6%，期间机器状态有变化）。逐项变化使用相邻两次运行计算；累计变化按 run2 计算。所有轮次与波动保留在对应 `results.summary.json` 中，未删除异常轮次。

### 12.2 mergesort 分步数据

数据来自各结果目录的 `results.summary.json`。每格是 MYB 中位数；状态是驱动对全部四档的判定。

| 阶段 | 提交 | n=100k | n=200k | n=500k | n=1M | 1M 波动 | 1M 相对上一步 | 状态 |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 优化前复测 1 | `b58fc5a` | 0.8337 | 1.7709 | 4.7762 | 10.3074 | 10.3% | — | inconclusive |
| 优化前复测 2 | `b58fc5a` | 0.8460 | 1.7562 | 4.5869 | 9.5257 | 30.2% | −7.6% | inconclusive |
| S1 数组下标快路径 | `84116af` | 0.7504 | 1.5497 | 4.1597 | 8.6407 | 8.4% | −9.3% | inconclusive |
| S2a 局部自增/自减融合 | `e2aeaa6` | 0.5689 | 1.1967 | 3.1440 | 7.1013 | 1.4% | −17.8% | inconclusive |
| S4 整数比较/算术快分支 | `10f9d3b` | 0.4997 | 1.0120 | 2.6546 | 5.9605 | 11.6% | −16.1% | passed |
| S2b 条件分支化 | `9bcbc1b` | 0.4153 | 0.8506 | 2.2385 | 4.7594 | 7.8% | −20.2% | passed |
| S3 延迟错误站点与缓存分派上下文 | `03a5f31` | 0.3063 | 0.6120 | 1.6031 | 3.2504 | 5.6% | −31.7% | passed |
| S5 值区指针缓存与槽位访问 | `d33fa39` | 0.2477 | 0.5035 | 1.2952 | 2.6158 | 1.1% | −19.5% | passed |

S1 与 S2a 的运行在个别小规模档位出现单轮离群（例如 S1 的 n=500k 有一轮 6.70 s，S2a 的 n=200k 有一轮 2.09 s），故整体判 inconclusive；四档中位数与相邻运行一致。其余运行的离群情况记录在对应摘要中，未剔除任何轮次。

对照 Python 同输入的 1M 中位数：优化前复测为 4.6208 s，S5 运行（`20261203T1622-d33fa39`）为 4.6506 s，跨运行基本稳定。S5 的完整进程比值为 0.5625。

### 12.2.1 峰值工作集

`results.summary.json` 的每个输入同时保存 `median_peak_working_set_bytes`，它是每轮子进程 Windows 峰值工作集的中位数。逐步数据（MB）：

| 阶段 | MYB 100k | MYB 200k | MYB 500k | MYB 1M | Python 100k | Python 200k | Python 500k | Python 1M |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 优化前复测 2 | 21.3 | 39.6 | 92.0 | 141.3 | 21.9 | 32.1 | 61.5 | 111.0 |
| S1 | 21.3 | 39.5 | 91.9 | 141.2 | 22.0 | 32.1 | 61.5 | 111.0 |
| S2a | 22.4 | 39.6 | 91.9 | 141.8 | 22.0 | 32.7 | 61.5 | 111.0 |
| S4 | 22.4 | 39.6 | 91.9 | 141.8 | 22.0 | 32.7 | 61.4 | 111.0 |
| S2b | 22.4 | 39.6 | 91.9 | 141.8 | 21.9 | 32.1 | 61.5 | 111.0 |
| S3 | 21.3 | 39.6 | 91.9 | 141.3 | 22.0 | 32.7 | 61.5 | 111.0 |
| S5 | 22.4 | 39.5 | 91.9 | 141.8 | 21.9 | 32.7 | 61.5 | 111.0 |

优化前后峰值工作集没有实质变化（1M：141.3 → 141.8 MB；100k：21.3 → 22.4 MB），差异在多轮中位数约 1–5% 的进程级噪声范围内。本轮只改分派、槽位、下标与比较/跳转路径，没有改对象表示、数组与字符串分配策略和 GC 阈值；峰值由 `nums` 与 `temp` 的 100 万元素、`split` 产生的 100 万个字符串、输入行与输出 `parts`/`join` 决定。

这是进程峰值工作集，不是存活堆大小，不能用来判断回收了多少对象。`merge_ops`（S5）1M 各模式 MYB/Python 约 29.7/55.9 MB，`compare_2m` 为 56.4/100.2 MB；`integer_dispatch` 三档均为 6.5/11.4 MB。两个用例中 MYB 与 Python 的高低方向不同，说明内存差异随负载的表示与分配策略变化，不是单一路径的固定开销。

### 12.3 merge_ops 分步数据

各模式 n=1M 的 MYB 中位数（秒）。`baseline` 每轮执行 `s += 1` 与 `i += 1`，在 S2a 之后两者都融合为一条指令，因此后续差分表的对照本身变快。

| 阶段 | baseline | add | branch | read | write | compare | call |
|---|---:|---:|---:|---:|---:|---:|---:|
| 优化前复测 2 | 0.2604 | 0.2596 | 0.2956 | 0.2862 | 0.2520 | 0.3668 | 0.3195 |
| S1 | 0.2610 | 0.2597 | 0.2986 | 0.2746 | 0.2441 | 0.3315 | 0.3172 |
| S2a | 0.1885 | 0.2069 | 0.2381 | 0.2151 | 0.1850 | 0.2571 | 0.2588 |
| S4 | 0.1545 | 0.1641 | 0.2008 | 0.1745 | 0.1612 | 0.2058 | 0.2236 |
| S2b | 0.1395 | 0.1528 | 0.1824 | 0.1640 | 0.1535 | 0.1907 | 0.2116 |
| S3 | 0.1152 | 0.1250 | 0.1468 | 0.1337 | 0.1224 | 0.1493 | 0.1786 |
| S5 | 0.1106 | 0.1133 | 0.1433 | 0.1189 | 0.1134 | 0.1297 | 0.1725 |

相对 `baseline_1m` 的差分（ns/次，工作量 100 万）：

| 阶段 | add | branch | read | write | compare | call |
|---|---:|---:|---:|---:|---:|---:|
| 优化前复测 2 | −0.7 | 35.3 | 25.9 | −8.3 | 106.4 | 59.1 |
| S1 | −1.3 | 37.6 | 13.6 | −16.9 | 70.5 | 56.1 |
| S2a | 18.4 | 49.6 | 26.6 | −3.6 | 68.6 | 70.3 |
| S4 | 9.5 | 46.2 | 19.9 | 6.6 | 51.3 | 69.1 |
| S2b | 13.3 | 42.9 | 24.5 | 14.0 | 51.2 | 72.1 |
| S3 | 9.8 | 31.5 | 18.5 | 7.2 | 34.1 | 63.4 |
| S5 | 2.8 | 32.8 | 8.3 | 2.8 | 19.1 | 61.9 |

读路径的差分从 25.9 ns 降到 8.3 ns，比较路径从 106.4 ns 降到 19.1 ns。S2a 之后 `baseline` 与 `add` 本身被融合，差分分母变快，因此 `add`、`write` 的差分不再表示单项绝对成本；判断优化效果以绝对中位数为准。`call` 差分稳定在约 60 ns，因为该模式每次迭代调用一次用户函数，调用路径未在 S1–S5 中改变。

`compare_500k` 在 S5 运行中的 MYB 中位数为 0.0737 s，低于驱动要求的 100 ms 下限，该档判 inconclusive；`compare_1m` 与 `compare_2m` 通过。这反映测量方法的下限，不是正确性失败。

### 12.4 integer_dispatch 分步数据

| 阶段 | n=1M | n=2M | n=3M | 状态 |
|---|---:|---:|---:|---|
| 优化前复测 2 | 0.2413 | 0.4683 | 0.6959 | passed |
| S1 | 0.2401 | 0.4712 | 0.6986 | inconclusive |
| S2a | 0.2452 | 0.4824 | 0.7089 | inconclusive |
| S4 | 0.1655 | 0.3178 | 0.4717 | inconclusive |
| S2b | 0.1594 | 0.3070 | 0.4502 | inconclusive |
| S3 | 0.1686 | 0.3241 | 0.4782 | inconclusive |
| S5 | 0.1580 | 0.2996 | 0.4392 | passed |

该用例的循环变量与累加变量都是全局名称，S1/S2a/S2b 不触及全局读取，变化在噪声范围内；S4 的整数比较与算术快分支、S3/S5 的分派固定开销带来主要下降。S5 的 1M 中位数为 Python 0.2168 s 的 0.7291 倍。

### 12.5 优化后的操作码分布

统计构建命令与第 6 节相同，只把输出写入本次结果目录：

```powershell
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/mergesort/mergesort.myb --stdin benchmarks/cases/mergesort/data/case11.in --expect benchmarks/cases/mergesort/data/case11.out --json benchmarks/results/20261203T1622-d33fa39/opcode_stats/mergesort_1m.json
```

| opcode | 次数 | 占比 | 优化前占比 |
|---|---:|---:|---:|
| LOAD_LOCAL | 384,298,786 | 49.39% | 39.88% |
| JUMP_IF_FALSE_COMPARE | 86,932,777 | 11.17% | —（原为 COMPARE + JUMP_FALSE + 分支物化） |
| INC_LOCAL | 81,000,000 | 10.41% | —（原为 LOAD + CONST + BINARY + STORE） |
| GET_INDEX | 77,433,126 | 9.95% | 6.64% |
| JUMP | 55,464,341 | 7.13% | 4.75% |
| SET_INDEX | 40,000,000 | 5.14% | 3.43% |
| STORE_LOCAL | 8,000,121 | 1.03% | 7.63% |
| DECL_LOCAL | 7,000,073 | 0.90% | 未进入前 13 项 |
| CALL / PRECALL | 各 7,000,008 | 各 0.90% | 未进入前 13 项 |
| CONST | 6,000,073 | 0.77% | 7.46% |
| BINARY | 5,000,055 | 0.64% | 7.37% |
| CLEAR_LOCALS / DROP | 各约 4,000,000 | 各 0.51% | 1.99%（DROP） |
| ITER_NEXT | 3,000,003 | 0.39% | 未进入前 13 项 |
| LOAD_GLOBAL | 2,000,004 | 0.26% | 未进入前 13 项 |
| 其余 7 项 | 合计 19 | 0.00% | — |
| 合计 | 778,129,424 | 100.00% | 1,166,711,464 |

`COMPARE`、`JUMP_FALSE`、`DUP`、`CHECK_BOOL` 已不在统计表中出现：条件位置的比较被融合为 `JUMP_IF_FALSE_COMPARE`，`&&` 不再物化 Bool。`STORE_LOCAL`、`CONST`、`BINARY` 的下降主要来自 `+= 1` 的融合。

### 12.6 阶段测量

按第 6 项的流程，用同一输入与测量约束拆分“只解析”“只输出”和完整脚本。脚本放在本地 `tmp/perf-stages/`，不进入版本库；测量程序使用与驱动相同的单逻辑 CPU（掩码 16384）与 `ABOVE_NORMAL_PRIORITY_CLASS`，每组预热 1 次、测量 10 轮，输入为 `data/case11.in`。

| 阶段 | 中位数 | 波动 | 包含内容 |
|---|---:|---:|---|
| 只解析 | 0.5015 s | 28.5%（一轮 0.6394 s，其余 0.496–0.507 s） | `read_line`、`split`、`len`、`int`、`append` 到 `nums`，最后输出元素个数 |
| 解析 + 输出 | 0.8507 s | 2.3% | 上述解析后执行 `str`、`append`、`join`、`print` |
| 完整 mergesort | 2.6334 s | 2.4% | 解析、归并排序、输出 |

由差值得到：输出阶段约 0.3492 s（13.3%），排序本体约 1.7827 s（67.7%），解析阶段 0.5015 s（19.0%）。排序本体仍是主要部分；解析与输出合计约 32.3%，其中包含 `read_line`/`print` 的宿主 I/O 和约 700 万次内置调用。本轮不继续修改内置与 GC，原因是这部分属于内置函数和内存管理路径，需要单独的测量与根协议检查；后续建议见 12.8。

### 12.7 每步验证与提交

| 阶段 | 提交 | 主要文件 | Debug CI | Release CI | 结果目录 |
|---|---|---|---|---|---|
| S1 | `84116af` | `src/vm/vm.cpp`、`tests/internal/vm_object_cases.cpp` | 通过 | 第二次通过 | `20261203T1530-84116af` |
| S2a | `e2aeaa6` | `instruction.hpp`、`compiler.*`、`verify.cpp`、`vm.cpp`、测试、设计文档 | 通过 | 一次通过 | `20261203T1543-e2aeaa6` |
| S4 | `10f9d3b` | `value_ops.hpp/.cpp`、`vm.cpp`、测试、设计文档 | 通过 | 第二次通过 | `20261203T1554-10f9d3b` |
| S2b | `9bcbc1b` | `instruction.hpp`、`compiler.*`、`verify.cpp`、`vm.cpp`、测试、设计文档 | 通过 | 一次通过 | `20261203T1605-9bcbc1b` |
| S3 | `03a5f31` | `vm.cpp`、`value_ops.hpp/.cpp`、测试 | 通过 | 一次通过 | `20261203T1615-03a5f31` |
| S5 | `d33fa39` | `vm.cpp`、`value_store.hpp`、设计文档 | 通过 | 一次通过 | `20261203T1622-d33fa39` |

S1 与 S4 的 Release 第一次运行只有 B01 的单个档位单轮离群（S1 为 `builtin_5000` 44.2%，S4 为 `user_5000` 55.9%），其余行均 passed；保留失败日志后整组重跑通过。其余步骤的 Debug、Release 均一次通过。Debug 运行 172 项内部测试、65 项驱动测试、17 项 CLI 测试与 504 项默认黑盒；Release 运行构建隔离核验、17 项 CLI、504 项黑盒与 B01/B02 规模增长检查。

错误语义的验证覆盖：未初始化读取、越界、类型、溢出、首错、源码范围与调用链。`+= 1`/`++`/`--` 只在词法上已初始化的局部上融合；未初始化目标、Float64 字面量、全局名称与字段/元素目标保持原序列。条件融合的比较错误仍归运算符位置，`&&` 的操作数严格 Bool 检查仍归 `&&` 运算符或条件表达式。所有快路径不分配受管对象、不触发 GC，可能分配的原路径继续使用临时根。

### 12.8 未做项与后续建议

1. 下标操作数超指令：`GET_INDEX` 与 `SET_INDEX` 合计 15.1%，每次访问前有两条 `LOAD_LOCAL`。若新增“接收槽 + 下标槽”的融合指令，可去掉约 2.34 亿条指令（30%），预计 0.4–0.6 s。需要与 `INC_LOCAL` 相同的“声明带初始化”门控，错误仍归访问位置。
2. 条件比较的操作数超指令：`JUMP_IF_FALSE_COMPARE` 占 11.2%，其两条操作数读取约占 17%。融合为“槽位对槽位”或“槽位对常量”的条件跳转可再去掉约 1.7 亿条指令，预计 0.3–0.5 s。
3. 内置与 GC：解析与输出合计 32.3%。候选为 `int` 的 ASCII 快速解析、`append` 容量足够时的直写、`split`/`join` 的缓冲复用；需要单独测量并保持根登记协议。
4. 调用路径：`PRECALL`/`CALL` 各 700 万次，占 1.8%；`call` 差分约 62 ns。可在核验器已保证配对的前提下缓存解析结果，但需要新的调用点状态与失效规则。
5. 直接线程化分派：本轮保留 `switch`，未改成标签分派。剩余固定成本约每指令 3.4 ns，直接线程化属于较大的循环重写，应单独评估与验证。

### 12.9 复现

```powershell
# 每步构建与全量检查
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64

# 每步测量：新目录，10 轮
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/<UTC时间>-<提交号>

# 操作码计数（统计构建）
cmake --build build/stats --parallel
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/mergesort/mergesort.myb --stdin benchmarks/cases/mergesort/data/case11.in --expect benchmarks/cases/mergesort/data/case11.out --json benchmarks/results/20261203T1622-d33fa39/opcode_stats/mergesort_1m.json
```

每步的完整 `results.json` 约 648 MB，测量后移到本地 `tmp/big-results/`，仓库只保留删除所有 `*_hex` 键后的 `results.summary.json`；八个结果目录已提交（两次优化前复测、S1、S2a、S4、S2b、S3、S5）。阶段脚本与测量程序在本地 `tmp/perf-stages/`，全文见 12.10。

### 12.10 附录：阶段测量脚本

`parse_only.myb`：

```myb
fn split_ws(text) {
    let parts = [];
    for (let part in split(text, " ")) {
        if (len(part) > 0) {
            append(parts, part);
        }
    }
    return parts;
}

let n = int(read_line());
let nums = [];
for (let token in split_ws(read_line())) {
    append(nums, int(token));
}
print(len(nums));
```

`parse_output.myb` 在 `parse_only.myb` 的解析部分之后追加：

```myb
let parts = [];
for (let value in nums) {
    append(parts, str(value));
}
print(join(parts, " "));
```

测量程序按单逻辑 CPU 掩码 16384、`ABOVE_NORMAL_PRIORITY_CLASS`、预热 1 次、10 轮的顺序运行三个脚本，逐字节核对输出；命令行示例：

```powershell
python tmp/perf-stages/harness.py
```

## 13. 第二轮优化记录（2026-12-04）

首轮 S1–S5 已合入 `dev`（合并提交 `7fd4aea`）。第二轮从该提交新建分支 `feat/interpreter-slot-operands`，按 S6a → S6b → S7 → S8 的顺序实施；每项单独提交并跑 Debug、Release 的 `tools/ci.ps1`，再用 Release 构建、独立结果目录、10 轮全量测量。脚本、`case.json`、输入、期望输出与测量阈值均未改动。

本轮起点用 `dev` 的 `7fd4aea` 单独构建 Release 后测量，避免跨时段漂移：全量目录 [20261204T002426-7fd4aea](../../benchmarks/results/20261204T002426-7fd4aea/results.summary.json)；同一次运行中 `merge_ops` 判 inconclusive，按首轮惯例单独重跑为 [20261204T002826-7fd4aea](../../benchmarks/results/20261204T002826-7fd4aea/results.summary.json)，差分表采用重跑数据。

### 13.1 结果摘要

| 指标 | 本轮起点（`7fd4aea`） | 第二轮完成（`cafa415`） | 变化 |
|---|---:|---:|---:|
| mergesort n=1M 中位数 | 2.6154 s | 1.9689 s | −24.7% |
| mergesort n=500k 中位数 | 1.2895 s | 1.0040 s | −22.1% |
| mergesort n=200k 中位数 | 0.5084 s | 0.3821 s | −24.8% |
| mergesort n=100k 中位数 | 0.2476 s | 0.1912 s | −22.8% |
| 1M 的 MYB/Python 完整进程比值 | 0.5652 | 0.4297 | MYB 快于 Python |
| 1M 峰值工作集 | 141.8 MB | 141.3 MB | 不变 |
| 1M 执行的操作码条数 | 778,129,424 | 408,830,744 | −47.5% |
| integer_dispatch n=1M 中位数 | 0.1566 s | 0.1591 s | 噪声范围 |
| 相对首轮报告中的 10.4629 s | — | 1.9689 s | 累计 −81.2% |

`cafa415` 是 S7 的提交，也是本轮最终代码状态；S8 尝试后回退（见 13.6），回退提交为 `53a3d42`。S8 回退后的代码与 `cafa415` 完全一致，因此最终数据沿用 S7 的结果目录。

### 13.2 mergesort 分步数据

每格是 MYB 中位数（秒），数据来自对应结果目录的 `results.summary.json`；状态是驱动对全部四档的判定。

| 阶段 | 提交 | n=100k | n=200k | n=500k | n=1M | 1M 波动 | 1M 相对上一步 | 状态 |
|---|---|---:|---:|---:|---:|---:|---:|---|
| 本轮起点 | `7fd4aea` | 0.2476 | 0.5084 | 1.2895 | 2.6154 | 2.8% | — | passed |
| S6a 局部下标读写融合 | `5565b66` | 0.2177 | 0.4362 | 1.1228 | 2.2480 | 1.4% | −14.0% | inconclusive |
| S6b 局部槽条件比较跳转 | `3a354ac` | 0.1982 | 0.3990 | 1.0258 | 2.0555 | 1.6% | −8.6% | passed |
| S7 内置调用与显示短路径 | `cafa415` | 0.1912 | 0.3821 | 1.0040 | 1.9689 | 6.0% | −4.2% | passed |
| S8 分派热状态（已回退） | `8e5894c` | 0.2030 | 0.4076 | 1.0565 | 2.1176 | 2.2% | +7.6% | 回退 |

S6a 的 n=100k 只有一轮 0.541 s，其余九轮 0.214–0.225 s，驱动据此判 inconclusive；四档中位数与相邻运行一致，未剔除轮次。S8 的同机交替复核见 13.6。

### 13.3 峰值工作集

`results.summary.json` 的每个输入保存每轮子进程 Windows 峰值工作集的中位数，单位 MB。

| 阶段 | MYB 100k | MYB 200k | MYB 500k | MYB 1M | Python 100k | Python 200k | Python 500k | Python 1M |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 本轮起点 | 22.2 | 39.6 | 91.9 | 141.8 | 21.9 | 31.3 | 61.4 | 110.9 |
| S6a | 22.2 | 39.5 | 91.9 | 141.2 | 21.9 | 32.6 | 61.4 | 110.9 |
| S6b | 21.3 | 39.5 | 92.0 | 141.2 | 21.9 | 31.3 | 61.4 | 110.9 |
| S7 | 21.3 | 39.5 | 92.0 | 141.3 | 21.9 | 32.0 | 61.4 | 110.9 |
| S8 尝试（已回退） | 21.3 | 39.6 | 92.0 | 141.3 | 21.9 | 31.3 | 61.4 | 110.9 |

峰值工作集在本轮各阶段没有实质变化：新增指令只读写已有局部槽，不分配受管对象，也没有改对象表示、数组与字符串分配策略或 GC 阈值。1M 档的 ±0.6 MB 差异属于每轮进程级噪声。

### 13.4 merge_ops 分步数据

各模式 n=1M 的 MYB 中位数（秒）。`baseline` 是驱动内置的对照模式名，不是本轮起点；它先构造 `a[i] = i` 再执行固定循环体。S7 之后 `baseline` 本身因内置调用与 `append` 短路径变快，因此后续差分与较早阶段不可直接横比。

| 阶段 | baseline | add | branch | read | write | compare | call |
|---|---:|---:|---:|---:|---:|---:|---:|
| 本轮起点（重跑） | 0.1089 | 0.1139 | 0.1427 | 0.1185 | 0.1124 | 0.1301 | 0.1741 |
| S6a | 0.1089 | 0.1130 | 0.1412 | 0.1135 | 0.1095 | 0.1270 | 0.1685 |
| S6b | 0.1050 | 0.1085 | 0.1350 | 0.1093 | 0.1044 | 0.1223 | 0.1654 |
| S7 | 0.0894 | 0.0931 | 0.1208 | 0.0951 | 0.0906 | 0.1090 | 0.1503 |

相对 `baseline_1m` 的差分（ns/次，工作量 100 万）：

| 阶段 | add | branch | read | write | compare | call |
|---|---:|---:|---:|---:|---:|---:|
| 本轮起点（重跑） | 5.0 | 33.8 | 9.6 | 3.5 | 21.2 | 65.2 |
| S6a | 4.1 | 32.3 | 4.6 | 0.6 | 18.1 | 59.6 |
| S6b | 3.5 | 30.0 | 4.3 | −0.6 | 17.3 | 60.4 |
| S7 | 3.7 | 31.4 | 5.7 | 1.2 | 19.6 | 60.9 |

读路径差分从 9.6 ns 降到 4.3 ns（S6b），call 从 65.2 ns 降到 60.9 ns（S7），与“去掉下标操作数读取、缩短内置调用”的改动一致。`compare` 模式含两个下标读，其中 `a[i+1]` 的下标是表达式，只融合了接收者之外的其余部分，差分下降幅度小于读路径。`compare_500k` 在本轮多次运行中低于 100 ms，驱动按测量下限判 inconclusive，不是正确性失败。

### 13.5 integer_dispatch 分步数据

| 阶段 | n=1M | n=2M | n=3M | 状态 |
|---|---:|---:|---:|---|
| 本轮起点 | 0.1566 | 0.2981 | 0.4389 | inconclusive |
| S6a | 0.1562 | 0.2975 | 0.4418 | inconclusive |
| S6b | 0.1592 | 0.3038 | 0.4506 | inconclusive |
| S7 | 0.1591 | 0.3036 | 0.4487 | passed |

该用例的循环变量与累加变量都是文件顶层全局名称，本轮融合只作用于函数内的已初始化局部槽，因此三档变化都在噪声范围内。起点与 S6b 的 inconclusive 来自个别轮次离群（起点 n=1M 有一轮 0.243 s；S6b n=3m 有一轮 0.600 s），中位数未被影响。

### 13.6 S8 负结果与回退

S8 尝试把分派循环的指令位置、局部区起点、操作数区起点与有效栈深缓存到局部变量，只在可能分配或触发 GC 的操作前把栈深写回帧，提交为 `8e5894c`。Debug、Release CI 均通过，但 Release 测量显示整体变慢：

| 输入 | S7（`cafa415`） | S8（`8e5894c`） | 变化 |
|---|---:|---:|---:|
| n=100k | 0.1901 s | 0.1995 s | +4.9% |
| n=200k | 0.3808 s | 0.4120 s | +8.2% |
| n=500k | 0.9924 s | 1.0427 s | +5.1% |
| n=1M | 1.9709 s | 2.0872 s | +5.9% |

上表是同一时段、同一机器上两个 Release 构建交替运行 `--case mergesort --rounds 10` 的结果；同组 Python 1M 中位数分别为 4.6066 s 与 4.6046 s，说明机器状态没有同向漂移。S8 的独立全量目录为 [20261204T005617-8e5894c](../../benchmarks/results/20261204T005617-8e5894c/results.summary.json)（1M 2.1176 s），与交替测量结论一致。

结论：把四个热字段同时放进局部变量增加了寄存器压力，循环内反而出现更多溢出访问，收益为负。已用 `53a3d42` 回退 S8；回退后的代码树与 `cafa415` 完全一致，并重新运行了 Debug、Release CI。S8 的测量目录保留作证据，交替测量数据留在本地 `tmp/ab/`，不入库。

### 13.7 第二轮后的操作码分布

统计构建：`cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON`，再运行 n=1M 的 `mergesort`：`python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/mergesort/mergesort.myb --stdin benchmarks/cases/mergesort/data/case11.in --expect benchmarks/cases/mergesort/data/case11.out --json benchmarks/results/20261204T003852-3a354ac/opcode_stats/mergesort_1m.json`。

| opcode | 次数 | 占比 | 第一轮后占比 |
|---|---:|---:|---:|
| INC_LOCAL | 81,000,000 | 19.81% | 10.41% |
| GET_INDEX_LOCAL | 77,433,126 | 18.94% | —（原为 LOAD + LOAD + GET_INDEX） |
| JUMP_IF_FALSE_COMPARE_LOCAL | 67,216,214 | 16.44% | —（原为 LOAD + LOAD + JUMP_IF_FALSE_COMPARE） |
| JUMP | 55,464,341 | 13.57% | 7.13% |
| SET_INDEX_LOCAL | 40,000,000 | 9.78% | —（原为 LOAD + LOAD + SET_INDEX） |
| JUMP_IF_FALSE_COMPARE | 19,716,563 | 4.82% | 11.17% |
| LOAD_LOCAL | 15,000,106 | 3.67% | 49.39% |
| STORE_LOCAL | 8,000,121 | 1.96% | 1.03% |
| DECL_LOCAL | 7,000,073 | 1.71% | 0.90% |
| CALL / PRECALL | 各 7,000,008 | 各 1.71% | 各 0.90% |
| CONST | 6,000,073 | 1.47% | 0.77% |
| BINARY | 5,000,055 | 1.22% | 0.64% |
| CLEAR_LOCALS | 4,000,028 | 0.98% | 0.51% |
| DROP | 4,000,002 | 0.98% | 0.51% |
| ITER_NEXT | 3,000,003 | 0.73% | 0.39% |
| LOAD_GLOBAL | 2,000,004 | 0.49% | 0.26% |
| 其余 19 项 | 合计 19 | 0.00% | — |
| 合计 | 408,830,744 | 100.00% | 778,129,424 |

合计从 778,129,424 降到 408,830,744（−47.5%）。`LOAD_LOCAL` 从 384,298,786 降到 15,000,106，说明下标与条件比较的操作数读取基本被融合指令吸收；`JUMP_IF_FALSE_COMPARE` 的剩余部分主要是 `nums[i] <= nums[j]` 这类带下标读取的数据比较，以及 `len(part) > 0` 等非槽位操作数。S7 不改指令条数，S8 已回退。

### 13.8 每步验证与提交

| 阶段 | 提交 | 主要文件 | Debug CI | Release CI | 结果目录 | 操作码合计 |
|---|---|---|---|---|---|---|
| S6a | `5565b66` | `instruction.hpp`、`compiler.*`、`verify.cpp`、`vm.cpp`、测试、设计文档 | 通过 | 通过 | [20261204T002907-5565b66](../../benchmarks/results/20261204T002907-5565b66/results.summary.json) | 543,263,172 |
| S6b | `3a354ac` | `instruction.hpp`、`program.hpp`、`compiler.cpp`、`verify.cpp`、`vm.*`、测试、设计文档 | 通过 | 通过 | [20261204T003852-3a354ac](../../benchmarks/results/20261204T003852-3a354ac/results.summary.json) | 408,830,744 |
| S7 | `cafa415` | `vm.cpp`、`display.cpp`、`array_builtins.cpp`、设计文档 | 通过 | 通过 | [20261204T004638-cafa415](../../benchmarks/results/20261204T004638-cafa415/results.summary.json) | 不变 |
| S8 | `8e5894c`（回退） | `vm.cpp`、设计文档 | 通过 | 通过 | [20261204T005617-8e5894c](../../benchmarks/results/20261204T005617-8e5894c/results.summary.json) | 不变 |
| 回退 | `53a3d42` | 撤销 S8 | 通过 | 通过 | — | 不变 |

Debug CI 运行 174 项内部测试、65 项驱动测试、17 项 CLI 测试和 504 项默认黑盒；新增 `bytecode_index_fusions`、`bytecode_condition_slots` 两个内部测试，并扩充 `bytecode_verify`、`vm_index_paths`、`vm_condition_paths`。Release CI 运行构建隔离核验、17 项 CLI、504 项黑盒和 B01/B02 规模增长检查。S6a、S6b、S7 的 Debug、Release 均一次通过；S8 回退后重跑也一次通过。

语义与错误行为的验证覆盖：新增指令的槽位必须在局部区；未初始化局部不生成站点/融合（保持 Uninitialized）；负下标、越界、索引类型错误与 String 回退沿用原消息和范围；`SET_INDEX_LOCAL` 只在普通赋值的目标位置生成，复合赋值与 `++`/`--` 保持原序列；条件槽位比较在比较运算符位置报告类型错误。新增指令不分配受管对象，可能分配的原路径继续使用临时根。

### 13.9 复现

```powershell
# 构建与全量检查（每条提交与回退后各跑一次）
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64

# 每步测量：新目录，10 轮；<UTC时间>-<提交号>
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/<UTC时间>-<提交号>

# 操作码统计（S6a、S6b）
cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON
cmake --build build/stats --parallel
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/mergesort/mergesort.myb --stdin benchmarks/cases/mergesort/data/case11.in --expect benchmarks/cases/mergesort/data/case11.out --json benchmarks/results/<结果目录>/opcode_stats/mergesort_1m.json
```

六个结果目录（本轮起点两个、S6a、S6b、S7、S8）已提交 `results.summary.json`，S6a、S6b、S8 另含 `opcode_stats/mergesort_1m.json`；完整 `results.json` 按首轮惯例移到本地 `tmp/big-results/`，不入库。
