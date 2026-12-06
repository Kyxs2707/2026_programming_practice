# MYB 控制台交互验收

本文记录 D87 六个控制台内置（`read_key`、`screen_begin`、`screen_end`、`screen_clear`、`screen_size`、`screen_draw`）的验收结果，供维护者判断自动检查范围、复现隐藏控制台检查和复查真实控制台行为。记录日期：2026-12-06。依据为 [MYB 控制台交互与游戏支持计划](../plans/2026-12-06-MYB控制台交互与游戏支持计划.md)与[语言规范第 9.4 节](../specs/MYB语言规范.md)。

## 1. 结果摘要

| 检查 | 结果 | 证据 |
|---|---|---|
| Debug 全量 CI：182 项内部测试、65 项驱动、17 项 CLI、512 项默认黑盒 | 通过，退出 0 | `build/ci-logs/debug/ci.log` |
| Release 全量 CI：17 项 CLI、512 项默认黑盒、B01/B02 性能检查 | 通过，退出 0 | `build/ci-logs/release/ci.log` |
| 控制台黑盒分组 8 项 | 通过 | `tests/blackbox/console/manifest.json` |
| 隐藏控制台检查，代码页 65001 与 936 各 13 项（Debug 与 Release 程序） | 通过，退出 0 | `build/console-acceptance/cp65001/result.json`、`build/console-acceptance-release/cp65001/result.json` 等四份结果 |
| 验证样例管道运行 `wasd` | 通过，退出 0，输出 `示例结束：按键 eof，位置 1,1` | `build/console-demo-pipe.txt` |
| PowerShell 7 控制台实测（用户 2026-12-06 指定实际控制台），代码页 936 与 65001 各一轮 | 通过，见第 4 节 | 本次 DSH 持久终端 PowerShell 7（ConPTY）会话；本地记录 `build/console-ps7/acceptance-notes.json`（构建产物不提交） |

解释器版本为 `myb 0.5.0 (language 0.5)`；语言版本保持 0.5；内置总数 31。

## 2. 自动检查环境与命令

环境：Windows 11 系统版本 `10.0.26300`；UCRT64 GCC `15.2.0`；CMake `4.1.0`；Ninja `1.13.0`；Python `3.12.12`（UCRT64）。Debug 构建启用内部测试，Release 构建关闭内部测试与故障注入接缝。

在仓库根目录执行：

```powershell
# 全量构建与默认测试
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64

# 只跑控制台黑盒
python tools/run_blackbox.py --interpreter build/debug/myb.exe `
    --manifest tests/blackbox/console/manifest.json

# 隐藏控制台检查
python tools/verify_console.py --interpreter build/debug/myb.exe `
    --output build/console-acceptance

# 验证样例的管道自动运行
cmd /c "build\debug\myb.exe examples\console_demo.myb < tests\blackbox\console\fixtures\wasd.stdin"
```

内部测试新增 8 项：`console_defaults`、`console_keys`、`console_layout`、`console_screen`、`console_screen_errors`、`console_restore`、`console_input_mix`、`console_builtin_table`。Debug CI 内部测试总数为 182 项。

黑盒分组 8 项：`read-key-pipe`、`read-key-eof`、`read-line-then-key`、`screen-noop-pipe`、`screen-color-range`、`screen-control-char`、`check-console`、`screen-empty-text`；同时登记到默认清单。

## 3. 隐藏 Win32 控制台检查

验收脚本用 `CREATE_NEW_CONSOLE` 与 `SW_HIDE` 创建隐藏控制台，MYB 子进程直接继承三个控制台标准句柄。输入模式为 `ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT`（数值 3），输出代码页与输入代码页按 65001、936 分别设置。按键通过 `WriteConsoleInputW` 注入，读屏通过 `ReadConsoleOutputCharacterW` 与 `ReadConsoleOutputAttribute`，页面期间用 `CONOUT$` 打开当前活动缓冲。

