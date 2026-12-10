# recursion_controls 测试记录

## 1. 用例信息

- 模块：`calls_frames`。
- 用途：定位“MYB 递归调用约为 Python 1.8 倍”这一说法的来源，做小整数与大整数、线性链与二叉树的对照。
- 负载：每轮固定 9 次用户函数调用。线性链为 `rec(8)`（k=8…0，共 9 次）；二叉树为 n=4 的 `walk(0, 4)`（4 个真实节点，共 `2n+1=9` 次调用）。
- 输入：5,000,000 轮 × 9 次 = 45,000,000 次调用。`chain_small` 与 `chain_large`、`tree_small` 与 `tree_large` 的函数体和操作码结构相同，只有全局整数分别取 1 与 100,000,000,000。
- 空循环对照：`loop` 输入 10,000,000 轮，按线性折算到 5,000,000 轮，用于扣除外层循环成本。5,000,000 轮的 MYB 中位数仅约 0.084 s，低于驱动的 100 ms 下限，所以对照取 10,000,000 轮。

## 2. 等价性与期望值

[recursion_controls.myb](recursion_controls.myb) 与 [recursion_controls.py](recursion_controls.py) 使用相同的函数、相同的调用结构、相同的 5,000,000 轮外层循环；`small` 与 `big` 两组模式的函数体逐行对应，只改变全局整数的值。

期望输出：

| 输入 | 期望输出 |
|---|---:|
| loop_10m | 10,000,000 |
| chain_small_5m | 40,000,000 |
| chain_large_5m | 4,000,000,000,000,000,000 |
| tree_small_5m | 50,000,000 |
| tree_large_5m | 2,000,000,000,030,000,000 |

边界输入的期望值：loop n=0 → 0；chain_small n=1 → 8；chain_large n=1 → 800,000,000,000；tree_small n=1 → 10；tree_large n=1 → 400,000,000,006；其余模式 n=0 → 0。所有中间值与最终值在 Int64 范围内。

## 3. 正确性结果

命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case recursion_controls --only-correctness
```

结果为 `recursion_controls: passed`：

- startup：loop n=10，MYB 与 Python 均输出 `10`。
- 五档测量输入：MYB、Python 与期望输出逐字节相同。
- 九个边界输入：各模式 n=0，以及 chain/tree 的 n=1。
- 四个非法输入：未知模式、n=-1、n=abc、空输入；两种语言都在超时内非零退出。

变异检验：临时把边界 `tree_small_1` 的期望输出由 `10` 改为 `11`，驱动报 `recursion_controls boundary tree_small_1 myb: stdout does not match expected output`，退出码 1；恢复后重新通过。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD64 Family 25 Model 117 Stepping 2，16 个逻辑 CPU，32 GB 内存。
- 构建：Release `build/release/myb.exe`，提交 `81eca9d`，可执行文件 SHA-256 `7141a79d...ae3966`。
- 对照：UCRT64 Python 3.12.12；驱动与对照使用同一解释器。
- 测量控制：单逻辑 CPU（掩码 16384）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复。
- 轮次：每个输入两种语言交替 10 轮，预热 1 次。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case recursion_controls --rounds 10 --output benchmarks/results/20261206T0150-81eca9d-recursion_controls-5m-rerun
```

此前两次整组重跑均判为 inconclusive：第一次 `loop_2m` 的 MYB 中位数 0.042 s 低于 100 ms，chain_small / chain_large 的 Python 波动超 20%；第二次 `loop_5m` 的 MYB 中位数 0.084 s 低于 100 ms，chain_large 的 MYB 与 tree_small 的 Python 出现单轮离群值。轮次未删除；最终把空循环输入改为 10,000,000 次并重跑通过。

## 5. 实测结果

数据来自 [results.json](../../results/20261206T0150-81eca9d-recursion_controls-5m-rerun/results.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | MYB/Python 耗时比 |
|---|---:|---:|---:|---:|
| loop_10m | 0.1545 s | 0.6071 s | 10.14% / 1.79% | 0.2545 |
| chain_small_5m | 3.2511 s | 1.3126 s | 2.24% / 6.53% | 2.4769 |
| chain_large_5m | 3.3549 s | 2.1812 s | 4.81% / 3.68% | 1.5381 |
| tree_small_5m | 3.4732 s | 1.6205 s | 6.99% / 13.12% | 2.1433 |
| tree_large_5m | 3.4985 s | 2.8740 s | 13.92% / 5.98% | 1.2173 |

启动对照中位数：MYB 0.0136 s，Python 0.0285 s。

扣除启动对照，并按 `loop_10m` 每轮成本折算 5,000,000 轮外层循环后，45,000,000 次调用的边际单次成本：

| 模式 | MYB 每次 | Python 每次 | 比值 |
|---|---:|---:|---:|
| chain_small | 70.38 ns | 22.11 ns | 3.184 |
| chain_large | 72.69 ns | 41.41 ns | 1.755 |
| tree_small | 75.31 ns | 28.95 ns | 2.602 |
| tree_large | 75.88 ns | 56.80 ns | 1.336 |

小整数切到大整数时：chain 的 Python 每次增加 19.30 ns、MYB 增加 2.31 ns；tree 的 Python 每次增加 27.85 ns、MYB 增加 0.57 ns。

## 6. 结论与原始数据

- 五档输入均完成 10 轮，波动不超过 20%，用例状态为 `passed`。
- 小整数模式下，链与树的边际单次比值分别为 3.184 与 2.602；大整数模式下分别为 1.755 与 1.336。
- 同一调用结构下，把全局整数由 1 改为 100,000,000,000，Python 每次增加 19.30–27.85 ns，MYB 只增加 0.57–2.31 ns。
- 因此“1.8 倍”不是递归结构的固定值：它在小整数、短函数体的帧路径主导区（2.6–3.2 倍）与大整数、算术主导区（1.3–1.8 倍，8M 树为 0.75 倍）之间；1.8 是特定混合负载的总比。
- 原始数据：[results.json](../../results/20261206T0150-81eca9d-recursion_controls-5m-rerun/results.json)。
- 本用例是诊断用对照，不是通用性能通过条件。
