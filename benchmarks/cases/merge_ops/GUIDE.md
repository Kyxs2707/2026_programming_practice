# merge_ops 测试记录

## 1. 用例信息

- 模块：`objects_arrays`（Array 构造、下标读、下标写、比较、分支与函数调用）。
- 负载：读取 `mode` 与 `n`，在函数内构造 `a[i] = i`，再执行该模式的单一循环体，输出一个整数。
- 测量规模：七个模式均为 n=1,000,000；`compare` 另加 500,000 与 2,000,000 两档。
- 比较目标：同语言内“模式相对 baseline 的增量成本”，用于拆分归并排序的单项成本。

## 2. 模式与期望值

| mode | 循环体 | 期望输出 |
|---|---|---:|
| baseline | `s += 1` | n |
| add | `s += i` | n(n−1)/2 |
| branch | `if (i % 2 == 0) { s += 1; }` | ceil(n/2) |
| read | `s += a[i]` | n(n−1)/2 |
| write | `a[i] = i`，循环后输出 `a[n-1]` | n−1 |
| compare | `if (a[i] <= a[i+1]) { s += 1; }` | n |
| call | `s += inc(i)`，`inc` 返回 1 | n |

所有模式先构造同一数组，`compare` 为 n+1 个元素。期望值来自闭式公式，不取自被测脚本。`n=0/1/2` 的边界与非法 mode、负数 n、非数字 n 由 `case.json` 覆盖。

## 3. 正确性结果

`merge_ops: passed`：startup、九个测量输入、三个边界输入全部逐字节一致；三个非法输入两种语言都非零退出。

## 4. 测量环境与命令

