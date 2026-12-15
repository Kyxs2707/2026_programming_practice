---
name: myb-script
description: 编写、修改、运行和验证 MYB 语言脚本时使用；同时覆盖仓库环境与只拿到发布包 myb.exe 的外部环境。
whenToUse: 当任务要求新建或修改 .myb 源文件、把逻辑翻译成 MYB、或用 MYB 编写应用、测试、性能脚本时；也适用于只拿到 myb.exe 与 SKILL.md 的发布环境。
---

# 编写 MYB 脚本

MYB 是小型解释型通用脚本语言：UTF-8 源码、支持多文件，普通变量动态绑定、结构字段显式类型，面向数据处理与终端交互应用。解释器为手写前端加字节码 VM。

本 skill 同时覆盖两种环境：

- **仓库环境**：有 `tools/`、`tests/`、`benchmarks/` 和构建产物；可做批量回归、隐藏控制台检查和性能归因。
- **发布环境**：只拿到 `myb.exe` 与运行库；没有 `tools/`、`tests/`，也不要求 Python。语言用法相同，验证用 `--check`、`--frames`、`fc /b`、`Get-Content -Encoding UTF8`、`assert`。

本 skill 与 `references/` 自成一套；仓库 `docs/` 是权威补充。只拿发布包时，跳过所有仓库路径，按第 1.3 节验证。

## 1. 运行环境与命令

下文用 `myb` 表示当前环境可用的解释器：仓库环境可用 `build\debug\myb.exe` 或 `build\release\myb.exe`；发布环境用同目录的 `myb.exe`。

### 1.1 先判断环境

```powershell
myb --version
myb --help
Get-Command myb
Test-Path .\myb.exe
Test-Path .\build\release\myb.exe
Test-Path .\tools\frames.py
Test-Path .\tests\blackbox\manifest.json
```

- 找到 `tools/`、`tests/`、`benchmarks/`：按仓库环境使用，工具命令可用。
- 只有 `myb.exe` 与运行库：按发布环境使用，不执行 `tools/` 下的命令。
- 下文未特别说明时，`myb` 可由实际路径替换。

### 1.2 两种环境的能力

| 能力 | 仓库环境 | 发布环境 |
|---|---|---|
| 运行脚本、`--check`、`--frames`、`--frame-times`、`--input-script` | 有 | 有 |
| `frames.py list/show/diff` | 有 | 无；用 `Get-Content -Encoding UTF8`、`fc /b` |
| `run_blackbox.py` 批量回归 | 有 | 无；用 `assert`、期望文件、`fc` |
| `verify_console.py` 隐藏控制台 | 有 | 无；用真实终端手工验证 |
| `benchmark.py`、`opcode_stats.py` | 有 | 无；只做简单计时，不做仓库级归因 |
| `ci.ps1`、`verify_build.ps1` | 有 | 不适用 |

### 1.3 发布包最小集

发布包包含：

- `myb.exe`；
- 三个 GCC 运行库 DLL；
- `SKILL.md` 与 `references/`（5 个文件）；
- 可选：示例脚本、语言规范副本。

发布包不包含 `tools/`、`tests/`、`benchmarks/`。使用时不需要 Python、PowerShell 7 或 MSYS2；Windows 的 `fc /b` 与 PowerShell 的 `Get-Content -Encoding UTF8` 足够做逐字节比较。

只拿发布包时的验证配方：

```powershell
myb --check .\script.myb
cmd /c "myb .\script.myb > .\actual.txt"
# 按规范手写 expected.txt
fc /b .\actual.txt .\expected.txt

myb --frames .\out.frames --frames-size 80x25 .\script.myb
Get-Content -Encoding UTF8 .\out.frames
```

PowerShell 的 `>` 可能改变编码；需要逐字节比较时用 `cmd /c` 重定向，再用 `fc /b`。帧文件是 UTF-8，用 `Get-Content -Encoding UTF8` 读取。

### 1.4 常用命令

在脚本所在目录执行：

```powershell
myb .\hello.myb          # 运行脚本
myb --check .\hello.myb  # 加载阶段检查，不执行
myb --version            # myb 0.9.0 (language 0.7)
myb --help
```

- `--check` 完成入口文件与全部导入文件的词法、语法、全文件结构检查、字节码生成与核验；成功无输出、不读 stdin、不执行模块顶层代码。名称、类型、范围、算术与 I/O 错误只在执行路径出现，`--check` 通过不等于能运行成功。
- 退出码：`0` 成功；`1` 前端、结构、运行错误或程序内 I/O 失败（含导入文件读取失败）；`2` 用法错误或入口文件读取失败；`3` 宿主资源或内部故障（含导入链深度超限）。
- stdout 只放程序输出；诊断写入 stderr，格式为 `文件:行:列: 阶段 error [类别]: 原因`，运行错误附 `  at 函数 (调用处)` 调用栈。
- stdin 默认按行读取 UTF-8；控制台交互用 `read_key()` 一次读取一个按键，不需要回车。用管道提供输入：

