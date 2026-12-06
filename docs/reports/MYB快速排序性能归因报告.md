# MYB 快速排序性能归因报告

> 2026-12-05：基于 quicksort 初始测量、quicksort_ops 差分微基准与 opcode 统计的归因，并记录同日的两轮优化尝试。

## 1. 结论摘要

- **总体**：n=1,000,000 时 MYB 快速排序 2.4293 s，Python 3.6189 s，完整进程比值 **0.6713**；三档输入 MYB 均快于 Python。
- **规模**：扣除启动后，200k→500k 的规模指数 α 为 1.1035，500k→1M 为 0.9892，全程 1.0543；没有接近 2.0 的平方退化。
- **指令分布**：n=1M 共执行 539,863,513 条指令。下标读写 26.1%，局部槽读写 20.8%，控制转移 23.0%，块级局部的声明与清理 15.9%。
- **候选优化点**（按 quicksort 总时间排序，均未实施）：
  1. **swap 路径**：`SET_INDEX_LOCAL` 51,032,354 次约合 2,552 万次交换；差分 MYB 25.59 ns、Python 4.57 ns。把差距压到一半约 **0.25–0.27 s**；交换分支的 `let t` 与内层扫描循环体的块退出清理和它大量重叠，两项收益不能直接相加。
  2. **下标比较与分支**：`JUMP_IF_FALSE_COMPARE` 39,395,570 次，每次前置 `GET_INDEX_LOCAL` 与 `LOAD_LOCAL`；融合上限约 **0.35 s**。
  3. **块级局部声明/清理**：`DECL_LOCAL` 31,518,514 次 + `CLEAR_LOCALS` 54,366,442 次，15.9% 指令；与 swap 的 `let t`、内层循环体退出清理重叠，现有 opcode 计数无法精确拆分，需先按源码区间统计。
  4. **用户调用/返回**：1,333,854 次 `RETURN`；每次调用 92.8 ns、Python 24.6 ns，总上限约 **0.09 s**；若以 `calls_frames` 模块为目标可提前。
  5. **循环回边 `JUMP`**：55,006,759 次，占 10.2%；上限约 **0.09–0.14 s**。
- **按单项差距排序**：swap 5.6 倍、call 7.6 倍、recur 3.8 倍最突出，read/compare 已不落后。swap 同时是“单项差距大 + 绝对次数多”的交点；call/recur 单次差距更大，但 quicksort 中用户调用只有 133 万次，总时间收益有限。
- **2026-12-06 优化结果**：融合交换与递归入口优化后，quicksort n=1M 从 2.4293 s 降到 2.0049 s（−17.5%）；swap_2m −8.0%，call_2m −13.7%，recur_2m −25.9%。详见第 10 节。
- **上限估算**：按 4.5 ns/指令平均成本，swap 全差距上限约 0.54 s，比较融合约 0.35 s；块级局部清理的独立收益待拆分后估算。

## 2. 测量环境与命令

| 项目 | 值 |
|---|---|
| 机器 | Windows 11 `10.0.26300`，AMD64 Family 25 Model 117 Stepping 2，16 个逻辑 CPU，32 GB |
| 构建 | Release `build/release/myb.exe`，提交 `0280255`（解释器源码与 `792b2c0` 相同） |
| 对照 | UCRT64 Python 3.12.12 |
| 控制 | 单逻辑 CPU（掩码 16384，即 CPU 14）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复 |
| 轮次 | 每个输入预热 1 次，两种语言交替 10 轮 |