- 机器、构建与 Python 同 [mergesort 测试记录](../mergesort/GUIDE.md)：Windows 11 `10.0.26300`，AMD Ryzen 7 8845H，32 GB，Release `build/release/myb.exe`，Python 3.12.12，提交 `4505a94`。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case merge_ops --rounds 10 --output benchmarks/results/20261203T1424-4505a94
```

- 全量运行 [20261203T1416-4505a94 摘要](../../results/20261203T1416-4505a94/results.summary.json) 中的 `merge_ops` 首次判定 inconclusive（baseline_1m MYB 波动 55.1%，read_1m 51.1%，write_1m 20.9%，compare_1m 50.1%，compare_2m 55.3%）；随后 [20261203T1423-4505a94](../../results/20261203T1423-4505a94/results.json) 重跑仍有 baseline_1m 20.9%、write_1m Python 22.6% 超限。确认是测量期间并行执行分析命令造成干扰后，机器空闲再跑 [20261203T1424-4505a94](../../results/20261203T1424-4505a94/results.json)，结果 passed。本记录采用最后一次重跑的数据，前两次记录保留。全量运行的完整 `results.json` 在本地 `tmp/big-results/`，仓库只保留摘要。

## 5. 实测结果

数据来自 [results.json](../../results/20261203T1424-4505a94/results.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动后比值 |
|---|---:|---:|---:|---:|---:|
| baseline_1m | 0.2607 s | 0.1483 s | 7.07% / 11.76% | 1.7582 | 2.0440 |
| add_1m | 0.2601 s | 0.1497 s | 4.53% / 4.25% | 1.7379 | 2.0153 |
| branch_1m | 0.3013 s | 0.1455 s | 4.83% / 10.18% | 2.0716 | 2.4459 |
| read_1m | 0.2850 s | 0.1524 s | 4.86% / 12.31% | 1.8704 | 2.1742 |
| write_1m | 0.2488 s | 0.1266 s | 7.38% / 11.64% | 1.9657 | 2.3804 |
| compare_1m | 0.3730 s | 0.1844 s | 13.35% / 12.79% | 2.0228 | 2.2932 |
| call_1m | 0.3183 s | 0.1593 s | 7.45% / 7.67% | 1.9985 | 2.3159 |
| compare_500k | 0.1923 s | 0.1080 s | 5.18% / 4.09% | 1.7807 | 2.2230 |
| compare_2m | 0.7169 s | 0.3394 s | 3.66% / 3.99% | 2.1120 | 2.2555 |

启动对照中位数：MYB 0.0190 s，Python 0.0300 s。

增量成本（相对 baseline，按工作量折算）：

| 模式 | MYB 纳秒/次 | Python 纳秒/次 |
|---|---:|---:|
| add_1m | −0.6 | 1.4 |
| branch_1m | 40.6 | −2.8 |
| read_1m | 24.3 | 4.1 |
| write_1m | −11.9 | −21.7 |
| compare_1m | 112.3 | 36.1 |
| call_1m | 57.6 | 11.0 |

## 6. 结论与原始数据

- 九个输入全部 passed；n=1M 各档中位数不低于 100 ms，波动不超过 20%。
- `read` 模式的 MYB 增量成本 24.3 ns/次，Python 为 4.1 ns/次；`compare` 为 112.3 与 36.1 ns/次。
- `write` 与 `branch` 的循环体替换了 baseline 的 `s += 1`，增量成本可为负，不能当作单项成本的绝对值。
- 原始数据：[results.json](../../results/20261203T1424-4505a94/results.json)；opcode 计数见 `../../results/20261203T1416-4505a94/opcode_stats/merge_ops/`。

## 7. 优化后复测（2026-12-04）

解释器数组下标与字节码执行路径按归因报告第 12 节分步优化后复测。脚本、`case.json`、输入、期望输出与测量阈值未改动。

- 命令：`python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261203T1622-d33fa39`
- 解释器提交：`d33fa39`；Release 构建，10 轮，测量控制同第 4 节。
- 原始数据：[results.summary.json](../../results/20261203T1622-d33fa39/results.summary.json)；完整文件在本地 `tmp/big-results/`。
- 用例状态：`merge_ops: inconclusive`，原因是 `compare_500k` 的 MYB 中位数 0.0737 s 低于 100 ms、波动 20.1%；其余八个输入 passed。该判定来自测量方法的下限，不是正确性失败。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 峰值工作集 MYB / Python |
|---|---:|---:|---:|---:|---:|
| baseline_1m | 0.1106 s | 0.1445 s | 17.1% / 7.2% | 0.7653 | 29.7 / 55.9 MB |
| add_1m | 0.1133 s | 0.1437 s | 12.8% / 11.5% | 0.7888 | 29.7 / 55.9 MB |
| branch_1m | 0.1433 s | 0.1422 s | 11.7% / 12.4% | 1.0078 | 29.7 / 56.0 MB |
| read_1m | 0.1189 s | 0.1460 s | 13.9% / 7.4% | 0.8143 | 29.7 / 55.9 MB |
| write_1m | 0.1134 s | 0.1219 s | 8.9% / 12.6% | 0.9305 | 29.6 / 55.8 MB |
| compare_1m | 0.1297 s | 0.1766 s | 3.5% / 5.6% | 0.7344 | 29.7 / 56.0 MB |
| call_1m | 0.1725 s | 0.1553 s | 7.3% / 17.3% | 1.1110 | 29.6 / 55.9 MB |
| compare_500k | 0.0737 s | 0.1041 s | 20.1% / 14.2% | 0.7075 | 22.5 / 34.0 MB |
| compare_2m | 0.2505 s | 0.3244 s | 4.8% / 17.0% | 0.7722 | 56.4 / 100.2 MB |

相对 `baseline_1m` 的差分（ns/次）：add 2.8、branch 32.8、read 8.3、write 2.8、compare 19.1、call 61.9。S2a 之后 `baseline` 本身把 `s += 1` 与 `i += 1` 融合为一条指令，差分分母变快；比较单项变化请同时看绝对中位数。`read` 差分从首次记录的 24.3 ns 降到 8.3 ns，`compare` 从 112.3 ns 降到 19.1 ns。峰值工作集随数组规模变化，同一档位内各模式一致；该用例中 MYB 低于 Python，原因是 Python 的 list-of-int 对象开销更大。