本次窗口可见区为 120×30。页面与绘制检查读取字符时每次跨两个单元，颜色检查只比较属性低 8 位；控制台会为双字节字符附加前导/尾随单元标志。

| 检查 | 观察方法 | 结果 |
|---|---|---|
| 单键不需要回车 | 注入 `w`（不含 CR），`read_one_key.myb` 写出 `keys.txt` 为 `w` | 通过 |
| 按住键的重复按键 | 注入重复计数为 4 的 `w` 事件，`read_keys.myb` 写出 `w|w|w|w` | 通过 |
| WASD 序列 | 每个字符前注入输入法处理键事件（`VK_PROCESSKEY`，无字符），再注入 `wasd`（不含 CR）；`read_keys.myb` 写出 `w|a|s|d`，无字符事件被跳过 | 通过 |
| `read_line` 后接 `read_key` | 注入 `菜单\rwasd`，先读行再读四个按键，结果为 `菜单|w|a|s|d` | 通过 |
| 绘制位置、中文宽度与颜色 | `draw_grid.myb` 在 (1,1) 画 `中文A`、 (2,1) 画 `AB`、 (3,1) 画 `中文AB`、 (0,0) 覆盖 `首列`，并在 (4,1)、(5,1) 使用颜色端点 (0,15)、(15,7)；读回字符位置正确，属性低 8 位分别为 73、28、42、62、240、127 | 通过 |
| 安全区 | 最后一列与最后一行读取为空格；写入 40 行不触发滚屏 | 通过 |
| 窗口尺寸 | `ready.txt` 记录的 `screen_size` 与 `GetConsoleScreenBufferInfo` 的可见窗口一致（`120x30`） | 通过 |
| 多帧不滚屏 | 连续 10 帧绘制后首行 `TOP` 仍存在，`srWindow.Top` 为 0，最后一行与最后一列为空 | 通过 |
| 运行时错误恢复 | `wait_error.myb` 进入页面后触发断言失败，退出码 1；原屏幕标记、光标可见性、输入模式、输入输出代码页恢复，诊断出现在恢复后的原缓冲 | 通过 |
| Ctrl+C 恢复 | 向共享控制台广播 `CTRL_C_EVENT`，子进程以 `0xC000013A`（3221225786）退出；原屏幕标记与终端状态恢复，随后仍能读取注入的 `y` | 通过 |
| 验证样例 | `examples/console_demo.myb` 初始棋子位于 (4,4) 且属性 96；注入 `w`、`a`、`sd` 后棋子依次移动到 (3,4)、(3,2)、(4,4)；注入 `q` 退出 0；恢复页面后结束行包含 `示例结束` 与 `1,1` | 通过 |

恢复检查比较运行前保存的输入模式、输入代码页、输出代码页、光标位置与可见性、窗口位置和原屏幕首行标记。Ctrl+C 检查先让验收进程忽略 `Ctrl+C`，再向共享控制台广播事件，确保只终止被测子进程；不使用 Ctrl+Break 代替。

两种代码页分别在 Debug 与 Release 程序上各执行 13 项，合计 52 项通过。结果 JSON 同时保存旧的行读取与长输出检查，说明本次改动未改变 `read_line` 与 `write` 的控制台行为。

## 4. PowerShell 7 控制台实测

用户于 2026-12-06 指定以 PowerShell 7 控制台替代 Windows Terminal 与传统控制台，作为本轮实际控制台。本次在 DSH 持久终端的 PowerShell 7（ConPTY）会话中执行；MYB 子进程继承控制台标准句柄，`screen_size()` 返回真实窗口尺寸，`read_key()` 走控制台原始模式路径。

