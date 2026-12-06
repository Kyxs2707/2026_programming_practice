# quicksort 测试记录

## 1. 用例信息

- 模块：`calls_frames`（用户函数递归调用、帧建立与返回、参数与局部槽）；负载同时使用数组下标读写、比较、交换与写回。
- 负载：读入 n 个整数，按作业 `B.py` 的三路划分快速排序升序排列后输出；短边递归、长边循环。
- 输入规模：200,000 / 500,000 / 1,000,000。
- 比较目标：完整进程耗时、CPU 时间、峰值工作集、吞吐量与启动对照。

## 2. 等价性与期望值

[quicksort.myb](quicksort.myb) 与 [quicksort.py](quicksort.py) 使用相同的三路划分、相同的短边递归/长边循环结构和相同的输出格式。相对作业 `B.py` 只有两处差别：

1. 用固定种子的线性同余序列代替 `random.randint`，两语言使用同一条序列、同一组基准下标，保证每次运行可复现；比较和交换的位置一一对应。
2. MYB 用 `split` 后逐个 `int` 解析，Python 用 `split()` 加 `map`；输入为单空格分隔，两边得到相同的数组。

期望输出独立于两个被测脚本：输入文件由固定种子 `random.Random(20261205 + n)` 生成，取值范围 `[-10^9, 10^9]`；每档期望输出由 Python 内置 `sorted` 对该输入排序后生成，再与仓库中的 `.out` 逐字节比较。

## 3. 正确性结果

命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort --only-correctness
```

结果为 `quicksort: passed`：

- startup：`5 / 5 1 4 2 3`，期望 `1 2 3 4 5`。
- 三档测量输入：MYB、Python 与期望输出逐字节相同。
- 六个边界输入：n=0、n=1、n=2 逆序、5 个相等值、已排序、完全逆序。
- 四个非法输入：空输入、`abc`、`1.5`、`3` 后接非数字，两种语言都在超时内非零退出。

变异检验：临时把边界 `n_1` 的期望输出由 `7\n` 改为 `8\n`，驱动报 `quicksort boundary n_1 myb: stdout does not match expected output`；恢复后重新通过。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD64 Family 25 Model 117 Stepping 2，16 个逻辑 CPU，32 GB 内存。
- 构建：Release `build/release/myb.exe`，提交 `0280255`；本轮未修改解释器源码。
- 对照：UCRT64 Python 3.12.12。
- 测量控制：单逻辑 CPU（掩码 16384，即 CPU 14）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复。
- 轮次：每个输入两种语言交替 10 轮，预热 1 次。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case quicksort --rounds 10 --output benchmarks/results/20261205T150139-0280255
```

本记录只做最初的性能测量；差分微基准、规模指数与代码归因未在本轮进行。

## 5. 实测结果

数据来自 [results.summary.json](../../results/20261205T150139-0280255/results.summary.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动后比值 |
|---|---:|---:|---:|---:|---:|
| n_200k | 0.4581 s | 0.6305 s | 8.37% / 4.22% | 0.7265 | 0.7410 |
| n_500k | 1.2316 s | 1.7346 s | 4.83% / 3.29% | 0.7100 | 0.7148 |
| n_1m | 2.4293 s | 3.6189 s | 5.95% / 9.83% | 0.6713 | 0.6732 |

| 输入 | MYB CPU | Python CPU | 峰值工作集 MYB / Python | 吞吐 MYB / Python（个/秒） |
|---|---:|---:|---:|---:|
| n_200k | 0.4531 s | 0.6250 s | 41.4 MB / 35.2 MB | 436,608 / 317,197 |
| n_500k | 1.2031 s | 1.7344 s | 116.3 MB / 73.1 MB | 405,977 / 288,245 |
| n_1m | 2.4063 s | 3.5703 s | 136.0 MB / 136.0 MB | 411,634 / 276,328 |

启动对照中位数：MYB 0.0157 s，Python 0.0336 s。

## 6. 结论与原始数据

- 三档输入均完成 10 轮，中位数不低于 100 ms，波动不超过 20%，用例状态为 `passed`。
- 完整进程比值 MYB/Python 为 0.6713–0.7265；扣除启动对照后为 0.6732–0.7410。
- CPU 中位数与完整进程耗时接近，本负载以计算为主。
- 原始数据：[results.summary.json](../../results/20261205T150139-0280255/results.summary.json)；完整 `results.json` 约 918 MB，已移到本地 `tmp/big-results/20261205T150139-0280255.results.json`，不进入版本库。
- 复现命令见第 4 节；结果目录为 `benchmarks/results/20261205T150139-0280255`。

## 7. 归因分析

差分微基准、规模指数与 opcode 分布的详细分析见 [MYB 快速排序性能归因报告](../../../docs/reports/MYB快速排序性能归因报告.md)。本记录不重复原因分析。

## 8. 优化后的复测（2026-12-05 至 12-06）

按 swap、call、swap 融合、递归路径四个阶段提交，每次 Release 构建、10 轮测量。

| 阶段 | 提交 | quicksort n=1M | n=200k | n=500k | 结果 |
|---|---|---:|---:|---:|---|
| 初始 | `0280255` | 2.4293 s | 0.4581 s | 1.2316 s | 初始对照 |
| swap/call 清理 | `022c8aa` | 2.1279 s | 0.4030 s | 1.0742 s | 比初始 −12.41% |
| swap 融合 | `be01a80` | 1.9633 s | 0.3719 s | 0.9869 s | passed；比上阶段 −7.7% |
| recur 收尾 | `2460618` | 2.0049 s | 0.3741 s | 1.0093 s | passed；比上阶段 −5.8% |
| 最终 | — | 2.0049 s | 0.3741 s | 1.0093 s | 比初始 −17.5% |

- 最终源码包含 swap 融合、调用入口清理与递归帧优化；`2460618` 之后仅增加 `b9978f8` 的核验测试，不改变运行时。
- 最终 1M 档同代码另两次中位数为 1.9530 s、1.9966 s；本表采用通过的 2.0049 s 记录。
- 最终 1M 档峰值工作集约 136 MB，与优化前基本一致。
- 各阶段 quicksort/quicksort_ops 正确性门均通过；最终 Debug、Release `ci.ps1` 均通过，Release 的 B01/B02 性能回归通过。
- 数据：[swap 融合](../../results/20261206T003101-be01a80-quicksort-swap2/results.summary.json)、[recur 收尾](../../results/20261206T005746-2460618-quicksort-final3/results.summary.json)。