```powershell
"第一行`n第二行" | myb .\script.myb
```

- 脚本内 `read_text`/`write_text` 等内置的相对文件路径按启动时工作目录解析；`import` 的相对路径按当前源文件所在目录解析（见 3.2 节）。源码入口只接受一个文件；`--frames`、`--frame-times`、`--input-script` 等宿主选项另计。MYB 程序没有 argv，参数通过 stdin 或文件传入。
- 仓库环境缺少 `build/debug/myb.exe` 时重新构建：`pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64`。该命令会重建并跑全量测试，只在必要时使用；已有 `build/release/myb.exe` 时优先用它。发布环境不需要这一步。

脚本放在哪里：

| 用途 | 位置 |
|---|---|
| 临时试验、调试、验证 | 仓库用 `tmp/`；发布环境用任意工作目录 |
| 教学示例 | 仓库用 `examples/`；发布包可附 `examples/` |
| Agent 应用（课程要求不少于 200 行） | 仓库用 `apps/<应用名>/`；发布环境放任意目录并附运行说明 |
| 黑盒测试用例 | 仅仓库：`tests/blackbox/<分组>/cases/<名称>.myb`，并在同组 `manifest.json` 登记 |
| 性能对比用例 | 仅仓库：`benchmarks/cases/<名称>/`，格式见 `docs/guides/性能测试指南.md` |

## 2. 编写流程

1. 明确输入、输出与验收方式：交互输入、文件输入、期望输出、错误输入的处理。
2. 按需读参考：语法与语义见 `references/语言参考.md`；用内置函数与 I/O 前读 `references/内置函数.md`；写完整应用前读 `references/应用示例.md`；排查错误读 `references/诊断与限制.md`。
3. 设计数据与函数：`struct` 表示记录，`Array` 表示集合，`fn` 拆分步骤，顶层 `let` 保存配置和状态。
4. 先写可运行主干，再逐步加功能。每个阶段用 `--check` 加一次实际运行验证。
5. 用 `assert(条件, "说明")` 检查关键结果；程序逻辑尽量放进函数，便于从测试脚本重放。
6. 覆盖边界与错误路径：空输入、非法输入、极值、文件不存在、stdin 提前结束。
7. 交付前运行最终版本，记录命令、输入、输出与退出码；清理 `tmp/` 中不再需要的试验文件。

## 3. 语言必知规则

### 3.1 程序组成与词法

- MYB 程序由一个入口文件和它直接或间接导入的源文件组成。入口文件由命令行指定；导入文件由入口或其它导入文件中的 `import` 顶层项引入。被导入文件与入口文件语法相同，可以包含任意顶层项，也可以单独作为入口运行。
- 每个源文件由顶层函数声明、顶层结构声明、导入声明和可执行语句组成，按源码顺序执行。函数与结构只能写在顶层，且先登记后执行：支持前向调用、递归和相互递归。没有 `main` 要求；名为 `main` 的函数也要显式调用。
- 简单语句以 `;` 结束；代码块用 `{}`，缩进不决定块结构。`#` 开始单行注释；`//` 是整除运算符，不是注释。
- 标识符按 Unicode 15.1.0 判定：首字符为 `XID_Start` 或 ASCII 下划线 `_`，后续字符为 `XID_Continue`；名称按精确码点区分大小写，不做 Unicode 规范化。中文、日文、韩文、希腊字母等可直接用作名称，但以下三类码点不能用于标识符：E1 不可见变体与连接符、E2 与统一汉字重复的兼容汉字、E3 全角 ASCII 变体；报错与替代写法见 `references/诊断与限制.md`。关键词共 16 个，不能作任何自定义名称（含结构字段名）：`let fn struct if else while for in return break continue do true false null import`。
- 字符串用单引号或双引号，不能跨行，转义为 `\n \r \t \\ \" \'` 和 `\u{HEX}`（1–6 位十六进制 Unicode 标量）。
- 整数为十进制（前导零仍是十进制）；浮点须小数点两侧都有数字，或带 `e/E` 指数。`.5`、`1.`、`1e`、`12abc`、`0x12`、`1_000` 都非法。恰好 `-9223372036854775808` 可写。
- 源码 UTF-8，允许开头一个 BOM；LF、CRLF、单独 CR 都算换行。
- 实现限制：AST 根到叶最多 1024 个真实节点（按每个源文件计算），解析递归深度最多 4096，导入链深度最多 256 层，Windows 主线程栈 reserve 8 MiB。实测加载阶段边界：左结合表达式链约 1020 个 `+`、`else if` 约 1022 个分支、嵌套块约 1023 层、嵌套分组约 1021 层、嵌套调用约 1020 层。超限在加载阶段拒绝，退出码 3。长逻辑要拆成临时变量、函数或循环。

### 3.2 多文件导入

```myb
# main.myb
import "lib/mathx.myb";

print("main：开始");
let total = sum_to(limit);
print(total);
```

```myb
# lib/mathx.myb
import "config.myb";

fn sum_to(n) {
    let total = 0;
    for (let i in range(1, n + 1)) {
        total += i;
    }
    return total;
}

print("mathx：已加载");
```

```myb
# lib/config.myb
let limit = 5;
print("config：已加载");
```

预期输出：

```text
config：已加载
mathx：已加载
main：开始
15
```

- 语法：`import "路径";`，路径是单个非空字符串字面量，支持字符串转义；不能是表达式或字符串拼接。`import` 只能直接写在文件顶层，可位于顶层任意项之间。import 是顶层项，不是表达式，没有值。
- 执行顺序：首次执行到某个 `import` 时，内联执行被导入文件的顶层代码一次，完成后继续当前文件；重复导入、菱形依赖都只执行一次。函数与结构全程序预登记，跨文件前向调用有效；入口可以在 import 之前调用被导入文件定义的函数，但读取其顶层 `let` 仍须先执行到 import。
- 导入图必须无环（含入口文件被自己直接或间接导入）；环在加载阶段拒绝，不执行任何语句。
- 名称规则：所有文件共享一个扁平全局命名空间，顶层 fn、struct、let 名称属于同一全局集合；跨文件重名、与内置或基础类型重名在加载阶段拒绝。不做模块可见性检查：被导入文件可以引用任何已加载文件（含入口文件）的全局名；模块顶层 `let` 是普通全局绑定，执行到该语句时建立。
- 路径：导入路径相对当前源文件所在目录解析；入口文件的命令行路径仍相对启动工作目录。支持绝对路径；不自动补扩展名、不搜索路径、不展开环境变量。同一文件按解析后的绝对路径去重。
- 37 个内置函数保持全局 prelude：始终可用、名称受保护，不需要 import，也不能被 import 遮蔽。
- 错误边界：导入文件缺失/不可读/非法 UTF-8/语法或结构错误/环/跨文件声明冲突都在加载阶段拒绝，退出码 1（入口文件读取失败才是退出码 2），不产生任何输出；模块顶层代码发生运行时错误时，执行到该 import 停止整个程序，之前输出保留，后续语句与 import 不再执行。`--check` 检查整个导入闭包，不执行顶层代码。

### 3.3 值、类型与运算

- 八类值：`Int64`、`Float64`、`Bool`、`String`、`Null`、`Array`、命名结构实例、`Range`。普通变量、形参、数组元素动态绑定，可改绑不同类型；结构字段按声明类型检查。`Range` 是 `range(...)` 返回的不可变惰性整数区间，不是 Array。
- 运算优先级从高到低：后缀（调用、`.字段`、`[索引]`、`[:]`、后缀 `++`/`--`）→ 一元 `+ - !` 与前缀 `++`/`--` → `* / // %` → `+ -` → 比较（`< <= > >= == !=`，一次只能一个）→ `&&` → `||`。禁止 `a < b < c`，需用括号分组。
- `/` 恒得 `Float64`；`//` 与 `%` 只接受两个 `Int64`。整数商向下取整，余数与除数同号；每次整数运算检查溢出，除零、整数溢出、`MIN // -1`、非有限浮点结果都报错。
- `+` 只表示数值相加或两个 `String` 拼接；数组与 Range 不能 `+`；数值与字符串不隐式转换。
- `==`/`!=` 对基本值按值比较（Int64/Float64 按精确数值），对 Array/结构按对象身份比较，对 Range 按 `(start, end, step)` 三元组比较。大小比较只接受数值组合或两个 String（按 Unicode 码点字典序），Range 不参与大小比较。
- `&&`、`||` 的操作数与 `if`/`while`/`do-while` 条件必须是 `Bool`，没有真值转换；`&&`/`||` 短路求值，结果仍为 `Bool`。
- 提供六种复合赋值语句 `+= -= *= /= //= %=`，顺序是先读目标、再求右侧、运算后写回；只有 `+=` 允许两个 String。普通赋值不是表达式，不能链式赋值；没有三元表达式。
- `++`/`--` 是表达式，可用于赋值右侧、实参、条件和下标：前缀 `++i` 返回新值，后缀 `i++` 返回旧值；只接受 Int64 与 Float64。