正式测量：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort --rounds 10 --output benchmarks/results/20261205T150139-0280255
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort_ops --rounds 10 --output benchmarks/results/20261205T152459-0caae1e
```

- quicksort 结果：[results.summary.json](../../benchmarks/results/20261205T150139-0280255/results.summary.json)。
- quicksort_ops 结果：[results.json](../../benchmarks/results/20261205T152459-0caae1e/results.json)，用例状态 `passed`。此前一次试跑因两个档位波动超过 20% 判 `inconclusive`，失败记录 [20261205T152049-546d297](../../benchmarks/results/20261205T152049-546d297/results.json) 保留；本报告采用通过的复跑。
- opcode 计数：[quicksort_1m.json](../../benchmarks/results/20261205T150139-0280255/opcode_stats/quicksort_1m.json)。

## 3. 第 1 步：模块对比

数据来自 quicksort 的 [results.summary.json](../../benchmarks/results/20261205T150139-0280255/results.summary.json)。“扣除启动后比值”= (MYB 中位数 − MYB 启动对照) / (Python 中位数 − Python 启动对照)。

| 输入 | 工作量 | MYB 中位数 | Python 中位数 | 比值 | 扣除启动后比值 | MYB 纳秒/元素 | Python 纳秒/元素 |
|---|---:|---:|---:|---:|---:|---:|---:|
| n_200k | 200,000 | 0.4581 s | 0.6305 s | 0.7265 | 0.7410 | 2,290.4 | 3,152.6 |
| n_500k | 500,000 | 1.2316 s | 1.7346 s | 0.7100 | 0.7148 | 2,463.2 | 3,469.3 |
| n_1m | 1,000,000 | 2.4293 s | 3.6189 s | 0.6713 | 0.6732 | 2,429.3 | 3,618.9 |

启动对照中位数：MYB 0.0157 s，Python 0.0336 s。

与已有 [mergesort 记录](../../benchmarks/cases/mergesort/GUIDE.md) 的 n=1M 对比（不同日期、同一解释器源码形态，只比较模式）：

| 用例 | MYB 中位数 | Python 中位数 | 比值 | MYB 纳秒/元素 | Python 纳秒/元素 |
|---|---:|---:|---:|---:|---:|
| mergesort | 1.9689 s | 4.5822 s | 0.4297 | 1,968.9 | 4,582.2 |
| quicksort | 2.4293 s | 3.6189 s | 0.6713 | 2,429.3 | 3,618.9 |

观测：

1. MYB 快速排序每元素耗时比 mergesort 高约 23%，而 Python 快速排序每元素耗时比 mergesort 低约 21%。两者使用不同算法与不同记录，不能直接当作同一通过条件，但说明 MYB 在随机下标、交换和循环体局部声明上的相对成本更高。
2. CPU 中位数与完整进程耗时接近（n=1M：MYB 2.4063 s 对 2.4293 s），本负载以计算为主。
3. `integer_dispatch` 的 MYB/Python 比值在 1.08–1.15，分派与 Int64 算术不是本用例差异的主要来源；差异集中在数组访问、局部槽与控制转移。

## 4. 第 2 步：差分操作

[quicksort_ops](../../benchmarks/cases/quicksort_ops/case.json) 在同一函数内先构造 `a[i] = i`，再执行一个模式的循环体；构造开销在两种语言、所有模式中相同，差分时互相抵消。成本 =（该模式中位数 − `baseline_2m` 中位数）/ 工作量。`recur` 每轮外层迭代调用 8 次，表中增量已按每次调用折算。

数据来自 [20261205T152459-0caae1e/results.json](../../benchmarks/results/20261205T152459-0caae1e/results.json)。

| 模式 | 循环体相对 baseline 的差异 | MYB 纳秒/次 | Python 纳秒/次 |
|---|---|---:|---:|
| read | 增加 `a[i]` 下标读 | 4.28 | 3.51 |
| write | 删除 `s += 1`，增加 `a[i] = i` 与末尾读取 | −1.10 | −22.78 |
| compare | 增加 `a[i] <= a[i+1]` 与分支 | 17.41 | 36.19 |
| swap | 增加一次两元素交换（2 读 + 2 写 + 临时变量） | 25.59 | 4.57 |
| call | 增加一次用户函数 `inc(i)` 调用 | 60.37 | 7.95 |
| recur | 增加一次 8 层递归调用（折算到每次调用） | 92.76 | 24.57 |

观测：

1. `read` 的 MYB 与 Python 增量接近（4.28 对 3.51 ns），说明现有 `GET_INDEX_LOCAL` 快路径已经把单次数组读压到与 Python 列表索引相近的水平。
2. `compare` 的 MYB 增量 17.41 ns，低于 Python 的 36.19 ns；这部分不是当前的相对劣势。
3. `swap` 的 MYB 增量 25.59 ns/次，Python 为 4.57 ns/次；MYB 的两次读、两次写和临时局部合在一起约为 Python 的 5.6 倍。差分里也包含 `let t` 的局部建立与块结束清理。
4. `call` 的 MYB 增量 60.37 ns，Python 7.95 ns；`recur` 每次调用 92.76 ns 对 24.57 ns，约 3.8 倍。递归调用是四个可测项中相对差距最大的。
5. `write` 的增量为负，因为该模式删除了 baseline 的 `s += 1`，只能说明“数组写 + 更少算术”的净差，不能当作单项写入成本的绝对值。

## 5. 第 3 步：规模指数

`α = ln(t2 / t1) / ln(n2 / n1)`，`t` 取扣除启动对照后的中位数。

| 区间 | MYB α | Python α | 差值 |
|---|---:|---:|---:|
| 200,000→500,000 | 1.1035 | 1.1429 | −0.0394 |
| 500,000→1,000,000 | 0.9892 | 1.0757 | −0.0865 |
| 200,000→1,000,000（总） | 1.0543 | 1.1139 | −0.0596 |

观测：

1. 理论 `n log n` 在 200k→1M 区间约 1.13；MYB 总指数 1.0543、Python 1.1139，两者都在该量级，没有出现接近 2.0 的平方路径。
2. 500k→1M 的 MYB α 为 0.9892，低于 Python 的 1.0757；MYB 在该区间的固定开销占比更高，规模增大时被摊薄。
3. 三个区间都没有出现随规模上升的额外退化，快速排序的随机基准没有带来平方级路径。

## 6. 第 4 步：opcode 分布与代码位置

统计构建：

```powershell
cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON
cmake --build build/stats --parallel
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/quicksort/quicksort.myb --stdin benchmarks/cases/quicksort/data/n_1m.in --expect benchmarks/cases/quicksort/data/n_1m.out --json benchmarks/results/20261205T150139-0280255/opcode_stats/quicksort_1m.json
```

n=1,000,000 的分布（前 15 项）：

| opcode | 次数 | 占比 |
|---|---:|---:|
| GET_INDEX_LOCAL | 90,094,850 | 16.69% |
| LOAD_LOCAL | 79,916,419 | 14.80% |
| JUMP | 55,006,759 | 10.19% |
| CLEAR_LOCALS | 54,366,442 | 10.07% |
| SET_INDEX_LOCAL | 51,032,354 | 9.45% |
| JUMP_IF_FALSE_COMPARE | 39,395,570 | 7.30% |
| STORE_LOCAL | 32,185,440 | 5.96% |
| DECL_LOCAL | 31,518,514 | 5.84% |
| JUMP_IF_FALSE_COMPARE_LOCAL | 28,184,116 | 5.22% |
| INC_LOCAL | 25,941,664 | 4.81% |
| DEC_LOCAL | 12,211,999 | 2.26% |
| BINARY | 8,670,039 | 1.61% |
| CONST | 8,336,193 | 1.54% |
| CALL | 6,333,860 | 1.17% |
| PRECALL | 6,333,860 | 1.17% |
| 其余 11 项 | 10,335,434 | 1.91% |
| 合计 | 539,863,513 | 100.00% |

按类别汇总：

| 类别 | 指令数 | 占比 |
|---|---:|---:|
| 数组下标读写（GET_INDEX_LOCAL + SET_INDEX_LOCAL） | 141,127,204 | 26.14% |
| 控制转移（JUMP + 两种比较跳转 + JUMP_FALSE） | 123,920,298 | 22.95% |
| 局部槽读写（LOAD_LOCAL + STORE_LOCAL） | 112,101,859 | 20.76% |
| 块级局部生命周期（DECL_LOCAL + CLEAR_LOCALS） | 85,884,956 | 15.91% |
| 自增/自减（INC_LOCAL + DEC_LOCAL） | 38,153,663 | 7.07% |
| 调用（CALL + PRECALL + RETURN） | 14,001,574 | 2.59% |

代码位置：

| opcode | 分派位置 | 语义实现 | 生成位置 |
|---|---|---|---|
| GET_INDEX_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L610) | 数组 + Int64 快路径，越界回退 `SequenceOps::get_index` | [compiler.cpp](../../src/bytecode/compiler.cpp#L380) |
| SET_INDEX_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L692) | 数组 + Int64 快路径，越界回退 `SequenceOps::set_index` | [compiler.cpp](../../src/bytecode/compiler.cpp#L425) |
| JUMP_IF_FALSE_COMPARE | [vm.cpp](../../src/vm/vm.cpp#L760) | 操作数栈上的两个值比较，假时跳转 | [compiler.cpp](../../src/bytecode/compiler.cpp#L529) |
| JUMP_IF_FALSE_COMPARE_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L783) | 两个已初始化局部比较，假时跳转 | [compiler.cpp](../../src/bytecode/compiler.cpp#L521) |
| CLEAR_LOCALS | [vm.cpp](../../src/vm/vm.cpp#L438) | `ValueStore::clear` 逐槽写 Null 与 Dormant | [compiler.cpp](../../src/bytecode/compiler.cpp#L147)、[BlockStmt](../../src/bytecode/compiler.cpp#L504) |
| DECL_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L391) | 槽位置为 Uninitialized | [compiler.cpp](../../src/bytecode/compiler.cpp#L407) |
| JUMP | [vm.cpp](../../src/vm/vm.cpp#L745) | 无条件设置 `next_ip` | 循环回边与 `if` 合并 |
| INC_LOCAL / DEC_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L716) | 已初始化局部 Int64 加/减 1 | [compiler.cpp](../../src/bytecode/compiler.cpp#L273)、[复合赋值](../../src/bytecode/compiler.cpp#L457) |
| CALL / PRECALL / RETURN | [vm.cpp](../../src/vm/vm.cpp#L806) | `prepare_call`、`return_to_caller` 建帧与退帧 | [compiler.cpp](../../src/bytecode/compiler.cpp#L350) |
| LOAD_LOCAL / STORE_LOCAL | [vm.cpp](../../src/vm/vm.cpp#L401) | 局部槽读取/写入 | 绑定布局与编译器 |

观测：

1. 下标读写仍是最大类别（26.1%），其中 `SET_INDEX_LOCAL` 51,032,354 次，按每次交换两次写入估算约 2,552 万次交换。`GET_INDEX_LOCAL`/`SET_INDEX_LOCAL` 已有数组 + Int64 快路径，`read` 差分已接近 Python，但 `swap` 差分仍是 Python 的 5.6 倍。
2. 控制转移占 23.0%。`JUMP_IF_FALSE_COMPARE` 39,395,570 次对应划分循环中的 `nums[idx] < key` 与 `nums[idx] > key`；由于一侧是下标表达式、另一侧是局部变量，没有走 `JUMP_IF_FALSE_COMPARE_LOCAL`，每次前面仍有 `GET_INDEX_LOCAL` 与 `LOAD_LOCAL`。
3. 块级局部生命周期占 15.9%，是本次最意外的类别。`quick_sort` 在循环体内声明 `let key_idx`、`let key`、`let l`、`let r`、`let idx`、`let t` 等；每次迭代都执行 `DECL_LOCAL`，块退出执行 `CLEAR_LOCALS`。内层扫描循环的块区间包含嵌套的 `let t`，所以每次扫描迭代退出也会清理整个区间；`CLEAR_LOCALS` 次数高于 `DECL_LOCAL`。
4. `JUMP` 55,006,759 次占 10.2%，主要来自循环回边与 `if` 分支后的合并跳转；当前 `while` 每轮执行一次无条件回边。
5. 用户函数调用 1,333,854 次（`RETURN` 计数）；`CALL`/`PRECALL` 各 6,333,860 次，包含 `int`、`str`、`append`、`join`、`split`、`next_rand` 等。用户调用与递归调用的单次成本差距明显，但调用次数少，在 quicksort 总时间中的占比有限。
6. 每条指令的平均墙钟成本为 2.4293 s / 539,863,513 ≈ 4.5 ns；该平均值只用于量级估算，不代表单条指令的真实成本。

## 7. 可优化点与收益估算

以下均为候选排序。按总时间，swap 是唯一次数多且单项差距大的路径；按单项差距，call 7.6 倍、swap 5.6 倍、recur 3.8 倍最突出。第 9 节记录了两轮尝试，两项均保留。收益估算使用“指令占比 × 4.5 ns/指令”的上限口径，实际收益应低于上限。

| 候选 | 数据依据 | 上限估算 | 风险 |
|---|---|---:|---|
| swap 路径 | `SET_INDEX_LOCAL` 51.0M 约合 2,552 万次交换；差分 25.59 ns 对 4.57 ns（5.6 倍） | 全差距约 **0.54 s**；压到一半约 0.25–0.27 s，融合交换后按实测 | 需识别交换模式或新增融合指令；保持右值、下标求值顺序与错误位置 |
| 下标比较与分支融合 | `JUMP_IF_FALSE_COMPARE` 39.4M 次，每次前置 `GET_INDEX_LOCAL` + `LOAD_LOCAL` | 去掉 2 条/次 = 78.8M 条，上限 **0.35 s**；融合指令自身有成本，净收益估计 0.15–0.30 s | 新 opcode/站点表、核验器与回退路径；错误位置需保持 |
| 块级局部声明/清理 | `DECL_LOCAL` 31.5M + `CLEAR_LOCALS` 54.4M，15.9% 指令；内层扫描循环每次退出都会清理包含嵌套 `let t` 的块区间 | 与 swap 临时变量重叠，现有计数无法精确拆分；需先按源码区间统计 | 循环退出、break/return 与 GC 根扫描；可能延长对象存活 |
| 用户调用/返回路径 | 1.33M 次用户调用；每次 92.8 ns，Python 24.6 ns，差 68.2 ns | 全差距约 **0.09 s**；每次省 40–70 ns 约 0.05–0.09 s | 需保持 GC 根、调用栈诊断与参数交接 |
| 循环回边跳转 | `JUMP` 55.0M 次，10.2% 指令；每轮一次无条件回边 | 若旋转循环并新增条件真跳转，去掉约 20–30M 条，约 **0.09–0.14 s** | 编译器控制流改造，continue/break 目标需重算 |
| 内置调用 | 6.33M 次 `CALL`/`PRECALL`；`call` 差分 60.4 ns 对 8.0 ns | 未单独测量各内置，暂不估算 | S7 已做过内置调用与显示短路径；继续特化会增加维护面 |
| 数组下标单条成本 | 141.1M 次，26.1% 指令；`read` 差分 4.28 对 3.51 ns | 已接近 Python，继续压缩空间有限 | 快路径已存在，收益低 |

建议顺序（由人决定是否实施）：

1. **先做 swap 路径**：单项差距 5.6 倍、约 2,552 万次，且与块级局部清理大量重叠；一次处理可同时覆盖“交换慢”和“`let t` 清理多”两项。可先尝试编译器识别 `t = a[i]; a[i] = a[j]; a[j] = t` 并生成融合交换，或先把块内临时局部改为无 DECL/CLEAR 的临时槽。
2. **再做下标比较融合**：39.4M 次比较的指令序列固定，改动局限在编译器条件生成、VM 分派与核验器，便于逐步测量。
3. **调用路径按目标决定**：若下一步要提升 `calls_frames` 模块，放在 swap 之后；若只看 quicksort 总时间，其 0.09 s 上限排在比较融合之后。
4. **最后评估循环旋转与内置调用**：前者需要控制流改造，后者缺少逐内置差分数据。

## 8. 未做项与风险

- 未做函数级采样；opcode 计数只说明执行次数，不代表单条指令耗时。
- quicksort_ops 首次试跑因 `read_2m` Python 波动 22.7%、`write_2m` MYB 波动 21.6% 判 `inconclusive`；通过的复跑用于本报告。`write` 的负增量不能作为单项写入成本。
- `recur` 模式是固定 8 层的合成调用，只用于比较单次调用成本；quicksort 的实际递归深度为 O(log n)，调用次数与合成负载不同。
- 与 mergesort 的跨用例对比来自不同日期、不同输入与不同算法，只比较每元素耗时的模式，不能当作同一通过条件。
- 收益估算按平均 4.5 ns/指令计算，是上限；实际受缓存、分支预测、内存分配与 GC 影响。
- 本轮先后实现 swap 融合、调用入口清理与递归帧优化；下标比较融合、循环旋转、内置调用未实施。

## 9. 优化尝试记录（2026-12-05）

按 swap、call 两个方向各提交一次，每次先用 Release 构建跑正确性门，再做 10 轮测量。

| 尝试 | 提交 | 改动 | quicksort n=1M | swap_2m | call_2m | recur_2m | 结果 |
|---|---|---|---:|---:|---:|---:|---|
| 初始 | `0280255` | — | 2.4293 s | 0.2228 s | 0.2924 s | 1.6558 s | 初始对照 |
| swap | `b12d32f` | `CLEAR_LOCALS` 只重置状态 | 2.2725 s（−6.46%） | 0.2218 s（−0.45%） | 0.2954 s | 1.6744 s | quicksort passed；整体改善，swap 单项无显著变化 |
| call | `14b1fd6` | 返回时跳过子帧清理 | 2.1165 s（比上档 −6.86%） | 0.2228 s | 0.2826 s（−3.35%） | 1.5056 s（−9.07%） | passed；call 与 recur 同时改善 |
| 最终 | `14b1fd6` | 保留 swap 与 call 两项 | 2.1279 s（比初始 −12.41%） | 0.2235 s | 0.2826 s | 1.5096 s | 保留 |

说明：

1. **swap 尝试只完成了一部分**：`quicksort_ops` 的 swap 档从 0.2228 s 到 0.2218 s（−0.45%），在波动范围内；quicksort 总时间下降 6.46%，收益来自 `CLEAR_LOCALS` 的块级清理，而不是交换的两次读两次写。交换本身的融合尚未实现。
2. **call 尝试收益最大**：call 档 −3.35%，recur 档 −9.07%，quicksort 比 swap 档再降 6.86%。最终源码保留这一项。
3. **最终结果**：n=1M 2.4293 s → 2.1279 s（−12.41%）；200k 0.4581 s → 0.4030 s；500k 1.2316 s → 1.0742 s。最终复测在 `022c8aa` 上运行，代码树与 `14b1fd6` 相同。峰值工作集与优化前基本一致（1M 约 136 MB）。
4. **验证**：两轮的 quicksort/quicksort_ops 正确性门均通过；最终 Debug、Release `ci.ps1` 均通过，Release 的 B01/B02 性能回归通过。

数据：

- swap：[quicksort 摘要](../../benchmarks/results/20261205T153935-b12d32f-quicksort/results.summary.json)、[quicksort_ops](../../benchmarks/results/20261205T153935-b12d32f-quicksort_ops/results.json)
- call：[quicksort 摘要](../../benchmarks/results/20261205T154346-14b1fd6-quicksort/results.summary.json)、[quicksort_ops](../../benchmarks/results/20261205T154346-14b1fd6-quicksort_ops/results.json)
- 最终：[quicksort 摘要](../../benchmarks/results/20261206T001559-022c8aa-quicksort-final/results.summary.json)、[quicksort_ops](../../benchmarks/results/20261206T001559-022c8aa-quicksort_ops-final/results.json)

## 10. 融合交换与递归路径优化（2026-12-06）

### 10.1 swap：SWAP_INDEX_LOCAL

编译器在块语句中识别相邻的：

```text
let t = a[i];
a[i] = a[j];
a[j] = t;
```

保留 `let t = a[i]`，把后两条赋值替换为一条 `SWAP_INDEX_LOCAL`。快速路径在接收者为 Array、两个下标为 Int64 且都在界内时直接交换两个元素；慢路径按原顺序执行“读 a[j]、写 a[i]、写 a[j]”，三个错误位置分别取原语句的范围。提交 `be01a80`。

- `swap_2m`：0.2228 s → 0.2105 s，下降 5.5%；
- quicksort 1M：2.1279 s → 1.9633 s，比此前的 swap+call 状态下降 7.7%，比初始 2.4293 s 下降 19.2%；
- 每次交换从“两读、两写、临时变量、块清理”降为一次融合交换；`let t` 本身仍保留。

### 10.2 recur：调用帧与入口

递归方向分成四个独立提交：

| 提交 | 改动 | 结果 |
|---|---|---|
| `bcc39ef` | 子帧只清理局部区；`RETURN` 去掉临时根 | recur 1.4547 s（A/B 上一版 1.4724 s） |
| `761e884` | 容量准备后在帧表尾部就位构造，去掉临时 Frame 复制 | recur 1.3804 s |
| `a342dbd` | 跳过父帧实参槽清理；sp 以下不再参与根扫描 | recur 1.3557 s |
| `2460618` | 容量已满足时跳过 `store_.ensure`/`ensure_frames` 调用，内联局部清理 | recur **1.2273 s** |

中间还尝试过“按单元变化选择性刷新 CALL/RETURN 借用”（`3f5a8ea`），实测 recur 1.5555 s，比上一版慢，已由 `f502972` 回退。

- `call_2m`：0.2924 s → 0.2524 s，下降 13.7%；
- `recur_2m`：1.6558 s → 1.2273 s，下降 25.9%，每次调用约 93 ns → 66 ns；
- quicksort 1M 最终通过记录 2.0049 s，比此前的 2.1279 s 下降 5.8%；同代码另两次中位数为 1.9530 s 和 1.9966 s，处于运行波动范围。

### 10.3 两阶段汇总

| 阶段 | 提交 | quicksort 1M | swap_2m | call_2m | recur_2m |
|---|---|---:|---:|---:|---:|
| 初始 | `0280255` | 2.4293 s | 0.2228 s | 0.2924 s | 1.6558 s |
| swap 融合 | `be01a80` | 1.9633 s | 0.2105 s | 0.2796 s | 1.4583 s |
| recur 收尾 | `2460618` | 2.0049 s | 0.2050 s | 0.2524 s | 1.2273 s |
| 相对初始 | — | −17.5% | −8.0% | −13.7% | −25.9% |

验证：Debug、Release `ci.ps1` 均通过；`quicksort` 与 `quicksort_ops` 正确性门通过；Release 的 B01/B02 性能回归通过。

数据：

- swap 融合：[quicksort 摘要](../../benchmarks/results/20261206T003101-be01a80-quicksort-swap2/results.summary.json)、[quicksort_ops](../../benchmarks/results/20261206T003101-be01a80-quicksort_ops-swap2/results.json)
- recur 收尾：[quicksort 摘要](../../benchmarks/results/20261206T005746-2460618-quicksort-final3/results.summary.json)、[quicksort_ops](../../benchmarks/results/20261206T005233-2460618-quicksort_ops-recur6/results.json)

## 11. 复现

```powershell
# 1. 构建与统计构建
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64
cmake -S . -B build/stats -G Ninja -DCMAKE_BUILD_TYPE=Release -DMYB_OPCODE_STATS=ON
cmake --build build/stats --parallel