| 检查 | 观察方法 | 结果 |
|---|---|---|
| 真实控制台识别 | 临时检查脚本打印 `screen_size()`，初始输出 `[87, 49]` | 通过 |
| 单键不需要回车 | 依次发送 `w`、`a`、`d`、`q`，每次按键立即改变状态行或退出 | 通过 |
| WASD 与边界 | 状态行从 `1,1` 变为 `0,1`；连续 6 次 `d` 钳制在列 3，最终为 `0,3` | 通过 |
| 连续按键不丢失 | 一次写入 `ddddddw` 七个按键，全部生效 | 通过 |
| 固定页面与滚动历史 | 页面活动期间帧内容只在独立页面显示；退出后会话记录只保留命令行与结束行，不增加游戏帧 | 通过 |
| 中文对齐与两种代码页 | 代码页 936 与 65001 各运行一轮，标题、4×4 棋盘、状态行与棋子位置对齐 | 通过 |
| 正常退出恢复 | `q` 退出后 `示例结束：按键 q，位置 0,3` 出现在恢复后的原光标处，提示符可用 | 通过 |
| 错误退出恢复 | 页面内断言失败退出码 1；诊断完整显示在恢复后的原缓冲，提示符紧随下一行 | 通过（本轮修复，见下文） |
| Ctrl+C 恢复 | 页面内发送 Ctrl+C：进程终止、页面恢复，提示符返回并可继续执行命令 | 通过 |
| 窗口缩放 | 页面活动期间由另一进程把窗口从 80×30 改为 90×33；下一帧 `screen_size()` 返回 `90x33` 并继续响应按键 | 通过 |
| 颜色 | 16 色属性由隐藏控制台逐单元读回，低 8 位为 73、28、42、62、240、127；PowerShell 7 中的实际配色取决于终端主题 | 行为通过，观感由用户确认 |

本轮实测发现并修复两处问题：

1. 错误路径：此前运行时错误先写诊断、后由宿主析构恢复页面与光标，shell 提示会覆盖诊断开头。现在 `Session` 在输出诊断前调用 `screen_end`，诊断落在恢复后的原缓冲；`WindowsHostIO` 析构仍作为最后兜底。隐藏控制台检查新增“诊断在恢复后的屏幕可见”断言。
2. 按键闪现 `unknown`：输入法处理键、锁定键与修饰键会产生无字符的 `KEY_EVENT`，旧实现把它当成一次按键返回 `unknown`，于是每次物理按键先闪一下 `unknown` 再显示正确字符。现在无字符事件被跳过并继续等待下一个字符或命名键；隐藏控制台用例在每个 WASD 字符前注入 `VK_PROCESSKEY` 无字符事件验证。

补充说明：

1. 颜色观感与终端主题相关；自动检查验证 0–15 属性值，实际视觉效果由用户在 PowerShell 7 窗口确认。
2. 本次实测同时覆盖 936 与 65001；`screen_begin` 期间输出代码页临时设为 UTF-8，退出后恢复原值。
3. Windows Terminal 与传统控制台按用户指示不在本轮验收范围，保留为可选复查环境。

## 5. 未覆盖项

1. 非 Windows 平台后端未实现；`HostIO` 的默认实现保证其他宿主可编译并保持确定的非控制台行为。
2. 非阻塞按键、计时器、鼠标、图形、声音、网络、ANSI 兼容层与 RGB/256 色不在 D87 范围；非阻塞按键与计时器另见[实时控制台循环计划](../plans/2026-12-06-MYB实时控制台循环计划.md)。
3. PowerShell 7 的实际配色观感依赖终端主题，未由自动检查覆盖；0–15 属性值与绘制位置已验证。Windows Terminal 与传统控制台按用户指示不在本轮范围。
4. emoji 等未列入宽字符范围的码点按 1 列计算，文档已写明；真实终端若按 2 列显示，属于已知显示宽度差异。
5. 每帧清屏再整页重绘在 ConPTY 下会造成整屏闪烁；双缓冲与帧发布的方案见 [MYB 控制台双缓冲计划](../plans/2026-12-06-MYB控制台双缓冲计划.md)，尚未实施。