### 3.4 语句与控制流

```myb
let name;                      # 声明未初始化绑定
let count = 0;                 # 声明并初始化
name = "就绪";                 # 赋值目标是变量、数组元素或结构字段
let values = [1, 2];
values[0] = 10;

fn demo(flag, other) {
    if (flag) {
        count += 1;
    } else if (other) {
        count += 2;
    } else {
        count += 3;
    }
    while (count < 10) {
        count++;
    }
    for (let item in values) {
        count += item;
    }
    return count;
}

print(demo(false, true));
print(name);
```

预期输出：

```text
22
就绪
```

`return;` 只能出现在函数体；`break;`/`continue;` 只能作用于当前函数内词法包围它们的循环。

- `for` 只有 `for (let 变量 in 来源)` 一种形式，来源可以是 Array、String 或 Range；没有 C 风格 `for`，计数循环用 `while`、`do-while` 或 `for ... in range(...)`。
- `for` 的来源表达式只求值一次并保留对象；循环变量每轮新建，重绑循环变量不写回容器；遍历 Array 按槽位、String 按码点、Range 按 Int64 区间值。
- `do { ... } while (cond);` 至少执行一次循环体：先执行体，再在循环体块外求 Bool 条件；continue 跳到条件求值，break 不再求条件。条件看不到循环体内 `let`，条件变量应在 `do` 之前声明；结尾分号必须写。
- 活动遍历期间，任何别名、字段或函数参数都不能增删被遍历的 Array（`append`、`insert`、`pop`、`remove_at` 都会报 `[IterationMutation]`）；替换元素内容允许。过滤或删除元素时先构建新数组，不要边遍历边删。Range 与 String 不可变，不受增删限制。
- 循环变量在循环结束后不可见；循环体最外层不能再次 `let` 同名变量（内层块可以遮蔽）。

```myb
let sum = 0;
for (let i in range(1, 5)) {
    sum += i;                  # 1 + 2 + 3 + 4
}
print(sum);                    # 10

let n = 0;
do {
    n++;
} while (n < 3);
print(n);                      # 3

let values = [10, 20];
let k = 0;
values[k] += 5;
print(values[0]++);            # 15，返回旧值
print(values[0]);              # 16
```

### 3.5 函数

```myb
fn add(a, b) {
    return a + b;
}
```

- 顶层声明，固定个数位置参数，无参数类型、返回类型、默认值、命名参数或可变参数；没有函数值、闭包、嵌套函数、重载或方法。
- 调用先检查目标与参数个数，再从实参从左到右求值；参数独立绑定，重绑形参不影响调用者，修改共享对象内容可见。
- `return;` 或执行到函数末尾返回 `null`；表达式语句丢弃结果，不隐式返回。
- 用户函数只有固定形参；函数、结构、内置名称都是受保护名称：声明同名变量或参数会在加载阶段被拒绝；把函数名、结构名或内置名当变量值读取或赋值，会在执行到该处时报 `[Name]`，未执行路径不报错。不同全局名称之间不能重名。

### 3.6 作用域与动态绑定

- 名称按词法作用域查找：当前块 → 外层块 → 函数体最外层与参数 → 全局。不访问调用者局部变量。
- `let` 在执行到该语句时建立新绑定；同一作用域不能重复声明，内层块可遮蔽外层。
- 新绑定先建立、后求初值：`let x = x + 1;` 读取的是新的未初始化 x，报 `[Uninitialized]`。`let x;` 合法，读取未初始化绑定报错，赋值可完成初始化。
- 赋值更新最近可见的已有绑定（包括全局），不会自动创建变量；给未声明名称赋值报 `[Name]`。函数形参与函数体最外层同一声明作用域。
- 同一 `let` 语句可以在循环中每轮重新执行，每轮建立新绑定；禁止的是同一作用域内出现两条同名声明语句，与执行次数无关。

### 3.7 数组、字符串与切片

- Array 可增长、元素类型混合、可嵌套；`len` 返回元素数。单个索引合法范围为 `-n <= i < n`，负值换算为 `n+i`；越界报 `[Range]`。单索引写入不会自动追加。
- String 不可变，按 Unicode 码点计长度、索引和遍历；`text[i]` 返回一个码点组成的 String，不能用索引或切片写入字符串。
- 切片 `seq[start:end]` 左闭右开，端点可省略（`seq[:]`、`seq[2:]`、`seq[:2]`），负端点先加长度再限制在 `[0, n]`；处理后 `start >= end` 返回空序列。
- 普通赋值、传参和返回都共享 Array/结构对象；`b = a` 与 `a` 是同一对象。`a[:]` 只新建外层浅拷贝，内部对象仍共享；`deep_copy(a)` 生成与原对象图隔离、保留内部共享和循环的副本。

### 3.8 Range（惰性整数区间）

`range(...)` 返回不可变 Range 值，不是 Array：保存 start、end、step 三个 Int64，生成左闭右开 `[start, end)` 的惰性区间，不建元素数组。允许 1、2、3 个参数：

```myb
for (let i in range(5)) { ... }              # 0, 1, 2, 3, 4
for (let i in range(1, 5)) { ... }           # 1, 2, 3, 4
for (let i in range(10, 0, -2)) { ... }      # 10, 8, 6, 4, 2
print(len(range(0, 6, 2)));                  # 3
print(range(0, 3, 2) == range(0, 4, 2));     # false，按三元组比较
print(range(2, 0, -1));                      # range(2, 0, -1)
```

- 三个参数都必须是 `Int64`；step 不能为 0（报 `[Range]`）；空区间返回空结果，不报错。
- Range 只能用于 `for` 来源、显示、`==`/`!=`、`len`、`deep_copy`（返回同一个值）、变量/数组元素/函数参数与返回值。
- 不支持索引、切片、字段访问、算术与大小比较；写 `range(0, 3)[0]` 或 `range(0, 3) + 1` 报 `[Type]`。不能作为结构字段类型。
- 循环变量是 `Int64`；`range` 不检查元素个数，超大区间可以构造但循环不会自行结束；`len` 在个数超过 Int64 上限时报 `[Range]`。

### 3.9 结构

```myb
struct Point {
    x: Int64;
    y: Float64;
    note: String?;
}

let point = Point { y: 2, x: 1, note: null };
point.x = 7;
```

- 字段类型只能是 `Int64`、`Float64`、`Bool`、`String`、`Array` 或已登记结构名，可加一个 `?` 表示可空（接受该类型值或 `null`）。
- 构造 `Type { 字段: 值, ... }` 必须填写全部字段各一次，顺序任意，按源码顺序求值；未知、重复或缺失字段在执行路径报错（空构造已登记结构）。
- 写入检查：`Float64` 字段接受 `Int64` 并提升；`Int64` 字段不接受浮点值，需先 `int()`；`Array` 字段只检查是数组，不限制元素类型。
- 结构按身份判等；字段集合固定，不能动态增删。显示按字段声明顺序。

