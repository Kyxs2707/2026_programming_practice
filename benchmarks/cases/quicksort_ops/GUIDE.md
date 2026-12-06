# quicksort_ops 测试记录

## 1. 用例信息

- 模块：`objects_arrays`（Array 构造、下标读、下标写、比较、交换与函数调用）。
- 负载：读取 `mode` 与 `n`，在函数内构造 `a[i] = i`，再执行该模式的单一循环体，输出一个整数。
- 测量规模：七个模式均为 n=2,000,000。
- 比较目标：同语言内“模式相对 baseline 的增量成本”，用于拆分快速排序的单项成本。
- `add` 与 `branch` 已由 `merge_ops` 覆盖；本用例只保留快速排序特有的读、写、比较、交换、平凡调用与递归调用。

## 2. 模式与期望值

| mode | 循环体 | 期望输出 | 工作量口径 |
|---|---|---|---:|
| baseline | `s += 1` | n | n |
| read | `s += a[i]` | n(n−1)/2 | n |
| write | `a[i] = i`，循环后读取 `a[n-1]` | n−1 | n |
| compare | `if (a[i] <= a[i+1]) { s += 1; }` | n | n |
| swap | 交换 `a[i]` 与 `a[n-1-i]`，循环 `n//2` 次，输出 `a[0]` | n−1 | n/2 次交换 |
| call | `s += inc(i)`，`inc` 返回 1 | n | n |
| recur | `s += rec(8)`，`rec` 递归 8 层 | 8n | 8n 次调用 |

`compare` 为 n+1 个元素。`n=0/1/2` 的边界与非法 mode、负数 n、非数字 n 由 `case.json` 覆盖。期望值来自闭式公式，不取自被测脚本。

## 3. 正确性结果

`quicksort_ops: passed`：startup、七个测量输入、八个边界输入全部逐字节一致；三个非法输入两种语言都非零退出。

变异检验：临时把边界 `swap_2` 的期望输出由 `1` 改为 `2`，驱动报 `quicksort_ops boundary swap_2 myb: stdout does not match expected output`；恢复后重新通过。

## 4. 测量环境与命令

- 机器、构建与 Python 同 [quicksort 测试记录](../quicksort/GUIDE.md)：Windows 11 `10.0.26300`，AMD64 Family 25 Model 117 Stepping 2，16 个逻辑 CPU，32 GB；Release `build/release/myb.exe`，提交 `546d297`；Python 3.12.12。
- 测量控制：单逻辑 CPU（掩码 16384）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort_ops --rounds 10 --output benchmarks/results/20261205T152459-0caae1e
```

- 用例状态：`passed`。此前一次试跑因 `read_2m` Python 波动 22.7%、`write_2m` MYB 波动 21.6% 判 `inconclusive`，本记录采用通过的复跑；失败记录 [20261205T152049-546d297](../../results/20261205T152049-546d297/results.json) 继续保留。

## 5. 实测结果

数据来自 [results.json](../../results/20261205T152459-0caae1e/results.json)。

| 模式 | MYB 中位数 | 波动 MYB | Python 中位数 | 波动 Python | MYB 增量 ns/次 | Python 增量 ns/次 |
|---|---:|---:|---:|---:|---:|---:|
| baseline_2m | 0.1716 s | 5.96% | 0.2687 s | 16.12% | — | — |
| read_2m | 0.1802 s | 12.23% | 0.2757 s | 3.26% | 4.28 | 3.51 |
| write_2m | 0.1694 s | 7.08% | 0.2232 s | 10.23% | −1.10 | −22.78 |
| compare_2m | 0.2065 s | 4.57% | 0.3411 s | 3.96% | 17.41 | 36.19 |
| swap_2m | 0.2228 s | 5.33% | 0.2778 s | 5.60% | 25.59 | 4.57 |
| call_2m | 0.2924 s | 6.19% | 0.2846 s | 9.35% | 60.37 | 7.95 |
| recur_2m | 1.6558 s | 4.43% | 0.6618 s | 6.72% | 92.76 | 24.57 |

- `recur` 的增量按每次递归调用折算（每轮外层迭代 8 次调用）；其余模式按每次外层迭代折算。
- `write` 与 baseline 替换了相同位置的 `s += 1`，增量可为负，不能当作单项写入成本的绝对值；`swap` 每轮迭代执行一次交换。
- 启动对照中位数：MYB 0.0132 s，Python 0.0281 s。
- 峰值工作集：MYB 55.8 MB，Python 99.6 MB（各模式一致）。

## 6. 结论与原始数据

- 用例状态 `passed`：七个输入均完成 10 轮，中位数不低于 100 ms，波动不超过 20%。
- `read`、`compare`、`swap`、`call`、`recur` 的 MYB/Python 增量可直接比较；`write` 的增量为负，不能当作单项写入成本的绝对值。
- 原始数据：[results.json](../../results/20261205T152459-0caae1e/results.json)；复现命令见第 4 节。

## 7. 后续分析

差分结果、规模指数与 opcode 分布的跨用例分析见 [MYB 快速排序性能归因报告](../../../docs/reports/MYB快速排序性能归因报告.md)。

## 8. 优化后复测（2026-12-06）

融合交换与递归路径优化后，同一用例再测一轮：

| 模式 | 初始 MYB | 优化后 MYB | 变化 |
|---|---:|---:|---:|
| swap_2m | 0.2228 s | 0.2050 s | −8.0% |
| call_2m | 0.2924 s | 0.2524 s | −13.7% |
| recur_2m | 1.6558 s | 1.2273 s | −25.9% |

- 用例状态 `passed`；七个输入均完成 10 轮，中位数与波动满足阈值。
- 原始数据：[results.json](../../results/20261206T005233-2460618-quicksort_ops-recur6/results.json)。
