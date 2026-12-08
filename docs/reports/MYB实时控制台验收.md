# MYB 实时控制台验收

本文记录 D89 实时控制台循环的验收结果：五个内置（`poll_key`、`key_down`、`now_ms`、`sleep_ms`、`text_width`）、平台层单调时钟/按键状态/等待精度/脏行发布、30 fps 动画样例与帧间隔、隐藏控制台检查、真实 PowerShell 7 观察、已覆盖项与未覆盖项。记录日期：2026-12-06；2026-12-08 完成样例重构与复验。依据为 [MYB 实时控制台循环计划](../plans/2026-12-06-MYB实时控制台循环计划.md)、[语言规范第 9.5 节](../specs/MYB语言规范.md)与[语言设计讨论记录 §3.67](../specs/discussions/MYB语言设计讨论记录.md)。

> **后续状态（2026-12-06 调试断言修复；2026-12-08 样例重构）：** D89 验收发现的调试构建 VM 断言已单独修复：函数返回时把子帧局部槽恢复为 `Dormant`，避免下一次调用复用同一区域时操作数槽继承已退出局部的绑定状态。新增内部用例 `vm_binding_state_reuse` 与黑盒用例 `calls-binding-state-reuse`；修复后 Debug 内部测试 196 项、默认黑盒 528 项，Release 黑盒 528 项，D89 的功能与性能数据不变。2026-12-08 把 `examples/console_realtime.myb` 的布局、拆行、输入、动画与绘制拆分为用户函数，主循环只按帧调用，并修正逐字剧情的绘制顺序；Debug 与 Release 各运行 330 帧通过，隐藏控制台 30 fps 验收复验通过，数据见第 4 节。

## 1. 结果摘要

| 检查 | 结果 | 证据 |
|---|---|---|
| Debug 全量 CI：196 项内部测试、65 项驱动、17 项 CLI、528 项默认黑盒 | 通过，退出 0 | `build/ci-logs/debug/ci.log` |
| Release 全量 CI：17 项 CLI、528 项黑盒与 B01/B02 性能检查 | 通过，退出 0 | `build/ci-logs/release/ci.log` |
| 控制台黑盒分组 23 项（D87/D88 的 11 项 + D89 的 12 项） | 通过 | `tests/blackbox/console/manifest.json` |
| 隐藏控制台检查，代码页 65001 与 936 各 18 项 | 通过，退出 0 | `build/console-realtime-acceptance/cp65001/result.json`、`build/console-realtime-acceptance/cp936/result.json` |
| 隐藏控制台复验（2026-12-08 样例重构后） | 两种代码页各 18 项通过；30 fps 中位数 33 ms、95 分位 34–35 ms | `build/console-realtime-refactor2/cp65001/result.json`、`build/console-realtime-refactor2/cp936/result.json` |
| 隐藏控制台 30 fps：120×30、330 帧 | 中位数 33 ms、95 分位 34 ms、最大 36–37 ms | 隐藏控制台 `realtime_30fps_animation` |
| 真实 PowerShell 7.7.0，代码页 936 | 330 帧；帧间隔中位数 33 ms、95 分位 35 ms、最大 37 ms；按住 d 移动 8 格 | `tmp/ps7-accept/ps7-release-936/result.json`（构建临时产物，不提交） |
| 真实 PowerShell 7.7.0，代码页 65001 | 330 帧；帧间隔中位数 33 ms、95 分位 34 ms、最大 36 ms；按住 d 移动 8 格 | `tmp/ps7-accept/ps7-release-65001/result.json`（构建临时产物，不提交） |
| 真实 PowerShell 7 正常/错误/Ctrl+C 退出 | 提示符返回；错误诊断显示在恢复后的原缓冲，退出 1；Ctrl+C 后页面恢复且不写出结束摘要 | 本次持久终端会话记录，见第 6 节 |
| 整帧宿主耗时（隐藏控制台 240 帧，120×30 / 80×25 / 160×40） | 中位数 3 / 2 / 3 ms，95 分位 3 / 3 / 4 ms | `tmp/frame-cost/*/result.json`（临时测量，不提交） |

