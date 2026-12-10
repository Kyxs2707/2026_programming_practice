# mergesort 测试记录

## 1. 用例信息

- 模块：`objects_arrays`（Array 下标读写、循环与字符串输出）。
- 负载：迭代式自底向上归并排序，读入 n 个整数后按升序输出。
- 输入规模：100,000 / 200,000 / 500,000 / 1,000,000。
- 比较目标：完整进程耗时、CPU 时间、峰值工作集、吞吐量与启动对照。

## 2. 等价性与期望值

[mergesort.myb](mergesort.myb) 与 [mergesort.py](mergesort.py) 使用相同的 width 迭代框架、相同的左右区间计算、相同的合并与写回顺序。MYB 版用 `split_ws` 丢弃空片段，临时数组用 `append` 构造，输出先 `str` 转换再 `join`；Python 版在开头调用 `sys.stdout.reconfigure(newline="\n")`，算法本身与作业脚本 `A.py` 一致。

期望输出由 Python 内置 `sorted` 对每个输入单独生成，再与仓库中的 `.out` 逐字节比较，四档全部一致；测试的 MYB/Python 脚本不参与生成期望值。

## 3. 正确性结果

正式测量前的正确性门由驱动执行，结果为 `mergesort: passed`：

- startup：`5 / 5 1 4 2 3`，期望 `1 2 3 4 5`。
- 四档测量输入：MYB、Python 与期望输出逐字节相同。
- 六个边界输入：n=0、n=1、n=2 逆序、5 个相等值、已排序、完全逆序。
- 四个非法输入：空输入、`abc`、`1.5`、`3` 后接非数字，两种语言都在超时内非零退出。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD Ryzen 7 8845H（8 核 16 线程），32 GB 内存，电源方案“平衡”。
- 构建：Release `build/release/myb.exe`，提交 `4505a94`；Debug、Release `ci.ps1` 均通过。
- 对照：UCRT64 Python 3.12.12。
- 测量控制：单逻辑 CPU（掩码 16384）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复；每个输入预热 1 次、交替测量 10 轮。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261203T1416-4505a94
```

- 说明：同一次全量运行中 `merge_ops` 首次判定 inconclusive，已按指南单独重跑；本记录只采用 `mergesort` 的 passed 数据。

## 5. 实测结果

数据来自 [results.summary.json](../../results/20261203T1416-4505a94/results.summary.json)。完整 `results.json` 约 648 MB，已移至本地 `tmp/big-results/`，不进版本库；摘要删除每轮的十六进制输出字段，保留统计与每轮耗时、CPU、内存。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动后比值 |
|---|---:|---:|---:|---:|---:|
| n_100k | 0.8726 s | 0.3813 s | 5.93% / 10.37% | 2.2887 | 2.4554 |
| n_200k | 1.7657 s | 0.8124 s | 7.39% / 8.13% | 2.1735 | 2.2433 |
| n_500k | 4.6752 s | 2.1716 s | 11.73% / 3.79% | 2.1529 | 2.1781 |
| n_1m | 10.4629 s | 4.7603 s | 18.00% / 16.98% | 2.1979 | 2.2096 |

| 输入 | MYB CPU | Python CPU | 峰值工作集 MYB / Python | 吞吐 MYB / Python（个/秒） |
|---|---:|---:|---:|---:|
| n_100k | 0.8750 s | 0.3750 s | 21.3 MB / 21.9 MB | 114,601 / 262,289 |
| n_200k | 1.7500 s | 0.8125 s | 39.5 MB / 32.3 MB | 113,268 / 246,186 |
| n_500k | 4.6328 s | 2.1641 s | 91.9 MB / 61.4 MB | 106,947 / 230,249 |
| n_1m | 10.4375 s | 4.7266 s | 141.2 MB / 110.9 MB | 95,576 / 210,069 |

启动对照中位数：MYB 0.0158 s，Python 0.0323 s。

## 6. 结论与原始数据

- 四档均完成 10 轮，中位数不低于 100 ms，波动不超过 20%，用例状态为 passed。
- 完整进程比值 2.15–2.29；扣除启动对照后 2.18–2.46。
- CPU 中位数与完整进程耗时接近，负载以计算为主。
- 原始数据：[results.summary.json](../../results/20261203T1416-4505a94/results.summary.json)；完整文件在本地 `tmp/big-results/`。原因分析见[MYB 归并排序性能归因报告](../../../docs/reports/MYB归并排序性能归因报告.md)。

## 7. 优化后复测（2026-12-04）

解释器数组下标与字节码执行路径按归因报告第 12 节分步优化后，用新的结果目录复测。脚本、输入、期望输出与测量阈值未改动。

- 命令：`python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261203T1622-d33fa39`
- 解释器提交：`d33fa39`；Release 构建，10 轮，单逻辑 CPU 与 `ABOVE_NORMAL_PRIORITY_CLASS` 控制同第 4 节。
- 原始数据：[results.summary.json](../../results/20261203T1622-d33fa39/results.summary.json)；完整 `results.json` 约 648 MB，按惯例移到本地 `tmp/big-results/`，不进版本库。
- 用例状态：`mergesort: passed`；同一全量运行中 `merge_ops` 的 `compare_500k` 因 MYB 中位数低于 100 ms 判 inconclusive，`integer_dispatch: passed`。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 峰值工作集 MYB / Python |
|---|---:|---:|---:|---:|---:|
| n_100k | 0.2477 s | 0.3688 s | 4.8% / 7.4% | 0.6716 | 22.4 / 21.9 MB |
| n_200k | 0.5035 s | 0.7772 s | 2.3% / 7.0% | 0.6478 | 39.5 / 32.7 MB |
| n_500k | 1.2952 s | 2.1359 s | 4.7% / 2.4% | 0.6064 | 91.9 / 61.5 MB |
| n_1m | 2.6158 s | 4.6506 s | 1.1% / 17.0% | 0.5625 | 141.8 / 111.0 MB |

- 四档中位数均高于 100 ms，全部判定 passed；峰值工作集与优化前基本一致（1M 141.3 → 141.8 MB），本轮没有改对象表示、分配策略或 GC 阈值。
- 与第 5 节的首次记录相比，1M 中位数从 10.4629 s 降到 2.6158 s；两次优化前复测与逐步数据见归因报告第 12 节。

## 8. 第二轮优化后复测（2026-12-04）

首轮结果见第 7 节。第二轮从 `dev` 的 `7fd4aea` 继续 S6a（下标读写融合）、S6b（条件比较槽位跳转）、S7（内置调用与显示短路径）；S8 尝试后因负收益回退。脚本、`case.json`、输入、期望输出与测量阈值未改动。

- 命令：`python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261204T004638-cafa415`
- 解释器提交：`cafa415`；最终代码树与回退提交 `53a3d42` 一致；Release 构建，10 轮，单逻辑 CPU 与 `ABOVE_NORMAL_PRIORITY_CLASS` 控制同第 4 节。
- 原始数据：[results.summary.json](../../results/20261204T004638-cafa415/results.summary.json)；完整 `results.json` 约 648 MB，按惯例移到本地 `tmp/big-results/`，不进版本库。
- 用例状态：`mergesort: passed`；同一全量运行中 `integer_dispatch: passed`，`merge_ops` 因多档中位数低于 100 ms 判 inconclusive（测量下限，不是正确性失败）。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 峰值工作集 MYB / Python |
|---|---:|---:|---:|---:|---:|
| n_100k | 0.1912 s | 0.3822 s | 5.3% / 10.6% | 0.5003 | 21.3 / 21.9 MB |
| n_200k | 0.3821 s | 0.8140 s | 3.4% / 16.6% | 0.4694 | 39.5 / 32.0 MB |
| n_500k | 1.0040 s | 2.1595 s | 6.9% / 4.6% | 0.4649 | 92.0 / 61.4 MB |
| n_1m | 1.9689 s | 4.5822 s | 6.0% / 2.8% | 0.4297 | 141.3 / 110.9 MB |

- 四档中位数均高于 100 ms，全部判定 passed；峰值工作集与第 7 节基本一致（1M 141.8 → 141.3 MB）。
- 本轮起点（`7fd4aea`）的 1M 中位数为 2.6154 s；第二轮四步数据、操作码分布与 S8 回退理由见归因报告第 13 节。