### 3.10 内置函数（37 个）

| 函数 | 用途与返回值 |
|---|---|
| `len(value)` | Array 元素数、String 码点数或 Range 元素个数，返回 `Int64` |
| `range(end)`、`range(start, end)`、`range(start, end, step)` | 1–3 个 `Int64`，返回不可变 Range；左闭右开，step 默认 1，step 0 报 `[Range]` |
| `append(array, value)` | 末尾追加，返回 `null` |
| `insert(array, index, value)` | 指定位置前插入，返回 `null`；位置为 `Int64`，负值加长度 |
| `pop(array)` | 删除并返回末元素，空数组报错 |
| `remove_at(array, index)` | 删除并返回指定索引元素 |
| `deep_copy(value)` | 生成隔离副本，保留内部共享与循环；Range 不可变，返回同一个值 |
| `print(value)` | 输出显示文本并换行，刷新 stdout，返回 `null` |
| `write(value)` | 同 `print` 但不换行，返回 `null` |
| `read_line()` | 读一行 UTF-8 stdin，去掉行尾 LF 或 CRLF（行内单独 CR 保留）；EOF 返回 `null`，空行返回 `""` |
| `int(value)` | Int/Float/String 转 `Int64`，失败报错 |
| `float(value)` | Int/Float/String 转 `Float64`，失败报错 |
| `str(value)` | 按显示规则转 `String` |
| `try_int(text)` | 仅 String，解析失败返回 `null` |
| `try_float(text)` | 仅 String，解析失败返回 `null`，下溢归零仍成功 |
| `assert(condition, message)` | 严格两参数 `Bool`、`String`；假时产生断言错误 |
| `read_text(path)` | 整文件 UTF-8 读取，去开头一个 BOM，保留换行 |
| `write_text(path, text)` | 创建或覆盖 UTF-8 文件，不添加 BOM，不转换换行 |
| `split(text, separator)` | 按非空分隔符拆分，保留空片段，返回新数组 |
| `join(parts, separator)` | 全部元素为 String 的数组连接成 String |
| `trim(text)` | 去掉首尾 ASCII 空白，内部不变 |
| `split_lines(text)` | 按 CRLF/LF 拆行，保留内部空行，末尾单个换行不多产生空行 |
| `sqrt(value)` | Int64/Float64 → `Float64` 平方根；Int64 先提升；负值报 `[Arithmetic]` |
| `rand_int(low, high)` | 两个 `Int64`，返回闭区间 `[low, high]` 内的均匀 `Int64`；`low > high` 报 `[Range]` |
| `seed(value)` | 一个 `Int64`，重置会话级伪随机序列并返回 `null`；相同种子产生相同序列 |
| `read_key()` | 阻塞读取一个按键，返回 String；EOF 返回 `null`，控制台不需要回车 |
| `screen_begin()` | 进入独立页面并隐藏光标，保存属性和代码页；非控制台为空操作 |
| `screen_end()` | 退出独立页面，恢复光标、属性和代码页；未进入页面时为空操作 |
| `screen_clear()` | 用默认颜色清空可见区并把光标移到左上；非控制台为空操作 |
| `screen_size()` | 当前可见区 `[宽, 高]` 两个 Int64，均至少为 1；非控制台返回 `[80, 25]` |
| `screen_draw(row, col, text, fg, bg)` | 在 0 基位置用 0–15 颜色画一行；越界按显示宽度裁剪，不换行 |
| `screen_flush()` | 把后台缓冲的当前画面一次发布到可见页面；页面外与非控制台为空操作 |
| `poll_key()` | 非阻塞读取一个按键，返回 String；没有事件或 EOF 返回 `null` |
| `key_down(key)` | 当前是否按住该键；未知键名或非控制台返回 `false` |
| `now_ms()` | 单调毫秒时钟，返回 Int64；原点不固定 |
| `sleep_ms(ms)` | 至少等待指定毫秒，返回 `null`；负数报 `[Range]` |
| `text_width(text)` | 按终端显示列宽返回 Int64；CJK 等 2 列、组合符 0 列 |

表中的“非控制台”行为均指未启用 `--frames` 的默认宿主；`--frames` 的虚拟屏幕、配置尺寸与输入脚本见 3.12、3.13 节。

显示要点：`print` 输出 `str(value)` 加换行；根 String 原样输出，数组/结构内部的 String 带双引号并转义；Float64 正零 `0.0`、负零 `-0.0`，`-4 <= e < 16` 用定点形式，否则用 `1e+16`、`1e-5` 形式；结构按声明顺序显示；Range 显示为 `range(start, end, step)`；对象图循环显示 `<cycle>`。

### 3.11 控制台交互与实时循环（D87、D88、D89）

七个控制台内置扩展全局 prelude，不改变文法与值类型。它们在真实 Windows 控制台提供完整效果；默认宿主下 stdin 或 stdout 不是控制台时按非控制台规则降级，游戏逻辑仍可自动测试。`--frames` 选择的是帧记录宿主，屏幕方法写入虚拟屏幕而不是空操作，见 3.12 节。

| 键名 | 来源 |
|---|---|
| 可打印非空白 ASCII | 返回原字符，字母统一小写 |
| 其他字符键 | 返回该字符的 UTF-8 文本 |
| `enter`、`space`、`tab`、`esc`、`backspace` | Enter、空格、Tab、Esc、退格 |
| `delete`、`insert`、`home`、`end`、`page_up`、`page_down` | 对应功能键 |
| `up`、`down`、`left`、`right` | 方向键 |
| `f1`–`f12` | 功能键 |
| `unknown` | 无法命名的控制字符 |

修饰键、锁定键、输入法处理键等无字符事件不会产生返回值，`read_key()` 继续等待下一个字符或命名键。

管道输入按 UTF-8 读取一个码点：CR/LF 映射为 `enter`，Tab 为 `tab`，Esc 为 `esc`，U+0008/U+007F 为 `backspace`，空格为 `space`，其他控制字符为 `unknown`；方向键转义序列不解释为功能键。`read_key()` 与 `read_line()` 共用输入缓冲，EOF 返回 `null`。

最小游戏循环：

```myb
screen_begin();
let size = screen_size();
let x = 1;
let y = 2;
let running = true;
while (running) {
    screen_clear();
    screen_draw(0, 0, "WASD 移动，Q 退出", 15, 0);
    screen_draw(y, x * 2, "玩", 14, 1);
    screen_flush();   # 整帧一次发布，终端不会先看到空白画面
    let key = read_key();
    if (key == null) {
        running = false;
    } else if (key == "w" && y > 1) {
        y -= 1;
    } else if (key == "a" && x > 1) {
        x -= 1;
    } else if (key == "s" && y < size[1] - 2) {
        y += 1;
    } else if (key == "d" && (x + 1) * 2 + 2 < size[0]) {
        x += 1;
    } else if (key == "q") {
        running = false;
    }
}
screen_end();
```

