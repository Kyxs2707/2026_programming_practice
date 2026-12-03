# MYB 归并排序性能归因报告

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
