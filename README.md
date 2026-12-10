# MYB

BUPT 2025–2026 学年程序设计实践：小型通用脚本语言与 C++20 字节码解释器，首版面向 Windows。

当前版本 `myb 0.9.0 (language 0.7)`，实现已完成 **M4 解释器验收**，并同步语言 0.3 的循环扩展、语言 0.4 的 Unicode 标识符、语言 0.5 的多文件导入、语言 0.6 的帧记录契约与语言 0.7 的帧时间旁文件：UTF-8 源码 → 手写 Lexer → 递归下降 Parser/AST → 导入加载器合并 → 全文件结构检查 → 字节码生成与核验 → 显式帧 VM。支持动态变量、块作用域、比较与短路、if/while/for、do-while、用户函数和递归、数组与命名结构、Range 惰性区间、复合赋值与 `++`/`--`、中文等 Unicode 标识符（精确码点，排除 E1/E2/E3 三类变体）、多文件 `import`（首次导入处内联执行一次、无环、扁平全局命名空间）、深复制、统一显示、控制台单键输入、独立页面、16 色文本绘制与双缓冲/脏行帧发布（D87、D88、D89）、30 fps 实时循环（`poll_key`、`key_down`、`now_ms`、`sleep_ms`、`text_width`）、无头帧记录（`--frames`/`--frames-size`，D90）、定时按键输入与帧时间（`--input-script`/`--frame-times`，D91）、全部 37 个内置与首个源码库 `stdlib/sort.myb`。Windows 文件、管道和真实 Win32 控制台自动检查通过；120×30 隐藏控制台与真实 PowerShell 7 的 330 帧帧间隔验收通过（中位数 33 ms、95 分位 34–35 ms）；Windows Terminal 与传统控制台的人工输入、长输出及完整显示验收保留为历史记录。

```powershell
& .\build\debug\myb.exe .\examples\hello.myb
# 输出 3
& .\build\debug\myb.exe --check .\examples\hello.myb
```

首次使用见 [构建与测试](docs/guides/构建与测试.md)，修改解释器见 [解释器开发指南](docs/guides/解释器开发指南.md)。语言规则见 [语言规范](docs/specs/MYB语言规范.md)，实现安排见 [解释器设计](docs/specs/MYB解释器设计.md) 和 [实施计划](docs/plans/MYB解释器实施计划.md)，当前结果见 [M4 测试报告](docs/reports/M4测试报告.md)、[需求覆盖表](docs/reports/需求覆盖表.md)、[MYB 帧记录验收](docs/reports/MYB帧记录验收.md)、[MYB 动画查看验收](docs/reports/MYB动画查看验收.md)、[MYB 实时控制台验收](docs/reports/MYB实时控制台验收.md) 和 [Windows 终端验收](docs/reports/Windows终端验收.md)。历史结果保留在 [M3 测试报告](docs/reports/M3测试报告.md)、[M2 测试报告](docs/reports/M2测试报告.md) 与 [M1 测试报告](docs/reports/测试报告_v0.1.md)。

函数与循环示例：`myb examples/functions.myb` 输出 `6`、`25` 两行。`--check` 已能检查完整语言语法（含多文件导入闭包）并生成、核验全部代码，运行时能力按里程碑验收。

标准库示例：`examples/stdlib_sort.myb` 导入 `stdlib/sort.myb`，后者用 MYB 自身实现原地升序排序。在仓库根目录运行：

```powershell
& .\build\debug\myb.exe .\examples\stdlib_sort.myb
```

库的接口、复杂度与限制见 [stdlib/README.md](stdlib/README.md)。

控制台交互示例：`examples/console_demo.myb` 进入独立页面，绘制彩色格子并读取单键；每帧绘制后调用一次 `screen_flush` 发布整帧，WASD 移动、Q 退出，按键不需要回车。在仓库根目录运行：

```powershell
& .\build\debug\myb.exe .\examples\console_demo.myb
```

管道输入可自动运行 `wasd` 序列：

```powershell
"wasd" | & .\build\debug\myb.exe .\examples\console_demo.myb
```

非控制台下 `read_key` 按 UTF-8 读取一个码点，屏幕方法与 `screen_flush` 为空操作，`screen_size` 返回 `[80, 25]`。双缓冲让终端每帧只收到一次完整画面，避免 ConPTY 下“先清屏、再逐格绘制”的整屏闪烁。验收结果见 [MYB 控制台交互验收](docs/reports/MYB控制台交互验收.md)。

