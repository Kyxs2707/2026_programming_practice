# MYB 帧记录验收

本文记录 D90 帧记录契约的实现与验收结果：CLI 选项、无头虚拟屏幕、虚拟时钟、帧文件格式、黑盒驱动接入、内部/黑盒/CLI/驱动测试与全量 CI。记录日期：2026-12-09；分支：`feat/screen-frame-contract`。规则依据为[语言规范第 9.6 节](../specs/MYB语言规范.md)、[解释器设计帧记录宿主](../specs/MYB解释器设计.md#帧记录宿主)、[D90 讨论记录第 3.68 节](../specs/discussions/MYB语言设计讨论记录.md)与[帧记录契约计划](../plans/2026-12-09-MYB帧记录契约计划.md)。

## 1. 范围与决定

- v1 只记录版面文本，不记录颜色；颜色仍由 D87 的规范、内部测试与隐藏控制台检查覆盖。
- 尺寸可配置，默认 80×25；宽高各 1–1000，总单元不超过 100000。
- 虚拟时钟从 0 开始，`sleep_ms` 只推进虚拟时间，不真实等待。
- `--frames` 总是进入无头模式，不依赖 stdout 是否为控制台。
- 语言版本递增为 0.6，解释器版本为 `myb 0.8.0 (language 0.6)`；内置总数保持 37，不新增受保护名称。
- 帧文本总量上限 64 MiB；帧文件写入失败在程序成功时退出 3，程序已失败时保留首错与退出码。

## 2. 实现

| 层 | 实现 |
|---|---|
| CLI | `--frames <file>`、`--frames-size <WxH>`；顺序不限；`--check` 冲突、缺少 `--frames`、重复、尺寸格式或范围无效为用法错误 2 |
| 虚拟屏幕 | `src/platform/frame_screen.*` 维护可见/后台单元，复用 `console_layout` 裁剪与宽度规则；发布后才记录 |
| 宿主包装 | `src/platform/frame_host_io.*` 覆盖屏幕方法与 `now_ms`/`sleep_ms`，其余 I/O 转交；不触碰真实控制台 |
| 命名 | `src/platform/frame_contract.hpp` 统一尺寸与帧文本上限；不改变 VM、字节码、编译器或内置 |
| 写出 | 命令结束时通过 `write_text` 写原始 UTF-8 字节；运行时错误前已发布的帧保留 |
| 驱动 | `tools/run_blackbox.py` 增加 `frames_file`/`frames_size`；帧文件与 `expect_files` 逐字节比较，差异报告首个不同字节、行、帧与行号 |

帧文件示例（`--frames-size 8x3`，脚本画 `HI` 后发布）：

```text
myb-frames 1
frame 1 8x3
HI


```

每帧固定 3 行；示例中 `HI` 后的两个空行是帧的第 2、3 行，不是分隔符。

## 3. 自动检查结果

### 3.1 Debug

| 检查 | 结果 |
|---|---|
| 内部测试 | 201 项通过（新增 `frame_screen_render`、`frame_screen_publish`、`frame_clock`、`frame_host_delegation`、`frame_capacity`） |
| 驱动测试 | 73 项通过（新增 `frames_file`/`frames_size` 校验与帧差异定位） |
| CLI 测试 | 22 项通过（新增帧选项、零帧、运行时错误、默认尺寸、写入失败） |
| 默认黑盒 | 541 项通过（新增 `frames-` 前缀 13 项） |
| 日志 | `build/ci-logs/debug/ci.log` |

### 3.2 Release

| 检查 | 结果 |
|---|---|
| CLI 测试 | 22 项通过 |
| 默认黑盒 | 541 项通过 |
| 性能检查 | B01、B02 通过 |
| 测试隔离 | 45 条编译命令，无测试钩子或测试目录依赖 |
| 日志 | `build/ci-logs/release/ci.log` |

两条配置均以 `MYB CI Debug passed` / `MYB CI Release passed` 结束。调试构建未发现新增警告；Release 构建保持测试隔离。

## 4. 新增用例

| 层 | 用例 |
|---|---|
| 内部 | `frame_screen_render`（ASCII、中文、组合符、裁剪、安全区、行尾空格）、`frame_screen_publish`（发布/重复/丢弃/页面外）、`frame_clock`（起点/推进/饱和）、`frame_host_delegation`（转交与不触碰控制台）、`frame_capacity`（上限与错误） |
| 黑盒 | `frames-ascii-single`、`frames-cjk-width`、`frames-wide-clip`、`frames-combining`、`frames-multi-frame`、`frames-blank-frame`、`frames-unpublished-discard`、`frames-outside-page`、`frames-runtime-error`、`frames-virtual-clock`、`frames-stdin-poll`、`frames-size-80x25`、`frames-size-120x30` |
| CLI | 帧文件写出、零帧、用法与尺寸边界、默认 80×25、运行时错误保留、写入失败退出 3 |
| 驱动 | `frames_file`/`frames_size` 接受与拒绝、绝对路径传递、帧文件差异定位 |

帧差异定位由驱动自测验证：期望文件与实际的第一个不同处报告 `first difference at byte N, line L`，并在帧文件中追加 `frame F row R`。例如行 3 的不同会定位到 `frame 1 row 1`，避免只显示相同前缀。

## 5. 未覆盖项

1. 帧记录不保存颜色；颜色仅由 D87 的绘制规范、内部测试与隐藏控制台检查覆盖。若后续需要，按格式版本增加属性段。
2. 不记录真实终端的 ANSI 字节、光标、字体或窗口缩放；真终端交互与恢复仍由隐藏控制台检查负责。
3. 不支持非 Windows 后端；虚拟屏幕位于平台层，保留后续复用。
4. 不提供帧查看器、可配置虚拟起始时间或真实时间录制。
5. 超长运行的帧文本达到 64 MiB 后按资源错误终止；本轮不实现流式写出或分片文件。

## 6. 复现命令

```powershell
# Debug 全量
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64

# Release 全量
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64

# 只跑帧记录内部用例
& ./build/debug/myb_internal_tests.exe --case frame_screen_render
& ./build/debug/myb_internal_tests.exe --case frame_screen_publish
& ./build/debug/myb_internal_tests.exe --case frame_clock
& ./build/debug/myb_internal_tests.exe --case frame_host_delegation
& ./build/debug/myb_internal_tests.exe --case frame_capacity

# 只跑帧记录黑盒
python tools/run_blackbox.py --interpreter build/debug/myb.exe --manifest tests/blackbox/frames/manifest.json

# 手工查看两帧
& ./build/debug/myb.exe --frames-size 24x6 --frames build/frame-demo.txt examples/frame_contract.myb
Get-Content build/frame-demo.txt
```

## 7. 结论

D90 的帧记录核心按计划实现：屏幕发布可以在无头模式下逐字节比较，尺寸与虚拟时钟确定，黑盒驱动能定位到具体帧与行；默认非控制台行为与 D87–D89 的页面、输入、颜色和恢复语义不变。剩余工作是用该能力支撑不少于 200 行的 Agent 应用，并在应用测试中复用帧期望文件。
