# integer_dispatch 测试记录

## 1. 用例信息

- 模块：`dispatch_arithmetic`（字节码分派、局部槽、Int64 加法乘法与溢出检查）。
- 负载：循环 n 次累加 `i` 与 `i*i`，输出两个整数。
- 输入规模：1,000,000 / 2,000,000 / 3,000,000 次迭代。
- 比较目标：完整进程耗时、CPU 时间、峰值工作集与吞吐量。

## 2. 等价性与期望值

MYB 脚本 [integer_dispatch.myb](integer_dispatch.myb) 与 Python 脚本 [integer_dispatch.py](integer_dispatch.py) 使用相同的 while 循环、相同的累加顺序和相同的输出顺序。

期望值来自闭式公式，不取自任一脚本的输出：

- 第一个输出：`n(n-1)/2`。
- 第二个输出：`(n-1)n(2n-1)/6`。

三个规模的最大结果约 `9.0×10^18`，仍在 Int64 范围内。边界输入为 0、1、2；非法输入为空行、`abc`、`1.5`、`12abc`。Python 脚本在开头设置 `sys.stdout.reconfigure(newline="\n")`，与 MYB 的 LF 输出逐字节对齐。

## 3. 正确性结果

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --only-correctness
```

结果为 `integer_dispatch: passed`：startup、三个测量输入、三个边界输入全部与期望逐字节一致；四个非法输入两种语言都在超时内非零退出。

变异检验：临时把 `n_1m` 的期望输出改错，正确性门报 `input n_1m myb: stdout does not match expected output`；恢复后重新通过。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD64 16 个逻辑 CPU，32 GB 内存。
- 构建：Release，`build/release/myb.exe`，提交 `ae4485af34e2c5f2ca789d4b99276e4420b516b6`。
- 对照：UCRT64 Python 3.12.12。
- 测量控制：单逻辑 CPU（14）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出恢复。
- 轮次：每个输入两种语言交替 10 轮，预热 1 次。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --all --rounds 10 --output benchmarks/results/20261130T1145-ae4485a
```

## 5. 实测结果

数据来自 [results.json](../../../benchmarks/results/20261130T1145-ae4485a/results.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动比值 | 吞吐 MYB / Python（次/秒） |
|---|---:|---:|---:|---:|---:|---:|
| n_1m | 0.2380 s | 0.2344 s | 6.37% / 11.37% | 1.0154 | 1.0963 | 4,201,413 / 4,266,319 |
| n_2m | 0.4633 s | 0.4373 s | 7.36% / 6.18% | 1.0594 | 1.1033 | 4,317,048 / 4,573,549 |
| n_3m | 0.6832 s | 0.6453 s | 7.71% / 19.81% | 1.0587 | 1.0876 | 4,391,157 / 4,648,825 |

| 输入 | CPU 中位数 MYB / Python | 峰值工作集 MYB / Python |
|---|---:|---:|
| n_1m | 0.2344 s / 0.2344 s | 6.42 MB / 11.35 MB |
| n_2m | 0.4531 s / 0.4219 s | 6.42 MB / 11.35 MB |
| n_3m | 0.6719 s / 0.6406 s | 6.42 MB / 11.35 MB |

启动对照中位数：MYB 0.0167 s，Python 0.0325 s。

第一次测量（[20261130T1130-ae4485a](../../../benchmarks/results/20261130T1130-ae4485a/results.json)）出现 Python 1M 波动 21.4%、MYB 3M 波动 72.9%，判定 inconclusive；保留原始记录后整组重跑，未删除轮次。

## 6. 结论与原始数据

- 三个输入均完成 10 轮，中位数不低于 100 ms，波动不超过 20%，结果为 passed。
- 完整进程耗时中位数比值 MYB/Python 在 1.015–1.059 之间；扣除启动对照后的比值在 1.088–1.103 之间。
- CPU 中位数与完整进程中位数接近，本负载以 CPU 计算为主。
- 峰值工作集每档稳定：MYB 6.42 MB，Python 11.35 MB。
- 以上只记录实测事实；原因分析和模块间比较由分析 Agent 根据 `results.json`、本记录与源码完成。
- 本用例未覆盖函数调用、数组、字符串与 I/O 模块。
- 原始数据：`benchmarks/results/20261130T1145-ae4485a/results.json`。