30 fps 实时动画示例：`examples/console_realtime.myb` 用 `poll_key`/`key_down` 非阻塞取键、`now_ms`/`sleep_ms` 固定 33 ms 截止时间、`text_width` 按显示宽度拆行、`screen_flush` 发布脏行，覆盖方块滑动、角色移动、逐字剧情、冷却条与按住移动。在仓库根目录运行：

```powershell
& .\build\release\myb.exe .\examples\console_realtime.myb
```

样例结束后在当前工作目录写出 `console_realtime_frames.txt` 与 `console_realtime_summary.txt`。隐藏控制台与真实 PowerShell 7 的帧间隔、按键状态、按住移动与恢复结果见 [MYB 实时控制台验收](docs/reports/MYB实时控制台验收.md)。

帧记录示例：`examples/frame_contract.myb` 在无头虚拟屏幕上画两帧。`--frames` 总是进入无头模式，`--frames-size` 指定尺寸；解释器在命令结束时把每次实际改变可见画面的 `screen_flush` 写成 `myb-frames 1`、帧头和固定行，供 `expect_files` 逐字节比较，也方便 Agent 直接查看。v1 只记录版面文本，不记录颜色；虚拟时钟从 0 开始，`sleep_ms` 只推进时间。在仓库根目录运行：

```powershell
& .\build\debug\myb.exe --frames-size 24x6 --frames .\build\frame-demo.txt .\examples\frame_contract.myb
Get-Content .\build\frame-demo.txt
```

格式、确定性与错误规则见[语言规范第 9.6 节](docs/specs/MYB语言规范.md)；实现与验收安排见[帧记录契约计划](docs/plans/2026-12-09-MYB帧记录契约计划.md)。

动画查看与定时输入示例：`examples/animation_walk.myb` 在 30 fps 下按住 A/D 左右移动。`--input-script` 按虚拟毫秒投递按键，`--frame-times` 写出逐帧虚拟毫秒；`tools/frames.py` 离线列出、显示、比较帧并跟踪指定字符。在仓库根目录运行：

```powershell
& .\build\debug\myb.exe --frames .\build\walk.frames --frames-size 80x25 `
    --frame-times .\build\walk.times --input-script .\examples\animation_walk.input `
    .\examples\animation_walk.myb
python tools\frames.py list .\build\walk.frames --times .\build\walk.times
python tools\frames.py diff .\build\walk.frames --times .\build\walk.times --track "@"
```

输入脚本只影响按键接口，不改变 MYB 语法；`read_key` 在没有待交出按键时把虚拟时间推进到下一事件，`poll_key` 只投递当前到期事件。帧时间格式、语义与错误规则见[语言规范第 9.6.4 节](docs/specs/MYB语言规范.md)，实现与验收见[动画查看与定时输入计划](docs/plans/2026-12-09-MYB动画查看与定时输入计划.md)与 [MYB 动画查看验收](docs/reports/MYB动画查看验收.md)。

M1–M3 综合自检见 [m1_m3_comprehensive.myb](examples/m1_m3_comprehensive.myb)，覆盖主要语言成功路径和当时已实现的 21 个内置。在仓库根目录运行：

```powershell
& .\build\debug\myb.exe .\examples\m1_m3_comprehensive.myb
```

输入一行标签后按 Enter，空行或 EOF 使用默认值。断言全部通过后输出 `M1-M3 ALL PASS`；报告写入 `build/m1_m3_report.txt`，其中含换行与 NUL 的读写检查内容。

默认黑盒入口（用例数随分组增加，以 `tests/blackbox/manifest.json` 为准）：

```powershell
python tools/run_blackbox.py --interpreter build/debug/myb.exe
```

开发改动位于 `dev` 或其派生分支；`main` 仅通过 PR 合并。构建产物留在 `build/`，临时、可销毁文件放 `tmp/`，两者都不提交。

CI 使用同一脚本运行 Windows Debug/Release 干净构建与回归：

```powershell
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64
```

脚本需要 PowerShell 7+（`pwsh`）；MSYS2 安装根按实际环境传入。自动回归与远端合并条件的验收记录见 [CI 与合并规则](docs/rules/CI与合并规则.md)。

Windows 构建输出包含 `myb.exe` 和三个 GCC 运行库 DLL。保留这些文件在同一目录即可从普通终端直接运行，无需给用户安装 MSYS2 或配置开发工具 PATH。