# 2. 初始测量
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort --rounds 10 --output benchmarks/results/20261205T150139-0280255

# 3. 差分微基准
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort_ops --rounds 10 --output benchmarks/results/20261205T152459-0caae1e

# 4. opcode 计数
python tools/opcode_stats.py --myb build/stats/myb.exe --script benchmarks/cases/quicksort/quicksort.myb --stdin benchmarks/cases/quicksort/data/n_1m.in --expect benchmarks/cases/quicksort/data/n_1m.out --json benchmarks/results/20261205T150139-0280255/opcode_stats/quicksort_1m.json
```

规模指数由 quicksort 三档扣除启动后的中位数按 `ln(t2/t1)/ln(n2/n1)` 计算。

## 12. 参考

- [性能测试指南](../guides/性能测试指南.md)
- [quicksort 测试记录](../../benchmarks/cases/quicksort/GUIDE.md)
- [quicksort_ops 测试记录](../../benchmarks/cases/quicksort_ops/GUIDE.md)
- [mergesort 测试记录](../../benchmarks/cases/mergesort/GUIDE.md)
- [MYB 归并排序性能归因报告](MYB归并排序性能归因报告.md)
- [benchmark.py](../../tools/benchmark.py)、[opcode_stats.py](../../tools/opcode_stats.py)