- `screen_begin()` 进入独立页面，隐藏光标、清屏并设置 UTF-8 输出代码页；`screen_end()` 恢复进入前的页面、光标、模式、属性和代码页。同一会话只支持一层页面；重复调用或未进入页面时为空操作，默认宿主下非控制台为空操作。
- `screen_clear()` 用默认颜色清空可见区，光标回到左上；`screen_size()` 用 `[宽, 高]` 两个 Int64 报告可见区，每次调用重新查询，均至少为 1。
- 页面内 `screen_clear()` 与 `screen_draw()` 只修改后台缓冲；必须调用 `screen_flush()` 才把完整画面一次发布到可见页面。两次发布之间可见画面不变，`read_key()` 不会隐式发布，`screen_end()` 丢弃未发布的画面。
- `screen_draw(row, col, text, fg, bg)` 的 `row`、`col` 从 0 开始，`fg`、`bg` 取 0–15。它只画一行，不解析 `\n`、`\t` 等转义；安全区为列 `0..width-2`、行 `0..height-2`，最后一列和最后一行保持空白。越界按显示宽度裁剪，不换行、不滚动、不拆分宽字符，放不下的宽字符整体不绘制；文本含 U+0000–U+001F 或 U+007F 报 `[Range]`，颜色越界报 `[Range]`。
- 颜色 0–15 依次为黑、深蓝、深绿、深青、深红、深紫、深黄、浅灰、深灰、蓝、绿、青、红、紫、黄、白。
- 显示宽度：CJK、假名、谚文和全角形式占 2 列；组合符占 0 列；其他字符（含 emoji 与未知码点）占 1 列。中文每个格子占两列时，列坐标为 `格子列 * 2`。
- 默认宿主下非控制台：`read_key` 从 stdin 读一个 UTF-8 码点，EOF 返回 `null`；`screen_begin`、`screen_end`、`screen_clear`、`screen_flush` 为空操作；`screen_size` 返回 `[80, 25]`；`screen_draw` 完成参数检查后为空操作。`--frames` 的帧记录宿主例外，见 3.12 节。
- Ctrl+C 不作为 `read_key` 的返回值，按现有控制台中断语义退出并恢复页面。错误类别：参数类型 `[Type]`，颜色或文本字符 `[Range]`，控制台模式、读取、绘制、尺寸查询或发布失败 `[IO]`，管道非法 UTF-8 `[Encoding]`，分配失败为资源错误（退出码 3）。
- 完整接口、边界与管道测试示例见 `references/内置函数.md` 第 11 节。

实时循环（30 fps 字符动画）使用另外五个内置：

| 接口 | 用途 |
|---|---|
| `poll_key()` | 非阻塞取键；没有事件或 EOF 返回 `null`，不切换输入模式 |
| `key_down(key)` | 查询按键是否按住；失焦、页面退出、Ctrl+C 与错误恢复时清空 |
| `now_ms()` | 单调毫秒，用于动画、冷却、倒计时和帧间隔 |
| `sleep_ms(ms)` | 至少等待；负数 `[Range]`；页面期间计时精度 1 ms，退出恢复 |
| `text_width(text)` | 显示列宽；用于逐字显示、换行与对齐；控制字符 `[Range]` |

30 fps 循环骨架：

```myb
screen_begin();
let next = now_ms() + 33;
let running = true;
while (running) {
    let key = poll_key();
    while (key != null) {
        if (key == "q") {
            running = false;
        }
        key = poll_key();
    }
    let now = now_ms();
    let x = (now // 33) % 40;       # 示例位置按墙钟计算
    screen_clear();
    screen_draw(0, 0, "30 fps 字符动画", 15, 0);
    screen_draw(2, x, "#", 10, 0);
    screen_flush();
    now = now_ms();
    if (now < next) {
        sleep_ms(next - now);
    }
    next = next + 33;               # 固定截止时间，不追帧
}
screen_end();
```

- 不用 `print`/`write` 画页面；安全区仍是最后一列和最后一行不画。页面内默认整帧重绘，增量绘制要先擦除旧位置；`screen_flush` 只发布脏行，可见结果不变。
- 动画时长按墙钟毫秒（采样例默认 180 ms、远距离上限 250 ms）；动画期间输入用长度为 1 的队列暂存，结束后处理。按住连续移动用 `key_down`，不要依赖自动重复次数。
- 逐字剧情按 `text_width` 与 40 ms/字符推进；任意键跳过。冷却/倒计时按 `now_ms` 计算，不按帧数。
- 默认宿主下（未启用 `--frames`），非控制台：`poll_key` 读 stdin 当前可读的一个码点，无数据返回 `null`；`key_down` 恒为 `false`；`now_ms`/`sleep_ms` 正常可用；`text_width` 同一规则。测试宿主可注入虚拟时钟，内部测试不等待真实时间。`--frames` 使用帧记录宿主，屏幕与 `read_key`/`poll_key`/`key_down` 的输入来源另见 3.12、3.13 节。
- 错误：参数类型 `[Type]`；负数等待与 `text_width` 控制字符 `[Range]`；控制台读取、计时或等待失败 `[IO]`；管道非法 UTF-8 `[Encoding]`。页面退出、错误与 Ctrl+C 都恢复输入模式、计时精度与按键状态。
- 完整样例见 `examples/console_realtime.myb`；它会写出 `console_realtime_frames.txt` 与摘要，供帧间隔验收。

### 3.12 帧记录（D90）

`--frames <file>` 与 `--frames-size <WxH>` 让解释器进入无头帧记录模式，把每次实际改变可见画面的 `screen_flush` 写成文本，用于逐字节比较和提交前查看画面。它不改变脚本语法；`--frames` 总是无头，即使 stdout 是控制台。

```powershell
myb --frames-size 24x6 --frames .\tmp\frames.txt .\tmp\game.myb
Get-Content -Encoding UTF8 .\tmp\frames.txt
```

- 默认尺寸 80×25；宽高 1–1000，总单元不超过 100000。`--frames` 与 `--check` 不能同时使用；`--frames-size` 必须与 `--frames` 一起使用；尺寸写小写 `x`。
- 文件以 `myb-frames 1` 开始；每帧为 `frame <序号> <宽>x<高>` 加固定 H 行；UTF-8、LF、无 BOM。行文本省略宽字符续格，组合符跟随基字符，去掉行尾 U+0020；最后一列/行保持空白；v1 不记录颜色。
- 只有成功且实际改变可见画面的发布记帧；`screen_begin` 的初始空白、未发布内容、`screen_end` 丢弃的内容、页面外发布都不记；重复发布不产生新帧。
- 虚拟时钟从 0 开始，`sleep_ms` 只推进时间、不真实等待；适合逐帧测试动画。未 `seed` 的随机、真实文件与环境仍是变量。
- 程序成功但帧文件写不出时退出 3；程序已失败时保留原错误与退出码。帧文本总量上限 64 MiB；零帧时文件只有 `myb-frames 1` 一行。

