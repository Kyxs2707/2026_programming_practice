# mergesort_zh 测试记录

## 1. 用例信息

- 模块：`objects_arrays`（Array 下标读写、循环与字符串输出）。
- 负载：中文标识符版迭代式自底向上归并排序。函数名、参数、局部变量与循环变量使用中文，代码结构、运算符、字面量和内置调用与 [mergesort.myb](../mergesort/mergesort.myb) 相同。
- 输入规模：100,000 / 200,000 / 500,000 / 1,000,000。
- 比较目标：完整进程耗时、CPU 时间、峰值工作集、吞吐量与启动对照。

## 2. 等价性与期望值

[mergesort_zh.myb](mergesort_zh.myb) 与 [mergesort_zh.py](mergesort_zh.py) 使用相同的 width 迭代框架、相同的左右区间计算、相同的合并与写回顺序。Python 脚本内容与 [mergesort.py](../mergesort/mergesort.py) 相同；MYB 脚本只替换用户标识符，内置名称保持不变。

去掉注释后，两份 MYB 脚本各有 423 个词元；把用户标识符归一为同一占位符后，词元序列相同。差异只有中文版新增的一行说明注释。

输入与期望输出从 `mergesort` 用例逐字节复制。期望输出原本由 Python 内置 `sorted` 对每个输入独立生成，不由被测脚本产生。

## 3. 正确性结果

命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case mergesort_zh --only-correctness
```

结果为 `mergesort_zh: passed`：

- startup：`5` 与 `5 1 4 2 3`，两种语言都输出 `1 2 3 4 5`。
- 四档测量输入：MYB、Python 与期望输出逐字节相同。
- 六个边界输入：n=0、n=1、n=2 逆序、5 个相等值、已排序、完全逆序。
- 四个非法输入：空输入、`abc`、`1.5`、`3` 后接非数字；两种语言都在超时内非零退出。

变异检验：临时把输出分隔符由空格改为逗号，驱动报告 `mergesort_zh startup myb: stdout does not match expected output` 等 9 处不匹配，退出码 1；恢复后重新运行，结果 `passed`。

## 4. 测量环境与命令

- 机器：Windows 11 `10.0.26300`，AMD Ryzen 7 8845H，16 个逻辑 CPU，32 GB 内存。
- 构建：Release `build/release/myb.exe`，提交 `81eca9d`，可执行文件 SHA-256 `7141a79d…ae3966`。
- 对照：UCRT64 Python 3.12.12；驱动与对照使用同一解释器。
- 测量控制：单逻辑 CPU（掩码 16384，CPU 14）、`ABOVE_NORMAL_PRIORITY_CLASS`、逐子进程核对、退出后恢复。
- 轮次：每个输入两种语言交替 10 轮，预热 1 次。
- 命令：

```powershell
python tools/benchmark.py --myb build/release/myb.exe --python D:/msys64/ucrt64/bin/python.exe --case mergesort --case mergesort_zh --rounds 10 --output benchmarks/results/20261206T022916-81eca9d-mergesort-zh-rerun
```

同次运行还有英文命名用例 `mergesort`，用于中文/英文命名对照；其状态与对照数据见[测试报告](../../../docs/reports/中文标识符归并排序测试报告.md)。

首次整组运行（[结果摘要](../../results/20261206T022405-81eca9d-mergesort-zh/results.summary.json)）因 Python 侧波动超限判为 `inconclusive`，轮次未删除；本记录使用第二次运行的数据。

## 5. 实测结果

数据来自 [results.summary.json](../../results/20261206T022916-81eca9d-mergesort-zh-rerun/results.summary.json)。

| 输入 | MYB 中位数 | Python 中位数 | 波动 MYB / Python | 完整进程比值 | 扣除启动后比值 |
|---|---:|---:|---:|---:|---:|
| n_100k | 0.1841 s | 0.3611 s | 7.9% / 11.6% | 0.5098 | 0.5123 |
| n_200k | 0.3674 s | 0.7766 s | 2.4% / 4.8% | 0.4731 | 0.4729 |
| n_500k | 0.9493 s | 2.1094 s | 3.0% / 3.6% | 0.4500 | 0.4496 |
| n_1m | 1.9037 s | 4.5565 s | 2.0% / 3.2% | 0.4178 | 0.4174 |

| 输入 | MYB CPU | Python CPU | 峰值工作集 MYB / Python | 吞吐 MYB / Python（个/秒） |
|---|---:|---:|---:|---:|
| n_100k | 0.1719 s | 0.3594 s | 20.8 MB / 21.5 MB | 543,257 / 276,937 |
| n_200k | 0.3594 s | 0.7656 s | 39.1 MB / 30.8 MB | 544,337 / 257,549 |
| n_500k | 0.9375 s | 2.0938 s | 91.5 MB / 60.9 MB | 526,722 / 237,032 |
| n_1m | 1.8750 s | 4.5234 s | 140.8 MB / 110.5 MB | 525,283 / 219,467 |

启动对照中位数：MYB 0.0134 s，Python 0.0280 s。

## 6. 结论与原始数据

- 四档均完成 10 轮，中位数不低于 100 ms，波动不超过 20%，用例状态为 `passed`。
- 完整进程比值 MYB/Python 为 0.4178–0.5098；扣除启动对照后为 0.4174–0.5123。
- CPU 中位数与完整进程耗时接近，负载以计算为主。
- 中文与英文命名的同次 MYB 对照、重复运行说明与适用边界见[测试报告](../../../docs/reports/中文标识符归并排序测试报告.md)。
- 原始数据：[results.summary.json](../../results/20261206T022916-81eca9d-mergesort-zh-rerun/results.summary.json)；完整 `results.json` 约 1.3 GB，保存在本地 `tmp/big-results/20261206T022916-81eca9d-mergesort-zh-rerun.results.json`，未进入版本库。
