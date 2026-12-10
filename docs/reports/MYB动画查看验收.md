# MYB 动画查看与定时输入验收

本文记录 D91 第一阶段“定时输入 + 帧时间旁文件 + 离线查看器”的实现与验收结果：命令行接口、输入调度、帧时间格式、查看器输出、错误映射、内部/黑盒/CLI/驱动测试与 Debug、Release 全量 CI。记录日期：2026-12-09；分支：`feat/animation-viewing`。规则依据为[语言规范第 9.6.4 节](../specs/MYB语言规范.md#964-虚拟时间旁文件)、[解释器设计帧记录宿主](../specs/MYB解释器设计.md#帧记录宿主)、[D91 讨论记录第 3.69 节](../specs/discussions/MYB语言设计讨论记录.md#369-2026-12-09-动画查看与定时输入d91)与[动画查看与定时输入计划](../plans/2026-12-09-MYB动画查看与定时输入计划.md)。

## 1. 交付范围

| 交付 | 内容 | 入口 |
|---|---|---|
| `--input-script <file>` | 宿主测试接口，按虚拟毫秒投递 `down`/`up`/`tap`；启用后 `read_key` 可推进虚拟时间，`poll_key` 只投递到期事件，`key_down` 只更新按住状态 | [frame_input.cpp](../../src/platform/frame_input.cpp)、[frame_host_io.cpp](../../src/platform/frame_host_io.cpp)、[main.cpp](../../src/main.cpp) |
| `--frame-times <file>` | 写出 `myb-frame-times 1` 伴生文件，逐帧记录虚拟毫秒，与帧文件一起写出 | [frame_host_io.cpp](../../src/platform/frame_host_io.cpp)、[language spec §9.6.4](../specs/MYB语言规范.md#964-虚拟时间旁文件) |
| 离线查看器 | `list`、`show`、`diff`、`--track`；显示宽度与 `text_width` 一致 | [tools/frames.py](../../tools/frames.py) |
| 黑盒与驱动 | `input_script`、`frame_times_file` 字段；`animation` 分组 7 项并同步默认清单 | [run_blackbox.py](../../tools/run_blackbox.py)、[animation manifest](../../tests/blackbox/animation/manifest.json) |
| 示例 | 30 fps 按住 A/D 移动；附输入时间线 | [animation_walk.myb](../../examples/animation_walk.myb)、[animation_walk.input](../../examples/animation_walk.input) |

实现不修改 VM、字节码、编译器、内置与 `NativeContext`；语言版本递增为 0.7，解释器版本为 `myb 0.9.0 (language 0.7)`，内置总数保持 37。

## 2. 输入时间线与调度

输入脚本是 UTF-8 文本，每行 `时间 键名 动作`；时间是非负 Int64 虚拟毫秒，文件必须按时间不减，同一时刻按文件顺序；动作为 `down`、`up`、`tap`；`#` 开头的行与空行忽略。未知键名、未知动作、非法时间、顺序错误与读取失败都是用法错误 2，诊断包含脚本路径与 1 基行号。

黑盒 `hold` 使用 `0 d down`、`66 d up`，脚本每 33 ms 发布一帧。结果帧文件：

```text
myb-frames 1
frame 1 12x4
 @

...

frame 2 12x4
  @

...

frame 3 12x4
   @

...

frame 4 12x4
   @

...
```

时间旁文件：

```text
myb-frame-times 1
frame 1 0
frame 2 33
frame 3 66
frame 4 99
```

角色在 0、33、66 ms 的三帧逐格右移，66 ms 抬起后第 4 帧停在最后一格；帧号与时间逐帧对齐。`tap` 只触发一次移动，`same-time` 在同一毫秒先 `down` 再 `up`，输出固定为 `released`、`w`、`released`，证明同一时刻按文件顺序投递且 `key_down` 不消耗待交出按键。

阻塞菜单用例 `menu` 的输入为 `120 enter tap`。脚本先调用 `read_key()`，运行结果得到 `enter` 与 `now_ms() == 120`；帧文件只有一帧，帧头时间为 120 ms，证明 `read_key` 在无待交出按键时推进虚拟时间。`poll_key` 不推进时间、`key_down` 只更新按住状态的行为由内部 `frame_input_clock`、`frame_input_schedule` 断言。

## 3. 查看器输出

对 `hold` 的帧文件与时间旁文件执行：

```powershell
python tools/frames.py list build/animation-hold.frames --times build/animation-hold.times
python tools/frames.py show build/animation-hold.frames --times build/animation-hold.times --frame 2
python tools/frames.py diff build/animation-hold.frames --times build/animation-hold.times --track "@"
```

`list`：

```text
myb-frames 1: 4 frames, 12x4
frame size   ms    nonempty
1     12x4   0     1
2     12x4   33    1
3     12x4   66    1
4     12x4   99    1
```

`show`：

```text
frame 2 12x4 at 33 ms
              11
    012345678901
 0 |  @
 1 |
 2 |
 3 |
```

`diff`：

```text
frames 1 -> 2: 0 -> 33 ms, delta 33 ms
  row 0 col 1: "@ " -> " @"
frames 2 -> 3: 33 -> 66 ms, delta 33 ms
  row 0 col 2: "@ " -> " @"
frames 3 -> 4: 66 -> 99 ms, delta 33 ms: no cell changes
track "@"
  frame 1: row 0 col 1
  frame 2: row 0 col 2, delta +1 col, row +0, 33 ms
  frame 3: row 0 col 3, delta +1 col, row +0, 33 ms
  frame 4: row 0 col 3, delta +0 col, row +0, 33 ms
```

查看器直接给出“第几帧开始移动、每帧一格、哪一帧停止”以及虚拟毫秒差；行号为 0 基，列号为显示列。`show` 的列标尺与规范第 9.4.4 节宽度表一致；工具自测覆盖 ASCII、CJK、组合符、emoji、全角形式、损坏文件、时间缺失与帧数不一致。`tests/cli` 另外用解释器 `text_width` 对代表性字符串交叉核对 Python 宽度函数。

完整示例 `examples/animation_walk.myb` 在 80×25 下运行 90 帧，帧时间从 0 到 2937 ms、每帧 33 ms；`--track "@"` 可以看出按住 D 时向右 7 格、松开后停止、按住 A 后向左移动。示例同时演示在绘制前读取按键，使移动在同一帧可见。

## 4. 错误与退出码

| 情况 | 结果 |
|---|---|
| 输入脚本时间倒退（`5 w down` 后 `4 w up`） | 退出 2，`myb: usage error: input script <路径>:<行>: events must be ordered by non-decreasing time`；不执行程序，不写帧或时间文件 |
| 字段数量、时间、键名或动作非法 | 退出 2，原因分别为固定文本；报告首个错误行号 |
| 缺少 `--frames` 的 `--input-script` 或 `--frame-times` | 退出 2，提示对应选项 requires `--frames` |
| 程序成功但时间文件写不出 | 退出 3，`myb: frame record error: cannot write frame time file`；帧文件已写出 |
| 程序已经失败且时间文件写不出 | 保留原运行时错误与退出码 1，时间文件失败不覆盖首错 |
| 零帧 | 帧文件只有 `myb-frames 1`，时间文件只有 `myb-frame-times 1` |
| 输入脚本读取失败 | 退出 2，`myb: usage error: cannot read input script <路径>` |

## 5. 测试与 CI

Debug CI：内部测试 206 项、驱动 82 项、CLI 29 项、默认黑盒 548 项全部通过。新增内部用例为 `frame_input_parse`、`frame_input_schedule`、`frame_input_clock`、`frame_times_record`、`frame_input_defaults`；驱动新增 2 项黑盒驱动用例与 7 项查看器用例；CLI 由 22 项增至 29 项；默认黑盒由 541 项增至 548 项，D90 的 13 项帧记录用例全部保持通过。

Release CI：CLI 29 项、默认黑盒 548 项、B01/B02 性能回归通过；Release 构建 46 条编译命令，无测试钩子或测试目录依赖。日志位于 `build/ci-logs/debug/ci.log` 与 `build/ci-logs/release/ci.log`，构建产物不提交。

首次 Release 运行时 B01 因执行时间波动 22.5% 被判为 `inconclusive`（该组一项 1.3558 s 相对中位数 1.1634 s，超过 20% 波动上限）；未改代码，清理测量负载后重新运行完整 Release CI，B01、B02 均通过。该现象属于性能测量的环境波动，不是功能差异。

`git diff --check`、文档相对链接与禁用词表检查在提交前执行，均无问题。

## 6. 未覆盖项

1. `frames.py replay` 与正常控制台模式下的 `--trace-times` 真实时间记录属于第二阶段，本次未实现；真实卡顿仍按应用层 `now_ms` 间隔日志观测。
2. 200 行 Agent 应用是下一任务，本次只交付其回归所需的输入脚本、帧时间与查看器。
3. 输入脚本不模拟窗口失焦、控制台自动重复或输入法事件；这些仍由真实控制台路径覆盖。
4. 帧时间只记录虚拟毫秒，不承诺等于真实 30 fps；时间旁文件不进入真实终端字节的比较。
5. 真实 PowerShell 7 人工验收没有为本功能重跑，因为定时输入与帧记录都在无头宿主中完成，不改变真实控制台路径。

## 7. 结论

D91 第一阶段按计划完成：输入时间线与帧时间进入同一根虚拟时间轴，帧文件保持 D90 字节格式，查看器能定位帧、行、显示列和逐帧移动量，错误与退出码符合约定；Debug 与 Release 全量检查通过。交付内容可以直接用于 200 行应用的动画与 WASD 回归测试。