最小例子：脚本执行 `screen_begin(); screen_draw(0, 0, "HI", 15, 0); screen_flush(); screen_end();`，用 `--frames-size 8x3` 得到：

```text
myb-frames 1
frame 1 8x3
HI


```

写测试时先按规范手写期望帧，再用 `expect_files` 比较；不要运行解释器生成期望文件。黑盒 manifest 用 `frames_file` 与可选 `frames_size`，失败会报告首个不同字节、行、帧序号与行号。

`tools/frames.py` 是仓库工具；发布环境没有它时，直接用 `Get-Content -Encoding UTF8` 读帧文本，用 `fc /b` 比较帧文件。帧文本本身是规范化的可读文本，不依赖工具。

### 3.13 定时输入与动画回看（D91）

`--input-script <file>` 按虚拟毫秒投递按键，`--frame-times <file>` 记录每帧的虚拟毫秒，`tools/frames.py` 离线回看帧与时间。输入脚本是宿主测试接口，不是 MYB 语法；两个选项都必须与 `--frames` 同时使用。

输入脚本每行一个事件：

```text
# 时间单位：虚拟毫秒
100 x tap
300 w down
900 w up
```

- 时间为非负十进制 Int64；文件必须按时间不减，同一时间按文件顺序投递。
- 动作：`down` 进入按住状态并交出一个按键；`up` 只退出按住状态；`tap` 只交出一个按键，不保持按住。
- 键名与 `read_key` 相同：ASCII 字母用小写；命名键为 `enter`、`space`、`tab`、`esc`、`backspace`、`delete`、`up`、`down`、`left`、`right`、`home`、`end`、`page_up`、`page_down`、`insert`、`f1`–`f12`；其他键写单个可打印字符。`read_key` 可能返回的 `unknown` 不能作为输入脚本键名，需要该返回值时用管道或真实控制台构造。
- `#` 开头的行与空行忽略。未知键名、未知动作、非法时间、顺序错误等脚本内容错误以用法错误 2 退出，并在诊断中给出脚本路径与 1 基行号；脚本读取失败或 UTF-8 解码失败也以用法错误 2 退出，但只报告脚本路径，不附带行号。
- 启用后，`read_key` 在没有待交出按键时把虚拟时间推进到下一个事件；`poll_key` 只投递当前到期事件、不推进时间；`key_down` 只更新按住状态、不消耗待交出按键。未启用时三个接口行为不变。
- 脚本若从不推进虚拟时间（不调用 `now_ms`、`sleep_ms`，也不调用会推进时间的 `read_key`），只有 `at == 0` 的事件生效。

帧时间旁文件与帧文件逐帧对应：

```text
myb-frame-times 1
frame 1 0
frame 2 33
```

- 帧号从 1 开始，时间为该帧发布时的虚拟毫秒，单调不减；零帧时只有文件头。
- 与帧文件一起写出；程序成功但时间文件写不出时退出 3，程序已失败时保留原错误与退出码。帧文件本身仍保持 D90 的 `myb-frames 1` 格式。

录制与回看：

```powershell
myb --frames .\tmp\walk.frames --frames-size 80x25 `
    --frame-times .\tmp\walk.times --input-script .\tmp\walk.input .\tmp\walk.myb