解释器版本为 `myb 0.7.0 (language 0.5)`；语言版本保持 0.5；内置总数 37，控制台接口 12 个。

## 2. 环境与命令

环境：Windows 11 系统版本 `10.0.26300`；UCRT64 GCC `15.2.0`；CMake `4.1.0`；Ninja `1.13.0`；Python `3.12.12`（UCRT64）；真实终端为 PowerShell `7.7.0`。隐藏控制台为 `CREATE_NEW_CONSOLE` + `SW_HIDE`，可见窗口固定 120×30，输入模式为 `ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT`，输出/输入代码页分别设置 65001 与 936。

在仓库根目录执行：

```powershell
# 全量构建与默认测试
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64

# 只跑控制台黑盒
python tools/run_blackbox.py --interpreter build/debug/myb.exe `
    --manifest tests/blackbox/console/manifest.json

# 隐藏控制台与 30 fps 验收（两种代码页各 18 项）
python tools/verify_console.py --interpreter build/release/myb.exe `
    --output build/console-realtime-acceptance

# 版本检查
& ./build/release/myb.exe --version
git diff --check
```

## 3. 内部测试与黑盒

内部测试新增 11 项：`console_clock`、`console_key_state`、`console_key_poll`、`console_text_width`、`console_dirty_publish`、`console_frame_pacing`、`console_animation`、`console_typewriter`、`console_cooldown`、`console_hold_move`、`console_pipe_clock`；控制台分组共 21 项。测试使用 `MemoryHostIO` 的虚拟时钟与脚本化按下/抬起/失焦事件，不依赖真实时间。

- `console_clock`：虚拟时钟推进、`sleep_ms(0)`、超长等待、负数与类型错误；正式宿主 `now_ms` 不回退。
- `console_key_state` / `console_key_poll`：按下/抬起、多键、失焦清空、未知键名、`read_key`/`read_line` 共用缓冲、管道非阻塞、EOF、非法与截断 UTF-8。
- `console_text_width`：ASCII、中文、假名、谚文、全角、组合符、emoji、空串、控制字符与参数错误。
- `console_dirty_publish`：全标脏、单行发布、清屏全量、空裁剪不重复发布、失败保留与重试、增量与整帧可见结果逐单元一致。
- `console_frame_pacing`：固定截止时间、迟到帧不补睡、静态场景不重绘。
- `console_animation`：中间位置、迟到帧取最新位置、动画期间输入排队并在结束后处理。
- `console_typewriter` / `console_cooldown` / `console_hold_move`：40 ms/字符进度、冷却比例与倒计时、按住 120 ms 移动与松开/失焦停止。

黑盒控制台分组由 11 项增至 23 项，新增 `poll-key-pipe`、`poll-key-nonblocking`、`poll-key-eof`、`poll-key-invalid-utf8`、`key-down-pipe`、`now-sleep-pipe`、`sleep-negative`、`text-width`、`text-width-control`、`realtime-arity`、`realtime-type`、`check-realtime`；同时登记默认清单。

## 4. 隐藏控制台检查

`tools/verify_console.py` 由 15 项增至 18 项，新增：

1. `realtime_key_down_state`：注入 key-down 后 `key_down("d")` 为真并写出 `down`，注入 key-up 后写 `up`；退出后恢复页面、输入模式与代码页。
2. `incremental_row_publish`：首帧发布第 0/2/4 行，第二次仅重画第 2 行；读屏确认第 0/4 行保持、仅第 2 行由 `OLD` 变为 `NEW`。
3. `realtime_30fps_animation`：运行 `examples/console_realtime.myb`，跳过逐字剧情后按住 `d` 并注入模拟自动重复，再在同一帧先注入重复 `d`、后注入 `a`，读屏确认角色列从 59 前进到 68 后在 0.5 秒内反向回到 63，松开后稳定；随后按住 `s` 约 0.9 秒，行从 11 移到 18。角色从可行走区域中心出发。页面首行未滚屏、最后一行与最后一列空白；进程正常退出后读取帧记录与摘要。

两种代码页各执行 18 项，合计 36 项全部通过。30 fps 结果：

