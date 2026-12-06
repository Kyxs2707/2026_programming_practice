# implicit_tree_sum 测试记录

## 1. 用例信息

- 模块：`calls_frames`（用户函数递归调用、帧建立与返回、参数与局部槽）；负载同时使用整数比较、乘加与加法。
- 负载：隐式完全二叉树递归求和。节点用下标表示，不建树；`walk(i, n)` 对每个真实节点调用两次子节点，叶下的空节点直接返回 0。
- 输入规模：2,000,000 / 4,000,000 / 8,000,000。每个输入的调用次数为 `2n + 1`，三档分别为 4,000,001 / 8,000,001 / 16,000,001。
- 比较目标：完整进程耗时、CPU 时间、峰值工作集、吞吐量与启动对照。

## 2. 等价性与期望值

[implicit_tree_sum.myb](implicit_tree_sum.myb) 与 [implicit_tree_sum.py](implicit_tree_sum.py) 使用完全相同的 `walk` 递归结构、相同的子节点下标 `2*i+1`、`2*i+2` 和相同的输出格式；两边都在读入后拒绝负数。

期望输出独立于两个被测脚本，来自闭式公式：节点下标之和为 `n(n-1)/2`。

| 输入 | 期望输出 |
|---|---:|
| 2,000,000 | 1,999,999,000,000 |
| 4,000,000 | 7,999,998,000,000 |
| 8,000,000 | 31,999,996,000,000 |

边界输入的期望值同样来自闭式：n=0 → 0，n=1 → 0，n=2 → 1，n=3 → 3，n=7 → 21。

## 3. 正确性结果

命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case implicit_tree_sum --only-correctness
```

结果为 `implicit_tree_sum: passed`：

- startup：n=0，MYB 与 Python 均输出 `0`。
- 三档测量输入：MYB、Python 与期望输出逐字节相同。
- 五个边界输入：n=0、n=1、n=2、n=3、n=7。
- 四个非法输入：空输入、`abc`、`1.5`、`-1`；两种语言都在超时内以非零退出结束。

变异检验：临时把边界 `n_2` 的期望输出由 `1` 改为 `2`，驱动报 `implicit_tree_sum boundary n_2 myb: stdout does not match expected output`，退出码 1；恢复后重新通过。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD64 Family 25 Model 117 Stepping 2，16 个逻辑 CPU，32 GB 内存。
- 构建：Release `build/release/myb.exe`，提交 `81eca9d`，可执行文件 SHA-256 `7141a79d...ae3966`。
- 对照：UCRT64 Python 3.12.12；驱动与对照使用同一解释器，环境记录中的版本为 3.12.12。
- 测量控制：单逻辑 CPU（掩码 16384，即 CPU 14）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复；112 个子进程核对通过，状态 `restored`。
- 轮次：每个输入两种语言交替 10 轮，预热 1 次。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case implicit_tree_sum --rounds 10 --output benchmarks/results/20261206T0125-81eca9d-implicit_tree_sum-final
```

同一脚本此前整组重跑 4 次：前 3 次各因 Python 侧单轮离群值判为 inconclusive（n_2m 波动 20.1%、n_8m 49.2%、n_2m 26.7%），轮次未删除；第 4、5 次通过，本记录引用第 5 次。第 4 次运行的驱动为 Anaconda Python 3.13.5、对照进程仍为 UCRT64 Python 3.12.12，其环境字段记录的是驱动版本，因此只把该次耗时比值用作重复性参照。

## 5. 实测结果

数据来自 [results.json](../../results/20261206T0125-81eca9d-implicit_tree_sum-final/results.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动后比值 |
|---|---:|---:|---:|---:|---:|
| n_2m | 0.2859 s | 0.3905 s | 7.33% / 2.87% | 0.7321 | 0.7459 |
| n_4m | 0.5572 s | 0.7520 s | 3.26% / 4.46% | 0.7410 | 0.7482 |
| n_8m | 1.0961 s | 1.4671 s | 1.59% / 5.13% | 0.7471 | 0.7509 |

| 输入 | MYB CPU | Python CPU | 峰值工作集 MYB / Python | 吞吐 MYB / Python（节点/秒） |
|---|---:|---:|---:|---:|
| n_2m | 0.2812 s | 0.3906 s | 6.37 MB / 11.44 MB | 6,996,286 / 5,122,283 |
| n_4m | 0.5469 s | 0.7422 s | 6.37 MB / 11.44 MB | 7,178,444 / 5,319,092 |
| n_8m | 1.0938 s | 1.4609 s | 6.37 MB / 11.44 MB | 7,298,792 / 5,453,025 |

启动对照中位数：MYB 0.0143 s，Python 0.0263 s。

按 `2n + 1` 次调用折算，扣除启动对照后的单次调用耗时：

| 输入 | 调用次数 | MYB | Python | 比值 |
|---|---:|---:|---:|---:|
| n_2m | 4,000,001 | 67.90 ns | 91.02 ns | 0.746 |
| n_4m | 8,000,001 | 67.86 ns | 90.71 ns | 0.748 |
| n_8m | 16,000,001 | 67.61 ns | 90.04 ns | 0.751 |

第 4 次通过运行的完整进程比值为 0.7820 / 0.7685 / 0.7631（n_2m / n_4m / n_8m），与第 5 次的 0.7321 / 0.7410 / 0.7471 同量级。

## 6. 结论与原始数据

- 三档输入均完成 10 轮，中位数不低于 100 ms，波动不超过 20%，用例状态为 `passed`。
- 完整进程比值 MYB/Python 为 0.7321–0.7471；扣除启动对照后为 0.7459–0.7509。
- CPU 中位数与完整进程耗时接近（n_8m：MYB 1.0938 s 对 1.0961 s，Python 1.4609 s 对 1.4671 s），本负载以计算为主。
- 峰值工作集在三种规模下不变（MYB 6.37 MB，Python 11.44 MB），与不建树的负载设计一致。
- 原始数据：[results.json](../../results/20261206T0125-81eca9d-implicit_tree_sum-final/results.json)。
- 复现命令见第 4 节；结果目录为 `benchmarks/results/20261206T0125-81eca9d-implicit_tree_sum-final`。