python tools\frames.py list .\tmp\walk.frames --times .\tmp\walk.times
python tools\frames.py show .\tmp\walk.frames --times .\tmp\walk.times --frame 12
python tools\frames.py diff .\tmp\walk.frames --times .\tmp\walk.times --track "@"
```

- `list` 给出帧号、尺寸、虚拟毫秒与非空行数；`show` 给出行号与显示列号；`diff` 报告相邻帧变化的行、显示列与文本，`--track` 额外给出指定字符的位置与逐帧变化。
- 显示列按语言规范第 9.4.4 节计算，与 `text_width` 一致；工具只读文件，不运行解释器。
- 发布环境没有 `frames.py` 时，用 `Get-Content -Encoding UTF8` 看帧文本与帧时间，用 `fc /b` 比较两个文件；`--frames`、`--frame-times`、`--input-script` 都在 `myb.exe` 内。
- Agent 工作流：先写输入时间线，再录帧，用 `list` 看帧数与时长，用 `diff --track` 看何时开始移动、每帧几格、何时停止，必要时用 `show` 看单帧。完整样例见 `examples/animation_walk.myb` 与 `examples/animation_walk.input`。
- 黑盒 manifest 用 `input_script` 指定隔离目录内的输入脚本目标（内容用 `files` 从 fixtures 复制），用 `frame_times_file` 指定输出目标；两个文件都用 `expect_files` 逐字节比较。
- 真实时间记录与 `replay` 属于第二阶段，不在默认 CI 中。

### 3.14 错误阶段

- 加载阶段（`--check` 可发现）：词法/语法错误、标识符使用 E1/E2/E3 排除字符、非法声明位置、重复声明、受保护名称冲突、未知字段类型、`break`/`continue` 不在循环、`return` 不在函数、复合赋值或自增自减的非法目标（含 `i++++`、`++i++`、`i++ = 1`）、导入文件缺失/不可读/非法 UTF-8/导入环/跨文件声明冲突等。任何此类错误都不执行任何语句，包括错误之前的输出。
- 运行时（按实际执行路径）：未声明名称、未初始化、类型不匹配、索引越界、算术错误、遍历中改长度、断言失败、文件 I/O 失败、`range` 参数类型错误或 step 为 0、`len(Range)` 个数超出 Int64、模块顶层代码在 import 处发生运行时错误等。首个错误停止程序，已产生的输出和写入不回滚。
- 运行时错误包含 `文件:行:列` 与错误类别；用户函数内错误附加 `  at 函数 (调用处)` 调用栈。完整错误清单与限制见 `references/诊断与限制.md`。

## 4. 常见错误与修正

| 错误写法 | 现象 | 正确写法 |
|---|---|---|
| `// 注释` | 被当成整除的运算符 | `# 注释` |
| `if (count)` | `[Type]: expected Bool` | `if (count != 0)` |
| `"值：" + number` | `[Type]: operator '+' requires numeric operands, got String and Int64` | `"值：" + str(number)` |
| `x += y += 1` | 复合赋值不是表达式，链式写法在加载阶段拒绝 | 拆成 `x += y; y += 1;` 两条语句 |
| `i++++`、`++i++`、`i++ = 1` | 加载阶段 `structure error [Syntax]`（非法自增/赋值目标；消息以实现为准） | 每处只写一个自增/自减，如 `i++;` |
| `range(0, 10, 0)` | 运行时 `[Range]`（步长不能为 0） | 使用非零步长 |
| `range(5)[0]`、`range(5) + 1` | 运行时 `[Type]`：Range 不支持索引/切片/算术 | 用 `for (let i in range(5))` 或显式计数变量 |
| `for (let i = 0; i < n; i = i + 1)` | 语法错误，MYB 无 C 风格 for | `for (let i in range(n)) { ... }` 或 `let i = 0; while (i < n) { ... i += 1; }` |
| `arr1 + arr2` | 类型错误 | 逐个 `append` 到新数组 |
| `if (a < b < c)` | 语法错误，比较不能连写 | `if (a < b && b < c)` |
| `value = append(arr, 1)` | `append` 返回 `null`，赋值后 `value` 为 `null` | 直接调用 `append(arr, 1);`，需要元素时再索引 |
| `for (let x in arr) { remove_at(arr, i); }` | `[IterationMutation]` | 遍历并写入新数组，或遍历 `arr[:]` 的浅拷贝并按索引改原数组 |
| 字段写 `1.5` 到 `Int64` 字段 | `[Type]: field 'x' expects Int64, got Float64` | 写整数或 `int(1.5)` |
| 构造结构少写或写错字段 | `[Type]: missing construction field 'y'` / `unknown construction field 'z'` / `duplicate construction field 'x'`；错误在字段值求值前出现 | 写全所有字段，可空字段写 `null` |
| 把函数名当变量值 `let f = inc;` | `[Name]: function name 'inc' is not a value; call it instead`（执行到才报） | MYB 没有函数值，直接调用函数或用分支 |
| `let x = x + 1;` | `[Uninitialized]` | 先 `let x = 0;` 再使用；或换个变量名 |
| 函数里直接改调用者同名局部变量 | 修改的是共享对象内容或当前绑定，不是调用者绑定 | 用返回值传回结果 |
| 递归过深或循环过大 | 运行时间或内存持续增长，资源耗尽时退出码 3，或被外部超时终止 | 改写为迭代，降低单次增长，分段处理；脚本必须自己保证终止 |
| 超长表达式链、超长 `else if` 链 | `resource error [Capacity]: AST height exceeds 1024` 或 `parser nesting exceeds limit`，退出码 3 | 拆成多个语句、临时变量或辅助函数 |
| 读取不存在的文件 | `runtime error [IO]: cannot open text file (OS 2)`，程序终止且无法捕获 | 先 `write_text` 创建，或把文件当作必需输入并随程序提供 |
| 导入的模块文件不存在或路径写错 | 加载阶段 `frontend error [IO]`（导入文件读取失败，退出码 1；入口文件缺失才是 2），不执行任何语句 | 确认模块文件存在；导入路径相对当前源文件目录，入口路径相对启动目录，统一用 `/` 或系统支持的写法 |
| 两个文件互相 `import` | 加载阶段 `structure error [Declaration]`（导入环），退出码 1，无任何输出 | 拆环：把共同声明移到第三个文件，或调整依赖方向使导入图无环 |
| 两个文件声明同名全局变量/函数/结构 | 加载阶段 `structure error [Declaration]: conflicting global declaration` | 改名，或合并到同一文件并只保留一份声明 |
| `let import = 1;`、结构字段 `import: Int64;` | 加载阶段 `frontend error [Syntax]`；`import` 是第 16 个关键字，不能作为任何自定义名称 | 改用其他名称 |
| 入口在 import 之前读取被导入文件的顶层 `let` | 函数已全程序预登记、可以调用；但读取该 `let` 时报运行时 `[Uninitialized]` | 把这条 import 提前，或先赋值再读取 |
| 全角字母/数字写名称（如 `ｌｅｔ`、`变量Ａ`） | 加载阶段 `frontend error [Syntax]: U+FF4C is a fullwidth form; use U+006C instead`，退出 1 | 改用 ASCII 字母与数字 |
| 名称含兼容汉字码位（如 U+F900） | 加载阶段 `frontend error [Syntax]: U+F900 is a CJK compatibility ideograph, not a unified ideograph in Unicode; use U+8C48 instead` | 改用对应的统一汉字码位 |
| 名称含变体选择符/连接符（如 `中` 后跟 U+FE0F） | 加载阶段 `frontend error [Syntax]: U+FE0F is an invisible variation selector; it cannot be used in identifiers` | 删除不可见字符，只保留基础汉字 |

### 4.1 诊断工具路由

先判断环境。仓库环境优先用 `tools/`；发布环境没有 `tools/`，用右列替代。

| 症状 | 仓库环境 | 发布环境 |
|---|---|---|
| 加载、语法、导入错误 | `myb --check <入口>` | `myb --check <入口>` |
| stdout、退出码、文件不对 | `python tools/run_blackbox.py --interpreter build/debug/myb.exe` | 手写 `expected.txt`；`cmd /c "myb ... > actual.txt"`，再用 `fc /b actual.txt expected.txt` |
| 画面、动画、位置不对 | `--frames`、`--frame-times`、`--input-script`，再跑 `python tools/frames.py list/show/diff --track` | `--frames` 录帧；`Get-Content -Encoding UTF8` 看文本，`fc /b` 比较帧文件与帧时间文件 |
| 按键、页面、恢复异常 | `python tools/verify_console.py --interpreter ... --output ...` | 在真实 Windows 终端手工检查；没有隐藏控制台工具 |
| 性能回退 | `python tools/benchmark.py`、`python tools/check_performance.py`、`python tools/opcode_stats.py` | 用 `Measure-Command` 做粗测；不做仓库级归因 |
| 构建、CI 失败 | `pwsh -File ./tools/ci.ps1`、`tools/verify_build.ps1` | 不适用；只检查 `myb --version` 与运行结果 |
| 多文件导入问题 | `myb --check <入口>` | `myb --check <入口>` |

路由原则：先 `--check` 排除加载错误，再用最小输入跑一次，最后才做帧录制或批量回归。发布环境不要求 Python；`fc /b`、`Get-Content -Encoding UTF8`、`assert` 足够完成验证。

## 5. 应用开发建议

以下路径为仓库环境；发布环境没有 `examples/`、`stdlib/` 时，用 `references/应用示例.md` 与 `references/控制台游戏配方.md` 中的完整程序，文件可放任意目录。

