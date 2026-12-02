# 数据定位 I/O 扩展测试报告

日期：2026-12-02。语言版本 0.6，解释器 `myb 0.5.0 (language 0.6)`。

## 1. 范围

D86–D90：CLI 脚本参数与 `args()`；`write_lines`；`append_text`；`file_exists`；`file_size`。需求与接口见[语言规范](../specs/MYB语言规范.md)第 9 节与[语言设计讨论记录](../specs/discussions/MYB语言设计讨论记录.md)第 3.64 节。

## 2. 环境

- Windows 11（10.0.26300），UCRT64 GCC 15.2.0，CMake 4.1.0，Ninja 1.13.0，Python 3.12.12。
- Debug 构建内部测试 ON；Release 构建内部测试 OFF。
- 构建使用 `cmake --build build/debug --parallel` 与 `cmake --build build/release --parallel`，编译器与测试工具来自 `D:/msys64/ucrt64/bin`。

## 3. 自动回归结果

| 配置 | 内部测试 | CLI 测试 | 默认黑盒 | 结果 |
|---|---|---|---|---|
| Debug | 168 | 18 | 501 | 通过 |
| Release | 不适用（OFF） | 18 | 501 | 通过 |

- 新增黑盒用例：io 组 12 项、cli 组 4 项、acceptance 1 项；默认清单由 484 项增至 501 项。
- 新增内部测试：`builtins_args`、`host_io_text_extensions`，覆盖空参数数组、返回数组独立性、行写精确字节、空数组、追加、文件存在与大小、目录与缺失错误、OS 写入/关闭故障注入。
- 执行命令：

```powershell
& .\build\debug\myb_internal_tests.exe
$env:MYB_INTERPRETER=(Resolve-Path "build/debug/myb.exe").Path
python -m unittest discover -s tests/cli
python tools/run_blackbox.py --interpreter build/debug/myb.exe
python tools/run_blackbox.py --interpreter build/release/myb.exe
```

- 上述本地命令均退出 0。远端 `windows-debug`、`windows-release` 的最终状态以 PR 检查为准；构建产物与日志不提交。

## 4. 5,000 行端到端

用例 [data-io-5k.myb](../../tests/blackbox/acceptance/cases/data-io-5k.myb)：生成 5,000 行，`write_lines` 写出，`read_text` 读回，`split_lines` 逐行解析并断言行数与汇总。该用例进入默认清单，Debug 与 Release 均通过。

## 5. 5 万行测量

脚本 [data_io_50k.myb](../../benchmarks/myb/data_io_50k.myb)：生成 5 万行，`write_lines` 写出，读回并逐行解析。

Release 单次测量，工作目录为仓库 `tmp/`：

| 指标 | 结果 |
|---|---|
| 行数 | 50,000 |
| 数据文件 | 833,890 字节 |
| 耗时 | 401 ms |
| 峰值内存 | 29.5 MB |
| 输出 | `rows=50000 total=2475000 size=833890` |
| 退出码 | 0 |

另以 10.4 MB、5 万行的较宽临时数据测量 `read_text` + `split_lines` + 逐行处理：约 0.19 s、峰值 65.3 MB；50 万行、104.8 MB 为 1.5 s、峰值 533 MB。两组数据分别对应短行与宽行，用于量级判断；测量结果依赖机器与系统文件缓存，不作为 CI 合并条件。两项数据均低于第 1 节的 1 s / 200 MB 指标。

## 6. 边界与未覆盖

- `file_exists`/`file_size` 的权限失败、网络路径与符号链接未单独验证；常规文件、目录与缺失路径已覆盖。
- `append_text` 不承诺并发追加的完整性；未做多进程并发测试。
- 5 万行测量为本机单次结果；正式 CI 不重复执行该测量。
- 文件对象、流式读写、二进制与目录操作不在本版本范围，相关限制见[诊断与限制](../../.dsh/skills/myb-script/references/诊断与限制.md)。