| 代码页 | 帧数 | 中位数 | 95 分位 | 最大值 | 换向列（开始/按 d 后/按 a 后 0.5 s/松开后/再等 0.8 s） | 按住 s 的行（按 a 后/按住 s 后/松开后/再等 0.8 s） |
|---|---:|---:|---:|---:|---|---|
| 65001 | 329 个间隔（330 帧） | 33 ms | 34 ms | 36 ms | 59 → 68 → 63 → 63 → 63 | 11 → 18 → 18 → 18 |
| 936 | 329 个间隔（330 帧） | 33 ms | 34 ms | 36 ms | 59 → 68 → 63 → 63 → 63 | 11 → 18 → 18 → 18 |

验收标准为中位数 ≤34 ms、95 分位 ≤50 ms、帧数 ≥300；两种代码页均满足。输入响应以“按 d 前进 9 列、同帧按 a 后 0.5 秒反向 5 列”和“按住 s 下移 7 行”为证据；换向在 0.5 秒内完成，远小于 2 帧的输入处理要求。角色行范围随窗口高度扩展，120×30 时为第 5–18 行。

本轮修正了体验问题：方块滑动改为按距离固定 18 ms/列，第一段与后续速度一致；方向键自动重复不再直接驱动移动，只有新的物理按下立即移动，按住后的节奏统一由 `key_down` 与 120 ms 间隔控制，避免按住先慢后快；新方向覆盖旧队列，换向不再多走一格；字符单元没有子行，纵向单行移动在同一帧落到目标行，不再等 180 ms 插值；角色初始位置改为可行走区域中心，避免一开局上/左立即碰到边界。

临时采样（120×30，按住 `s` 时每 100 ms 注入一次重复事件）显示行推进间隔约 125–157 ms，与不注入重复时一致；自动重复不再产生额外位移。

2026-12-08 样例重构后复验（Release，120×30，两种代码页各 18 项全部通过）：330 帧；65001 下帧间隔中位数 33 ms、95 分位 35 ms、最大值 36 ms，936 下中位数 33 ms、95 分位 34 ms、最大值 36 ms；换向列均为 59 → 68 → 63 → 63 → 63，按住 `s` 的行均为 11 → 18 → 18 → 18。隐藏控制台读屏确认逐字剧情正文显示在第 20–21 行，输入、移动与退出恢复行为与重构前一致。

## 5. 帧成本对照（R0）

R0 用临时脚本在隐藏控制台复现“清屏 + 16 个 4 字符方块 + 发布”的整帧宿主耗时，每个尺寸 240 帧：

| 窗口 | 帧数 | 中位数 | 95 分位 | 最大值 | 均值 |
|---|---:|---:|---:|---:|---:|
| 120×30 | 240 | 3 ms | 3 ms | 4 ms | 2.63 ms |
| 80×25 | 240 | 2 ms | 3 ms | 4 ms | 2.43 ms |
| 160×40 | 240 | 3 ms | 4 ms | 5 ms | 2.89 ms |

说明：隐藏控制台没有终端渲染器，测得的是宿主绘制与发布成本，低于 D88 在 ConPTY/真实终端中约 23 ms/帧的整帧成本；30 fps 预算 33.3 ms 在真实 PowerShell 7 中仍达标（第 6 节）。输入成本沿用 D87 的记录：100 个预置按键驱动时 `read_key` 每次切换输入模式约增加 29 ms/帧；D89 的 `poll_key` 不切换模式，隐藏控制台与真实 PowerShell 7 的 330 帧验收均包含按键注入且未出现帧间隔中位数上升。

## 6. 真实 PowerShell 7 验收

用户指定以 PowerShell 7 作为实际控制台；本轮在 PowerShell `7.7.0` 的持久终端（ConPTY）中执行。代码页分别设置为 936 与 65001。运行 `examples/console_realtime.myb`，在第 1.2 秒注入跳过键 `x`，随后注入 `d` 的 key-down，1.5 秒后注入 key-up；进程在 330 帧后正常退出并写出帧记录与摘要。

| 代码页 | 帧数 | 中位数 | 95 分位 | 最大值 | 摘要 |
|---|---:|---:|---:|---:|---|
| 936 | 329 个间隔 | 33 ms | 35 ms | 37 ms | `frames=330 moves=8 keys=xd ended=limit size=87x49` |
| 65001 | 329 个间隔 | 33 ms | 34 ms | 36 ms | 同上 |

