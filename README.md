# MYB

MYB 是 BUPT 2025–2026 学年程序设计实践项目：一个用 C++20 实现的小型通用脚本语言与字节码解释器，首版面向 Windows。

## 目录

- [项目简介](#项目简介)
- [当前状态](#当前状态)
- [快速开始](#快速开始)
- [核心能力](#核心能力)
- [示例](#示例)
- [应用](#应用)
- [测试与 CI](#测试与-ci)
- [文档导航](#文档导航)
- [开发约定](#开发约定)

## 项目简介

MYB 直接运行 UTF-8 源文件，核心流程为：手写 Lexer → 递归下降 Parser/AST → 导入加载器 → 全文件结构检查 → 字节码生成与核验 → 显式帧 VM。解释器使用 C++20，首版面向 Windows。

用编程 Agent 编写或修改 MYB 脚本时，先加载 [myb-script skill](.dsh/skills/myb-script/SKILL.md)；标准库接口与限制见 [stdlib/README.md](stdlib/README.md)。

## 当前状态

- **版本与里程碑**：`myb 0.9.0 (language 0.7)`，已完成 M4 解释器验收；语言 0.3–0.7 的循环扩展、Unicode 标识符、多文件导入、帧记录与帧时间旁文件均已落地。
- **实现范围**：语言核心、控制台扩展和首个源码库 `stdlib/sort.myb` 已完成。
- **自动验收**：Windows 文件、管道和真实 Win32 控制台检查通过；120×30 隐藏控制台与真实 PowerShell 7 的 330 帧帧间隔验收通过，中位数 33 ms，95 分位 34–35 ms。
- **历史记录**：Windows Terminal 与传统控制台的人工输入、长输出和完整显示验收保留在验收报告中。
- **交付台账与路线**：当前版本核对、原始需求交付状态、未完成事项和下一步统一见 [MYB 当前路线图与交付台账](docs/plans/MYB当前路线图.md)。

## 快速开始

要求 Windows 10/11、PowerShell 7+、MSYS2 UCRT64 GCC、CMake、Ninja 和 Python 3.10+。完整的工具路径、依赖安装和构建步骤见[构建与测试](docs/guides/构建与测试.md)。

仓库已有 `build\debug\myb.exe` 或 `build\release\myb.exe` 时，可直接运行：

```powershell
& .\build\debug\myb.exe .\examples\hello.myb
# 输出 3

& .\build\debug\myb.exe --check .\examples\hello.myb
```

调试版本与发布版本可替换使用。从源码重新构建时，按[构建与测试](docs/guides/构建与测试.md)执行 CMake/Ninja 配置；发布版产物包含 `myb.exe` 与三个 GCC 运行库 DLL，保持在同一目录即可直接运行。

## 核心能力

| 方面 | 内容 |
|---|---|
| 语言核心 | UTF-8 源码、动态变量、块作用域、比较与短路、`if`/`while`/`for`/`do-while`、函数与递归、复合赋值、`++`/`--`、Unicode 标识符、多文件 `import` |
| 数据与对象 | 数组、命名结构、Range 惰性区间、深复制、统一显示、`stdlib/sort.myb` |
| 控制台 | `read_key`、独立页面、16 色绘制、双缓冲/脏行发布、30 fps 实时循环、帧记录、定时输入与帧时间 |
| 工具链 | 手写 Lexer、递归下降 Parser/AST、导入加载器、结构检查、字节码生成与核验、显式帧 VM、37 个内置函数 |

## 示例

### 语言基础

`examples/hello.myb` 输出 `3`；`examples/functions.myb` 演示函数和循环，输出 `6`、`25` 两行。

```powershell
& .\build\debug\myb.exe .\examples\functions.myb
```

### 标准库

`examples/stdlib_sort.myb` 导入 `stdlib/sort.myb`。该库用 MYB 自身实现原地升序排序：

```powershell
& .\build\debug\myb.exe .\examples\stdlib_sort.myb
```

接口、复杂度和限制见 [stdlib/README.md](stdlib/README.md)。

### 控制台交互

`examples/console_demo.myb` 进入独立页面，绘制彩色格子并读取单键；每次绘制后调用一次 `screen_flush` 发布整帧，WASD 移动、Q 退出，按键不需要回车。

```powershell
& .\build\debug\myb.exe .\examples\console_demo.myb
```

管道输入可自动运行 `wasd` 序列：

```powershell
"wasd" | & .\build\debug\myb.exe .\examples\console_demo.myb
```

默认宿主下非控制台时，`read_key` 按 UTF-8 读取一个码点，屏幕方法与 `screen_flush` 为空操作，`screen_size` 返回 `[80, 25]`。启用 `--frames` 时屏幕方法写入虚拟屏幕，`screen_size` 返回 `--frames-size` 指定的尺寸（默认 80×25）。双缓冲使终端每帧只收到一次完整画面。验收结果见 [MYB 控制台交互验收](docs/reports/MYB控制台交互验收.md)。

### 30 fps 实时动画

`examples/console_realtime.myb` 使用 `poll_key`/`key_down` 非阻塞取键、`now_ms`/`sleep_ms` 固定 33 ms 截止时间、`text_width` 按显示宽度拆行、`screen_flush` 发布脏行，覆盖方块滑动、角色移动、逐字剧情、冷却条与按住移动。

```powershell
& .\build\release\myb.exe .\examples\console_realtime.myb
```

样例结束后在当前工作目录写出 `console_realtime_frames.txt` 与 `console_realtime_summary.txt`。帧间隔、按键状态、按住移动与恢复结果见 [MYB 实时控制台验收](docs/reports/MYB实时控制台验收.md)。

### 帧记录

`examples/frame_contract.myb` 在无头虚拟屏幕上画两帧。`--frames` 进入无头模式，`--frames-size` 指定尺寸；解释器把每次实际改变可见画面的 `screen_flush` 写成 `myb-frames 1`、帧头和固定行，供逐字节比较和离线查看。v1 只记录版面文本，不记录颜色；虚拟时钟从 0 开始，`sleep_ms` 只推进时间。

```powershell
& .\build\debug\myb.exe --frames-size 24x6 --frames .\build\frame-demo.txt .\examples\frame_contract.myb
Get-Content .\build\frame-demo.txt
```

格式、确定性与错误规则见[语言规范第 9.6 节](docs/specs/MYB语言规范.md)；实现与验收安排见[帧记录契约计划](docs/plans/2026-12-09-MYB帧记录契约计划.md)。

### 定时输入与帧回看

`examples/animation_walk.myb` 在 30 fps 下按住 A/D 左右移动。`--input-script` 按虚拟毫秒投递按键，`--frame-times` 写出逐帧虚拟毫秒；`tools/frames.py` 离线列出、显示、比较帧并跟踪指定字符。

```powershell
& .\build\debug\myb.exe --frames .\build\walk.frames --frames-size 80x25 `
    --frame-times .\build\walk.times --input-script .\examples\animation_walk.input `
    .\examples\animation_walk.myb
python tools\frames.py list .\build\walk.frames --times .\build\walk.times
python tools\frames.py diff .\build\walk.frames --times .\build\walk.times --track "@"
```

输入脚本只影响按键接口，不改变 MYB 语法。`read_key` 在没有待交出按键时把虚拟时间推进到下一事件，`poll_key` 只投递当前到期事件。帧时间格式与错误规则见[语言规范第 9.6.4 节](docs/specs/MYB语言规范.md)，实现与验收见[动画查看与定时输入计划](docs/plans/2026-12-09-MYB动画查看与定时输入计划.md)和 [MYB 动画查看验收](docs/reports/MYB动画查看验收.md)。

### 综合自检

`examples/m1_m3_comprehensive.myb` 覆盖主要语言成功路径和 M1–M3 阶段实现的 21 个内置：

```powershell
& .\build\debug\myb.exe .\examples\m1_m3_comprehensive.myb
```

输入一行标签后按 Enter，空行或 EOF 使用默认值。断言全部通过后输出 `M1-M3 ALL PASS`；报告写入 `build/m1_m3_report.txt`。

## 应用

### 天干数字 1-12

[apps/stems12](apps/stems12/README.md) 是使用 MYB 编写的 4×4 控制台合成游戏。每个格子由 10×9 个天干小字拼出 1–12 的大数字；每枚棋子的小字排列独立，新棋子 80% 为 1、20% 为 2；常驻小字保持静止，只在合并时爆闪；空槽暗点缓慢移动；两个 11 合成 12，12 持续循环彩虹色。

```powershell
& .\build\release\myb.exe .\apps\stems12\stems12.myb
```

最低窗口 87×38，推荐 120×40；最后一行留空，调整字号或窗口后按 `F5` 重新适配。玩法、画面说明、自测和帧录制命令见 [应用说明](apps/stems12/README.md)，开发过程与验收结果见[应用开发记录](docs/reports/天干数字1-12应用开发记录.md)。

## 测试与 CI

黑盒入口如下；用例数随分组增加，以 [tests/blackbox/manifest.json](tests/blackbox/manifest.json) 为准：

```powershell
python tools\run_blackbox.py --interpreter build\debug\myb.exe
```

CI 使用同一脚本运行 Windows Debug/Release 干净构建与回归，需要 PowerShell 7+，MSYS2 根目录按实际环境传入：

```powershell
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64
```

只改文档时，可先运行 `python tools/check_docs.py` 检查本地链接、标题与行号锚点、禁用词及行尾空白；两配置 CI 也会运行该检查。

自动回归与远端合并条件见 [CI 与合并规则](docs/rules/CI与合并规则.md)。Debug 构建包含内部测试和驱动测试；Release 构建还检查发布隔离、CLI 回归和性能回归。

## 文档导航

| 目的 | 文档 |
|---|---|
| 首次构建与运行 | [构建与测试](docs/guides/构建与测试.md) |
| 用 Agent 编写 MYB 脚本 | [myb-script skill](.dsh/skills/myb-script/SKILL.md)、[标准库](stdlib/README.md) |
| 修改解释器 | [解释器开发指南](docs/guides/解释器开发指南.md) |
| 语言规则 | [语言规范](docs/specs/MYB语言规范.md) |
| 实现设计 | [解释器设计](docs/specs/MYB解释器设计.md) |
| 当前状态与路线 | [MYB 当前路线图与交付台账](docs/plans/MYB当前路线图.md) |
| 验收与覆盖 | [需求覆盖表](docs/reports/需求覆盖表.md)、[MYB 实时控制台验收](docs/reports/MYB实时控制台验收.md)、[MYB 帧记录验收](docs/reports/MYB帧记录验收.md)、[MYB 动画查看验收](docs/reports/MYB动画查看验收.md) |
| 性能测试 | [性能测试报告](docs/reports/性能测试报告.md)、[性能测试指南](docs/guides/性能测试指南.md) |
| 界面交互验收 | [MYB 控制台交互验收](docs/reports/MYB控制台交互验收.md)、[Windows 终端验收](docs/reports/Windows终端验收.md) |
| 历史报告与计划 | [M4 测试报告](docs/reports/M4测试报告.md)、[M3 测试报告](docs/reports/M3测试报告.md)、[M2 测试报告](docs/reports/M2测试报告.md)、[M1 测试报告](docs/reports/测试报告_v0.1.md)、[MYB解释器实施计划（M1–M4 归档）](docs/plans/MYB解释器实施计划.md)、[MYB项目实施步骤（历史归档）](docs/superpowers/plans/2026-10-11-myb-implementation.md) |
| 应用与库 | [天干数字 1-12](apps/stems12/README.md)、[应用开发记录](docs/reports/天干数字1-12应用开发记录.md)、[标准库](stdlib/README.md) |
| 协作与合并 | [CI 与合并规则](docs/rules/CI与合并规则.md) |

## 开发约定

- 开发改动位于 `dev` 或其派生分支；`main` 仅通过 Pull Request 合并。
- 构建产物留在 `build/`，临时、可销毁文件放 `tmp/`，两者都不提交。
- Windows 构建输出包含 `myb.exe` 和三个 GCC 运行库 DLL；保持这些文件在同一目录即可从普通终端直接运行，无需安装 MSYS2 或配置开发工具 PATH。