- 文件组织：小脚本可用单文件；需要拆分时把可复用的函数与结构放进被导入文件，入口文件先写 `import` 再写入口语句。被导入文件与入口语法相同，导入位置决定其顶层代码的执行位置；需要“主函数”时写 `fn main() { ... } main();`。
- 源码库：仓库提供用 MYB 自身编写的标准库，当前为 `stdlib/sort.myb`，提供 `sort(values)`（原地升序、稳定）。导入路径相对**当前源文件所在目录**解析，不相对启动解释器的工作目录：源文件位于仓库根时写 `import "stdlib/sort.myb";`，位于 `tmp/` 时写 `import "../stdlib/sort.myb";`，位于 `tmp/<子目录>/` 时写 `import "../../stdlib/sort.myb";`，其他目录按实际层级调整。库文件只含声明，导入不产生输出。发布包不包含该库时，按 `references/应用示例.md` 的排序配方自行实现。
- 数据分层：结构表示一条记录，Array 表示记录集合；配置用顶层 `let`（可重新绑定，没有常量语法）。
- 输入循环：`while (true)` 内 `read_line()`，`null` 表示 EOF，`trim` 后按命令分发；非法输入打印提示后继续。回合制单键游戏用 `read_key()`：每帧 `screen_clear()`、`screen_draw()`，再调用 `screen_flush()` 发布整帧，读到 `null` 或退出键（如 `q`、`esc`）时退出，最后调用 `screen_end()`。实时动画用 `poll_key()`/`key_down()`/`now_ms()`/`sleep_ms()` 按固定截止时间推进，不用 `read_key()` 阻塞等待；仓库样例见 `examples/console_realtime.myb`，发布环境看 `references/控制台游戏配方.md`。
- 计数循环：已知次数用 `for (let i in range(n))`；至少执行一次用 `do { ... } while (cond);`；计数更新可用 `i += 1;` 或 `i++;`。不需要索引数组时不要先构造 `[0, 1, ...]`，Range 是 O(1) 存储的惰性值。
- 持久化：`read_text` 取全文 → `split_lines` 分行 → `split` 分字段 → `try_int`/`try_float` 解析；保存时 `join` 拼行 → `write_text` 写回。字段分隔符选不会出现在内容里的字符，并在说明中写明。首版没有文件存在性检查：数据文件缺失时 `read_text` 直接以 `[IO]` 终止程序，把数据文件当作必需输入，或把“保存”设计为首轮必做步骤。
- 排序、去重、过滤、查找没有内置函数，用 `while` 或 `for` 自行实现（见 `references/应用示例.md` 的配方）。排序时只交换已有元素，不改变数组长度。
- 输出表格时用 `str()` 转换数值；对齐必须按**显示列**计算，用 `text_width` 累加单元格宽度。中文等 CJK 字符通常占 2 列，不能按码点数或字节数对齐。
- 交互程序要能在 stdin 为空时正常退出，便于自动验证；把可复用的逻辑放进函数，用 `assert` 或独立测试脚本检查。
- 课程场景的应用交付要求：源码不少于 200 行且功能完整，提供运行说明、示例输入和 Agent 开发记录；记录中保存每轮命令、输出、发现的问题和修复。发布环境没有课程要求时，可省略开发记录。

## 6. 验证清单

交付 MYB 脚本前逐项确认：

1. `myb --check <脚本>` 退出码为 0。
2. 多文件项目对入口文件执行 `--check`，确认整个导入闭包通过；导入路径相对当前源文件所在目录解析，入口路径相对启动目录，模块文件与入口一起交付。
3. 用代表性输入运行脚本，输出与预期一致，退出码为 0；导入文件的顶层代码只在首次导入处执行一次。
4. 空输入、非法输入、边界值各有一次运行记录；交互程序在 stdin 为空时正常结束。
5. 长表达式链、长 `else if` 链、嵌套块、嵌套分组、嵌套调用均保持在约 1000 层以内，避免容量错误；导入链深度不超过 256 层；栈溢出不属于 MYB 退出码，不能靠它兜底。
6. 使用 do-while 时确认结尾分号、条件变量在循环外声明；使用 `++`/`--` 时确认目标可写且没有连写；`range` 只传 1–3 个 Int64 且步长非零，需要元素个数时用 `len` 而不是先转数组。
7. 中文名称只使用输入法正常输出的统一汉字与 ASCII 字母/数字/下划线；全角字母、兼容汉字与不可见变体选择符在加载阶段拒绝；`import` 不作为任何名称（含结构字段名）。
8. 关键结果有 `assert` 或独立测试脚本覆盖。
9. `read_text`/`write_text` 的文件路径相对于启动工作目录正确，导入路径相对于当前源文件目录正确；失败时能看到 `[IO]` 诊断，而不是静默失败。
10. stderr 无意外诊断；stdout 没有调试残留。
11. 含画面的程序先用 `--frames` 与 `--frames-size` 写出一帧，核对 `myb-frames 1` 头、帧头、行数、宽字符与行尾空格；仓库环境可把帧文件登记到 `expect_files`，发布环境用 `Get-Content -Encoding UTF8` 与 `fc /b` 比较。
12. 按住或定时输入的动画用 `--input-script` 与 `--frame-times` 录制；仓库环境再用 `tools/frames.py list`/`diff --track` 确认开始、每帧移动格数与停止，发布环境用 `Get-Content -Encoding UTF8` 与 `fc /b` 比较帧文件与帧时间文件。
13. 若改动仓库文件：在 `dev` 派生分支上，提交信息用前缀加中文说明，只提交任务涉及的文件；`build/`、`tmp/` 不提交。
14. 若改动仓库文档或新增文档：运行 `python tools/check_docs.py`，并确认 `git diff --check` 通过；脚本检查本地链接、标题与行号锚点、项目禁用词和行尾空白。
15. 发布环境只用 `myb.exe` 与 `SKILL.md`、`references/` 验证：不执行 `tools/` 命令，不要求 Python、PowerShell 7 或 MSYS2。

## 7. 参考资源

本 skill 与 `references/` 自成一套：只拿发布包 `myb.exe` 时，读完本页与相关 references 就能写代码；仓库 `docs/` 是可选的权威补充。

本 skill 目录内的资源按需加载：

| 文件 | 内容 |
|---|---|
| `references/语言参考.md` | 完整语法、程序组成与多文件导入、表达式优先级与结合性、类型与求值顺序、切片与共享、结构、Range、显示规则、控制台交互概览 |
| `references/内置函数.md` | 37 个内置函数的完整约定、边界与错误、文本/文件/输入输出、控制台交互与实时循环配方；内置始终全局可用 |
| `references/诊断与限制.md` | 诊断格式、错误类别与准确消息、执行前后错误分界、导入诊断、资源限制、控制台边界、未实现特性、已知缺陷 |
| `references/应用示例.md` | 经过运行验证的完整程序：数据处理、文件读写、多文件拆分、交互菜单应用、自测脚本、性能脚本 |
| `references/控制台游戏配方.md` | 控制台游戏类型选择、页面与棋盘几何、输入队列、回合制与实时骨架、2048/贪吃蛇结构、存档与输入脚本回归 |

仓库内权威文档（发布环境可跳过）：

- `docs/specs/MYB语言规范.md`：语言行为以它为准。
- `docs/specs/MYB解释器设计.md`：解释器实现与资源限制。
- `docs/guides/解释器开发指南.md`：解释器模块、典型改动与当前实现状态入口。
- `docs/guides/构建与测试.md`：构建、运行、测试命令。
- `docs/guides/性能测试指南.md`：性能用例格式与对比命令。
- `AGENTS.md`：本仓库协作与文档规则。

发现语言行为与本文档不一致时，先按 `references/诊断与限制.md` 记录的实现差异处理，再以实际解释器行为为准完成脚本，并在交付说明中记录该差异。