观察结果：

- 方块滑动、角色移动、逐字剧情、冷却条与倒计时持续更新；画面没有滚屏或残影。
- 按住 `d` 连续移动 8 格，松开后停止；跳过键立即结束逐字剧情。
- 正常退出后提示符返回，页面、光标与输入模式恢复。
- 错误退出：页面内 `assert(false, ...)` 退出码 1，诊断 `runtime error [Assertion]: 实时控制台错误恢复` 显示在恢复后的原缓冲，提示符返回。
- Ctrl+C：页面运行中发送中断，进程终止，提示符返回；未写出结束摘要，说明进程在 `screen_end` 之前被中断，页面恢复由控制台中断处理与析构兜底。
- 窗口缩放：本轮未在真实 PowerShell 7 中重复；隐藏控制台 `resize_publish_clip` 覆盖发布裁剪，D88 已记录真实 PowerShell 7 的 80×30→90×33 缩放复核。

## 7. 未覆盖项、已知问题与已处理缺陷

1. **调试构建 VM 断言（D89 范围外，已修复）**：验收中发现，先调用带局部变量的用户函数、再在循环中调用带条件返回的带参函数，可能触发 `src/vm/vm.cpp` 的 `states[i] == BindingState::Dormant` 断言。该问题在 D89 之前存在，不改变语言语义，但会阻断调试构建下的某些函数组织方式，D89 样例最初因此把动画/输入逻辑内联在循环中。2026-12-06 单独修复：函数返回时把子帧局部槽恢复为 `Dormant`，复用区域的操作数槽不再继承旧绑定状态；新增内部 [vm_binding_state_reuse](../../tests/internal/vm_call_cases.cpp) 与黑盒 [calls-binding-state-reuse](../../tests/blackbox/calls/cases/binding-state-reuse.myb) 回归。2026-12-08 样例改为把布局、拆行、输入、动画与绘制拆分为用户函数，主循环只按帧调用；Debug 与 Release 均运行 330 帧通过，D89 的帧间隔与交互结果不变。
2. **样例逐字剧情的绘制顺序（2026-12-08 修复）**：样例原先把剧情正文画在 `screen_clear()` 之前，清屏会擦掉正文，页面上只显示“剧情”标题。重构把剧情绘制移到清屏之后，隐藏控制台 120×30 读屏确认正文显示在第 20–21 行；输入、动画与帧间隔不受影响。
3. **脏行发布的终端字节对比**：内部测试以“发布行数/单元数”和可见画面逐单元一致性验证脏行发布；未重复 D88 的 ConPTY 字节捕获，因此没有给出“只改一行时终端字节减少”的真实终端字节表。整帧清屏脚本仍发布整帧。
4. **真实 PowerShell 7 的窗口缩放**：本轮未在真实终端中改变窗口尺寸；隐藏控制台与 D88 记录覆盖该路径。
5. **颜色观感**：16 色属性由隐藏控制台逐单元读回；PowerShell 7 的实际配色取决于终端主题，未做人工配色确认。
6. **Windows Terminal 与传统控制台**：按用户 2026-12-06 指示，本轮只考虑 PowerShell 7，未重复其他终端的人工验收。
7. **高刷新率与 UI 能力**：60 fps、RGB/256 色、鼠标、图形、声音、UI 库与 2048 具体规则不在 D89 范围。

## 8. 结论

五个实时内置、单调时钟、页面输入模式、1 ms 等待精度与脏行发布已按计划实现；内部、黑盒、隐藏控制台与真实 PowerShell 7 的 30 fps 验收满足“120×30 连续 ≥300 帧、中位数 ≤34 ms、95 分位 ≤50 ms、输入响应 ≤2 帧、不滚屏、无残影、三种退出都恢复”的标准。第 7 节列出未覆盖项；D89 验收后发现的调试构建绑定状态断言已单独修复并补回归，样例已改用用户函数组织，逐字剧情显示问题同步修复并完成隐藏控制台复验。
