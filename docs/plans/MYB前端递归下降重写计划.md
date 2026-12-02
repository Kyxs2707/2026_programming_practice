# MYB 前端递归下降重写计划

> **后续状态（2026-11-30）：** 本计划已执行完成，前端现为手写 `Lexer` 与递归下降解析器；下文保留 2026-11-24 的计划记录。文中 256 层 AST 上限与 1024 层解析深度已由 [2026-11-30 MYB 语言 AST 增高计划](2026-11-30-MYB语言AST增高计划.md) 调整，现行上限为 AST 1024、解析递归 4096、主线程栈 8 MiB；当前构建与验收见[构建与测试](../guides/构建与测试.md)。

> **For agentic workers:** 本文件只制定重写计划，不因文件创建而启动实现。用户批准后，从 `dev` 新建分支，按任务复选框逐步执行；每个任务先补测试，再改实现，最后跑该任务和全量回归。

**Goal:** 在保持 MYB 语言行为、AST 形状与源码位置、错误类别与位置、`--check` 和 CLI 语义不变的前提下，用手写词法分析器和递归下降解析器替换 Flex + Bison；删除生成器依赖，保留现有 Checker、Compiler、VM 和黑盒测试集。

**Architecture:** `SourceManager` 提供已校验的原始字节；`Lexer` 按最长匹配产出拥有文本的 `Token`；`RdParser` 用递归下降处理语句和声明，用优先级爬升处理表达式，经未改动的 `AstFactory` 构造 AST；后续结构检查、字节码生成和 VM 不变。解析仍为首错终止，不做恢复。

**Tech Stack:** C++20、UCRT64 GCC 15.2.0、CMake 3.24+、Ninja 1.11+、Python 3.10+、PowerShell 7+。重写完成后不再要求 Flex 2.6.4 与 Bison 3.8.2。

**Spec:** [MYB 语言规范](../specs/MYB语言规范.md) v0.2、[MYB 解释器设计](../specs/MYB解释器设计.md)、[解释器设计讨论记录](../specs/discussions/MYB解释器设计讨论记录.md)第 4.9、4.10、4.13 节；本次变更记录为新的一节 4.29。

**日期与状态:** 2026-11-24。用户要求重写为递归下降分析，替换 Flex/Bison。本文只完成计划；实施分支、开始时间和提交授权由用户确认。当前仓库分支为 `codex/myb-m4`，实施前另建 `dev` 派生分支。

## 1. 范围与行为契约

### 1.1 本次改动

- 新增手写 `Lexer` 与 `RdParser`，替换 `src/frontend/lexer.l`、`parser.y`、`scanner.*`、`flex_allocations.*`。
- 保留 `Driver::parse()` 的对外形态：输入 `SourceManager` 与 `SourceId`，成功返回 `unique_ptr<AstProgram>`，失败抛出既有 `FrontendFailure` 或 `HostFailure`。
- 保留 AST 节点类型、构造顺序、`unique_ptr` 所有权、256 层高度限制和 `SourceSpan` 字节范围语义。
- 保留解析前完成源码读取与 UTF-8 校验、解析后再做结构检查、字节码生成和 VM 执行的阶段顺序。
- 删除构建中的 Flex/Bison 发现、生成目标、生成头依赖、生成目录和 CI 安装包。
- 更新设计、构建、测试计划、CI 说明和验收报告；历史报告保留原文，不改写既有证据。

### 1.2 行为保持清单

以下行为必须与当前实现一致，现有测试断言的类别和范围不得改变：

- 同一条源码产生同形状 AST：节点种类、子节点顺序、名称/字面量内容、可空子节点指针。
- 同一节点的 `span()`、名称位置、操作符位置、访问符号位置一致；空程序、空块、空列表、省略切片端点和 EOF 的空范围规则一致。
- 词法错误的 `FailureDomain::Frontend`、`ReasonCode::Syntax` 和 `SourceSpan` 一致，至少覆盖现有测试中的 BOM、NUL、非法 UTF-8、非法数字、非法转义、未闭合字符串、非法 Unicode 标量和完整码点范围。
- 语法错误的类别和位置一致，至少覆盖 `let a=[1,];`、`fn f(){'unterminated`、`for(let x in []){` 等现有精确范围断言。
- 整数/浮点词素保留原文；最小 Int64 的直接负号例外仍由 Checker 处理，词法和解析阶段不提前折叠或拒绝。
- 字符串在词法阶段完成转义解码；AST 拥有解码后的 UTF-8 文本；不借用源码视图。
- 连续解析互不影响：失败后同一 `SourceManager` 可继续解析；不留下全局扫描状态。
- 删除 Flex 生成后端特有的 `INT_MAX` 词法缓冲上限；手写 Lexer 使用 `size_t`/`uint64_t` 偏移，超大源码仍由宿主容器和内存边界按 Resource 故障处理。这是移除生成器后的实现限制变化，不改变语言规则。
- CLI 退出码、`--check`、诊断前缀、首个错误终止和宿主资源故障退出 3 保持不变。

### 1.3 非目标

- 不修改语言规范、AST 节点、Checker、Compiler、VM 或内置函数。
- 不增加错误恢复、多错误报告、REPL、IDE 增量解析、语法高亮或格式化。
- 不改变数字、字符串、作用域、动态绑定、字段类型检查或显示语义。
- 不以解析性能提升作为完成条件；性能回归仍只运行现有 B01、B02 两项 VM 检查。
- 不引入第三方解析库或新的 C++ 测试框架。

## 2. 全局约束

- 在 `dev` 或从 `dev` 新建的分支执行；`main` 只能经 PR 合并。建议分支名 `codex/myb-rd-frontend`。
- 开始前确认工作区没有用户未提交改动；保留用户改动，不覆盖。
- Debug、Release 分目录构建；构建产物和旧生成文件不提交。
- 新增或修改的跨模块接口、核心类型和复杂内部接口使用中文 Doxygen 注释；文档遵守[文档构建原则](../rules/文档构建原则.md)和[禁用词表](../forbidden_terms.yaml)。
- `docs/rules/`、`docs/requirements/` 为只读目录；需要变更时只输出建议，由用户写入。
- `AGENTS.md` 的工具链行需要用户确认后更新，不在实施中静默修改。
- 失败仍抛 `FrontendFailure`（用户词法/语法错误）或 `HostFailure`（资源/内部故障）；不把两者混为普通语法错误。
- 词法/解析阶段不调用 MYB 内置，不创建运行时 Array/Struct 对象，不读写全局变量。
- 不新增公共嵌入 API；`Lexer`、`RdParser` 只在 `src/frontend` 内部使用。
- 不把 `Token`、`SourceSpan`、字符串视图或 AST 节点地址保存到解析完成后的阶段之外。

## 3. Review Focus

1. **位置一致性。** 空产生式、EOF、BOM、CRLF、单独 CR、字符串闭合引号、切片省略端点和操作符/访问符号的范围容易偏移。任务 1 的固定测试先锁住现有结果，任务 3、4 逐项对照。
2. **优先级与结合性。** 比较运算不可链式；一元运算右结合；算术左结合；后缀访问高于一元；赋值不是表达式；`for` 的 `let`/`in` 与 `if/else` 悬挂分支要按现有文法处理。
3. **最长匹配。** 非法数字 `1e`、`1e+`、`1.`、`1..2`、`1.2.3`、`12abc`、`0x12`、`1_000` 的错误范围要覆盖完整片段；`++`、`--`、`+=` 等组合不能被拆成两个合法 token；字符串、注释、BOM 和 NUL 的处理不能被简化。
4. **所有权、高度与解析递归。** 先构造子节点再交给 `AstFactory`；可选子节点为空时不能解引用；高度限制错误仍为 Resource/Capacity 退出 3；异常展开时部分子树由 `unique_ptr` 清理。手写递归下降会消耗 C++ 调用栈，必须在进入递归前限制解析深度，避免超深括号在 AST 高度检查前耗尽宿主栈。
5. **构建和文档闭环。** 删除生成器后，CMake、CI、构建验收脚本、工具发现、文档和故障注入点必须同时收敛；只改代码不改构建会在干净环境暴露失败。

## 4. 文件与接口

所有路径相对仓库根。标为“新增”的文件在实施时建立，标为“删除”的文件在任务 4 删除。

| 文件 | 职责 | 任务 |
|---|---|---|
| 新增 `src/frontend/lexer.hpp/.cpp` | 手写词法分析：Token、trivia、数字、字符串、运算符、位置与词法错误 | 2 |
| 新增 `src/frontend/rd_parser.hpp/.cpp` | 递归下降/优先级爬升解析，构造 AST，语法错误 | 3 |
| `src/frontend/driver.hpp/.cpp` | 改为持有 `Lexer`/`RdParser`；保留 `parse()`；删除 `Scanner`、`accept()`、`IntLexeme`、`FloatLexeme` | 4 |
| 删除 `src/frontend/lexer.l`、`parser.y`、`scanner.hpp`、`scanner.cpp`、`flex_allocations.hpp`、`flex_allocations.cpp` | 旧 Flex/Bison 前端 | 4 |
| 新增 `tests/internal/lexer_cases.cpp` | Token 流、位置、词法错误、最长匹配、BOM/CRLF/NUL | 2 |
| 新增 `tests/internal/rd_parser_cases.cpp` | 全部产生式、AST 形状、节点/操作符/名称位置、语法错误、高度 | 3 |
| 新增 `tests/internal/frontend_span_cases.cpp` | 切换前固化程序级 AST 位置和现有错误范围 | 1 |
| `tests/internal/frontend_cases.cpp` | 删除 Flex 句柄/分配登记测试，保留 smoke/edges，加入新分配故障测试 | 4 |
| `tests/internal/failure_integration_cases.cpp`、`checker_cases.cpp` | 删除 `FlexAllocation` 引用，改为新前端分配故障 | 4 |
| `tests/internal/test_hooks.hpp` | `FlexAllocation` 改为 `FrontendAllocation` | 4 |
| `CMakeLists.txt` | 删除 BISON/FLEX 目标与生成头；加入新源和测试 | 2–4 |
| `cmake/FindMybTools.cmake` | 删除 Bison/Flex 发现和版本输出 | 5 |
| `tools/ci.ps1`、`tools/verify_build.ps1` | 删除生成器发现、配置参数和生成依赖增量检查 | 5 |
| `.github/workflows/ci.yml` | 删除 `flex`、`bison` 安装包 | 5 |
| `docs/specs/MYB解释器设计.md` | 前端、文件树、构建和验收章节改为手写实现 | 6 |
| `docs/specs/discussions/MYB解释器设计讨论记录.md` | 新增 4.29 节，记录本次决定 | 6 |
| `docs/plans/MYB解释器实施计划.md`、`docs/plans/MYB解释器测试计划.md` | 更新当前技术栈、前端接口和故障位置；历史证据保留 | 6 |
| `docs/guides/构建与测试.md`、`README.md` | 工具表、PATH、配置命令、流程和故障排查 | 5、6 |
| 新增 `docs/reports/MYB前端重写验收报告.md` | 实测命令、计数、干净环境证据、未完成项 | 6 |
| `docs/reports/需求覆盖表.md` | 补充前端词法/语法内部测试映射 | 6 |

### 4.1 Token 与 Lexer

```cpp
enum class TokenKind : std::uint8_t {
    // 关键字：Let、Fn、Struct、If、Else、While、For、In、Return、Break、Continue、True、False、Null
    // 字面量/名称：Identifier、Int、Float、String
    // 运算符与标点：Plus、Minus、Star、Slash、FloorDivide、Percent、Not、Less、LessEqual、
    //   Greater、GreaterEqual、Equal、NotEqual、AndAnd、OrOr、Assign、Dot、Colon、Question、
    //   LParen、RParen、LBrace、RBrace、LBracket、RBracket、Comma、Semicolon
    EndOfFile,
};

struct Token {
    TokenKind kind{};
    SourceSpan span{};   ///< 词素在原字节中的半开范围；EOF 为空范围。
    std::string text{};  ///< 标识符、数字原文或已解码字符串；标点为空。
};

class Lexer {
  public:
    /**
     * @brief 在已校验的源码字节上建立一次扫描。
     * @param[in] bytes 有效 UTF-8 原始字节，须覆盖 Lexer 寿命。
     * @param[in] source 当前源码编号。
     * @param[in] failure 借用会话首错记录，须覆盖 Lexer 寿命。
     */
    Lexer(std::string_view bytes, SourceId source, EmergencyFailure &failure);

    /** @brief 返回下一个 token；正常结束返回 EndOfFile。 */
    Token next();
};
```

- `Token` 拥有文本，不借用 `yytext`；解析器把 `text` 移入 AST。
- `Lexer::next()` 跳过空白、注释和开头 BOM；EOF 的 `span` 为 `{source, bytes.size(), bytes.size()}`；到达 EOF 后再次调用仍返回同一空范围 EOF，不重复报错。
- 词法错误直接 `fail({failure, span}, Frontend, Syntax, message)`；不返回错误 token。
- `make_token` 接收 `std::string_view`，在 `try` 内构造 `std::string`；测试钩子先于分配命中，分配失败转换为 `HostFailure(Resource, Allocation)`。测试钩子只在 Debug/内部测试构建生效。
- `SourceManager` 已保证 UTF-8 合法；Lexer 不为非法编码建立第二套校验。源字节中的合法非 ASCII 码点若不能开始标识符，按完整码点报“invalid source character”。

### 4.2 RdParser

```cpp
class RdParser {
  public:
    /**
     * @brief 为一次完整文件解析建立解析器。
     * @param[in] lexer 借用词法分析器，须覆盖解析器寿命。
     * @param[in] factory 借用 AST 工厂，须覆盖解析器寿命。
     * @param[in] failure 借用会话首错记录，须覆盖解析器寿命。
     * @param[in] source 当前源码编号。
     */
    RdParser(Lexer &lexer, AstFactory &factory, EmergencyFailure &failure, SourceId source);

    /**
     * @brief 解析完整文件并返回独占 AST。
     * @throws FrontendFailure 词法或语法错误。
     * @throws HostFailure AST 高度超限等受控宿主故障。
     * @throws std::bad_alloc 宿主容器或节点分配失败。
     */
    std::unique_ptr<AstProgram> parse_program();

  private:
    Token current_;  ///< 当前向前看 token。
    std::uint32_t depth_{}; ///< 当前递归入口深度，用于在宿主栈溢出前拒绝超深输入。
};
```

- 解析器只向前看一个 token；构造时调用一次 `advance()`。
- 每次进入可能递归的入口使用 RAII 深度计数，至少覆盖 `parse_expression`、`parse_unary`、`parse_statement`、`parse_block`、`parse_if`；建议上限 1024。超过上限时以当前位置报 `HostFailure(Resource, Capacity, "parser nesting exceeds limit")`，退出 3，不等待 AST 工厂在 256 层才失败，也不让 C++ 栈先溢出。
- `expect(kind, expected_text)` 在当前 token 不匹配时以当前 token 的 `span` 报错；EOF 报空范围。
- 表达式使用优先级爬升或分层函数，保留比较最多一个操作符、算术左结合、一元右结合、后缀循环。
- 每个 AST 节点先构造子节点，再调用 `factory.make<T>(span, ...)`；不创建临时合成节点。
- 节点 `span` 规则：非空构造从首 token 的 `begin` 到末 token 的 `end`；空程序使用 `{source,0,0}`；空块/空列表的节点范围仍包含其分隔符；省略项不生成节点。
- 解析器不恢复，不收集第二个错误；异常直接传播。

### 4.3 Driver

```cpp
class Driver {
  public:
    Driver(SourceManager &, SourceId);
    std::unique_ptr<AstProgram> parse();
    AstFactory &factory() noexcept;
    SourceId source_id() const noexcept;
    EmergencyFailure &failure() const noexcept;
};
```

- `Driver::parse()` 每次新建 `Lexer` 和 `RdParser`，不保留跨解析状态；失败时局部对象自动清理，仍不交付部分 AST。
- 删除 `scanner()`、`accept()`、`scanner_`、`program_`、`IntLexeme`、`FloatLexeme`。
- 保留 `Driver` 不可复制、不可移动的语义；原实现靠 `unique_ptr<Scanner>` 间接禁止复制，删除后显式删除复制构造和复制赋值。
- `SourceManager` 和 `EmergencyFailure` 的寿命约束不变。

## 5. 词法与文法清单

### 5.1 Lexer 清单

| 类别 | 必须覆盖 |
|---|---|
| trivia | 空格、Tab、LF、CRLF、单独 CR、`#` 单行注释、开头 BOM；顶层扫描位置出现非开头 BOM 报错；字符串内容和注释内的 BOM 按普通内容处理 |
| 关键字 | `let fn struct if else while for in return break continue true false null` |
| 名称 | `[A-Za-z_][A-Za-z0-9_]*`；非 ASCII 起始报非法字符 |
| 整数 | 十进制数字，前导零保留；不在词法阶段拒绝超过 `INT64_MAX` 的正幅值 |
| 浮点 | `DIGIT+.DIGIT+`，可选指数；`DIGIT+EXP`；指数必须有数字；不接受 `.5` 为浮点 token |
| 非法数字 | `1e`、`1e+`、`1.`、`1..2`、`1.2.3`、`12abc`、`0x12`、`1_000` 等，报错范围覆盖完整匹配片段 |
| 字符串 | 单/双引号；`\n \r \t \\ \" \'`；`\u{1..6 位十六进制}`；标量上限与代理区检查；不能跨源码换行；未闭合/尾随反斜杠报错 |
| 运算符 | 最长匹配；`<= >= == != && || // //=`；`++ -- += -= *= /= %=` 整体拒绝；单字符标点按文法 |
| 非法字符 | `@`、NUL、emoji 等完整码点范围；错误范围不截断多字节字符 |
| EOF | 空范围；正常 EOF 不产生错误 |

### 5.2 Parser 清单

- 顶层：空程序、函数声明、结构声明、普通语句；函数/结构只能在顶层。
- 声明：函数参数列表、结构字段声明、`type_ref` 后可选 `?`；空参数、空字段合法；无尾随逗号。
- 语句：空块；`let`（可无初始化）；赋值语句；表达式语句；`if/else if/else`；`while`；`for (let x in expr)`；`return`（可无表达式）；`break`；`continue`。
- 表达式：`||`、`&&`、比较（最多一个）、`+ -`、`* / // %`、一元 `+ - !`、后缀 `.`/`[]`/切片、primary（整数、浮点、字符串、Bool、Null、名称、分组、命名调用、命名构造、数组字面量）。
- 空形式：空程序/块/参数/实参/字段/结构；省略初始化、返回表达式、else 和切片端点。
- 非法形式：空语句 `;`、尾随逗号、链式比较、链式赋值、普通表达式后接调用、方法调用、函数/结构在块内、`for` 缺少 `let`/`in`、空下标、`else` 无对应 `if`。
- 赋值目标合法性不在解析器判断，仍由 Checker 按现有规则检查。

## 6. 实施任务

### Task 1：固化现有前端行为

**Files:** Create `tests/internal/frontend_span_cases.cpp`；Modify `tests/internal/frontend_cases.cpp`、`CMakeLists.txt`（把新测试源加入 `myb_internal_tests`）。

- [ ] **1.1 写位置与形状测试。** 用当前 Flex/Bison 解析一个覆盖全部顶层项、语句和表达式的固定程序，断言程序、声明、块、语句、表达式节点的 `span()`，以及名称、操作符、字段/下标/切片访问符号的独立位置。覆盖空程序、空块、空参数/实参/字段、省略切片端点和 EOF。
- [ ] **1.2 写错误范围测试。** 把现有 `frontend_edges`、`checker_cases` 的精确范围断言集中成表，再补充缺少 `;`、`)`、`}`、`]`、`:`、`for` 缺 `let`/`in`、块内 `fn`/`struct`、空下标、尾随逗号、链式比较等解析错误；断言 `FrontendFailure` 的类别、原因和字节范围。
- [ ] **1.3 验证当前实现为绿。** 运行新增 case；先在旧前端上通过，记录实际范围。现有测试的精确范围必须一致；新增用例按“当前 token 起点”记录，若旧 Bison 报错位置不符合这一规则，采用规范上更早失败的 token 并在测试注释说明，不为复刻生成器行为增加特殊分支。若发现旧实现与语言规范冲突，记录问题但不在本任务顺手改语义，另开缺陷任务。
- [ ] **1.4 提交。** `test: 固化前端 AST 位置与错误范围`。

**通过标准：** 新测试在旧前端上全部通过；`myb_internal_tests`、CLI、黑盒无回归。

### Task 2：实现手写 Lexer

**Files:** Create `src/frontend/lexer.hpp/.cpp`、`tests/internal/lexer_cases.cpp`；Modify `CMakeLists.txt`（加入 `myb_core` 和内部测试目标；旧生成目标暂时保留）。

- [ ] **2.1 建立 Token/骨架。** 定义 `TokenKind`、`Token`、`Lexer`；实现 `next()`、字符前进/回看辅助和 `make_token()`；先覆盖 trivia、BOM、EOF 和单字符标点。
- [ ] **2.2 实现名称与关键字。** 最长匹配 ASCII 标识符；关键字表；非 ASCII 起始按完整码点报错。
- [ ] **2.3 实现数字。** 按 5.1 的最长匹配规则扫描整数/浮点；非法数字的错误范围覆盖完整片段；保留最小负整数所需的数字原文。
- [ ] **2.4 实现字符串。** 单/双引号、转义、`\u{...}`、标量检查、换行/EOF 错误；字符串 token 拥有解码文本；保持现有错误范围。
- [ ] **2.5 实现运算符与错误。** 最长匹配双字符/三字符运算符；整体拒绝 `++ -- += -= *= /= %= //=`；非法字符按完整码点报错；token 负载分配失败转换为 Resource/Allocation。
- [ ] **2.6 写 Lexer 测试。** 覆盖完整 token 流及位置、所有关键字/运算符、空白/注释/BOM/CRLF/CR、连续多次扫描、全部词法错误表、最长匹配表和字符串解码表；错误断言范围精确到字节。
- [ ] **2.7 验证。** 运行 `myb_internal_tests`，逐条确认 `lexer_` 前缀的 case 全绿；旧前端测试仍全绿；不接入 `Driver`。
- [ ] **2.8 提交。** `feat: 新增手写词法分析器`。

**通过标准：** Lexer 单测全部通过；旧 `Driver` 仍使用 Flex/Bison；无新增全局状态。

### Task 3：实现递归下降解析器

**Files:** Create `src/frontend/rd_parser.hpp/.cpp`、`tests/internal/rd_parser_cases.cpp`；Modify `CMakeLists.txt`。

- [ ] **3.1 建立解析骨架。** `RdParser` 持有 `Lexer&`、`AstFactory&`、`EmergencyFailure&`、`SourceId`；实现 `advance/check/expect/fail/span`、RAII 深度计数和辅助函数。
- [ ] **3.2 实现声明和语句。** 顶层项、函数、结构、字段、类型引用、块、`let`、赋值/表达式语句、`if/else`、`while`、`for`、`return`、`break`、`continue`；空形式按 5.2。
- [ ] **3.3 实现表达式。** 分层/优先级爬升实现 `||`、`&&`、比较（不循环）、加减、乘除整除取余、一元、后缀（字段/下标/切片）、primary（字面量、名称、分组、调用、构造、数组）。
- [ ] **3.4 实现 AST 与位置。** 所有节点经 `AstFactory` 构造；先子后父；名称/操作符/访问符号位置单独传递；空程序/EOF/空块/省略项按既有规则。
- [ ] **3.5 实现错误与深度保护。** 每个 `expect` 在当前 token 报错；非法顶层项、空下标、尾随逗号、链式比较/赋值、块内声明等给出具体消息；不恢复、不产生第二个错误；超过解析深度时按 Resource/Capacity 终止。
- [ ] **3.6 写解析器测试。** 覆盖全部产生式、全部节点类型、空形式、分组/一元/后缀优先级、非链式比较、切片省略端点、调用/构造/数组、函数参数和结构字段；断言 AST 形状、高度、节点/名称/操作符/访问位置。加入语法错误范围表、256 层 AST 高度通过/257 层 Resource/Capacity、解析深度上限和连续解析。
- [ ] **3.7 验证。** 运行 `myb_internal_tests`，逐条确认 `rd_parser_` 前缀的 case 全绿；旧前端测试仍全绿；不接入 `Driver`。
- [ ] **3.8 提交。** `feat: 新增递归下降解析器`。

**通过标准：** 解析器单测全部通过；与 Task 1 固定的程序级位置一致；无 Flex/Bison 类型依赖。

### Task 4：切换 Driver，删除旧前端

**Files:** Modify `src/frontend/driver.hpp/.cpp`、`CMakeLists.txt`、`tests/internal/frontend_cases.cpp`、`failure_integration_cases.cpp`、`checker_cases.cpp`、`test_hooks.hpp`；Delete 旧前端文件。

- [ ] **4.1 切换 Driver。** `Driver::parse()` 新建 `Lexer` 与 `RdParser`；删除 `Scanner`、`scanner_`、`program_`、`accept()`、`IntLexeme`、`FloatLexeme`；保留 `factory()`、`failure()`、`source_id()`。
- [ ] **4.2 删除旧文件与构建规则。** 删除 `lexer.l`、`parser.y`、`scanner.hpp/.cpp`、`flex_allocations.hpp/.cpp`；从 `CMakeLists.txt` 删除 `BISON_TARGET`、`FLEX_TARGET`、`myb_generated`、`myb_frontend_generated`、生成目录 include 和 `$<TARGET_OBJECTS:myb_generated>`；加入新源。
- [ ] **4.3 迁移故障注入。** `FaultPoint::FlexAllocation` 改为 `FrontendAllocation`；在 `Lexer::make_token` 的负载分配前命中；失败转换为 Resource/Allocation。删除 `FlexAllocationLedger` 测试，改为“连续解析 + token 分配失败后无部分 AST”的测试。
- [ ] **4.4 更新现有测试。** 删除 `flex_ledger_failure`、`flex_fatal_classification` 和所有 `FlexAllocationLedger::live_total()` 断言；保留 `frontend_smoke`、`frontend_edges` 的语义和位置断言；`failure_integration` 的 partial scanner 循环改为 `FrontendAllocation` 的 1～3 次命中。
- [ ] **4.5 验证切换到新实现。** 运行 Debug 全部内部、驱动、CLI、黑盒；逐项修复 AST 形状、位置、错误范围差异；确认 `--check`、失败后重新解析和退出码不变。
- [ ] **4.6 提交。** `refactor: 前端改为手写词法与递归下降解析`。

**通过标准：** 现有 372 项黑盒、CLI、内部测试全部通过；构建目录不再出现 `generated/parser.hpp`、`generated/lexer.cpp`；无 Flex/Bison 编译单元。

### Task 5：构建、CI 与工具链清理

**Files:** Modify `cmake/FindMybTools.cmake`、`tools/ci.ps1`、`tools/verify_build.ps1`、`.github/workflows/ci.yml`、`docs/guides/构建与测试.md`；`docs/rules/CI与合并规则.md` 只输出建议。

- [ ] **5.1 CMake 工具发现。** 删除 `find_package(BISON/FLEX)` 和版本输出；`FindMybTools` 只检查 Ninja/Python。
- [ ] **5.2 本地 CI 脚本。** `tools/ci.ps1` 删除 flex/bison 查找、版本输出和 `-DFLEX_EXECUTABLE/-DBISON_EXECUTABLE`；PATH 只保留 UCRT64；确认 Release 隔离检查仍有效。
- [ ] **5.3 构建矩阵脚本。** `tools/verify_build.ps1` 删除 flex/bison；把 `.l/.y` 生成依赖检查改为新头文件到目标文件的增量检查：`lexer.hpp` → `myb_core.dir/src/frontend/rd_parser.cpp.obj`，`rd_parser.hpp` → `myb_core.dir/src/frontend/driver.cpp.obj`，`driver.hpp` → `myb_core.dir/src/frontend/driver.cpp.obj`；保留干净构建、增量、Release、中文/空格路径五组。
- [ ] **5.4 GitHub Actions。** 两个 job 的 MSYS2 安装列表删除 `flex`、`bison`；检查名和超时不变。
- [ ] **5.5 文档。** `构建与测试` 删除 Flex/Bison 工具行、`usr/bin` 说明、生成目录和“Flex/Bison 未找到”排查；更新配置命令和文件职责。`docs/rules/` 是只读目录，`CI与合并规则.md` 的变更只输出逐行建议，由用户写入。
- [ ] **5.6 验证无生成器构建。** 在 PATH 中没有 flex/bison 的会话中完成干净 Debug/Release 配置和构建；确认 `compile_commands.json` 无 `generated/`、无 Flex/Bison 源；运行两配置 CI。
- [ ] **5.7 提交。** `build: 移除 Flex/Bison 构建依赖`。

**通过标准：** 无 Flex/Bison 环境可配置、构建、测试；CI 脚本和 workflow 不再安装或查找生成器；构建矩阵五组通过。

### Task 6：文档、决定记录与验收

**Files:** Modify `docs/specs/MYB解释器设计.md`、`docs/specs/discussions/MYB解释器设计讨论记录.md`、`docs/plans/MYB解释器实施计划.md`、`docs/plans/MYB解释器测试计划.md`、`docs/reports/需求覆盖表.md`、`README.md`；Create `docs/reports/MYB前端重写验收报告.md`；`docs/rules/CI与合并规则.md`、`AGENTS.md` 只给建议。

- [ ] **6.1 记录决定。** 在解释器设计讨论记录新增 4.29 节：日期 2026-11-24，用户要求重写；范围是前端；保留 AST/Checker/Compiler/VM；不采用 ANTLR/tree-sitter；首错终止不变；明确本节替代 4.9、4.13 的前端工具选择，4.10 的源码位置和首错规则继续有效；列出验收条件。
- [ ] **6.2 更新设计。** 先提交设计变更草案，经用户确认后写入。替换“源码、位置与前端产物”中的 Flex/Bison/Scanner 适配、生成代码和 `YYLLOC_DEFAULT` 说明；改为 `Lexer`/`RdParser`/`Token` 与位置规则；更新文件树、构建章节、风险与验收映射；保留 256 层、UTF-8、BOM/CRLF/NUL、字符串/数字规则；补充解析递归深度建议值 1024 及超限 Resource/Capacity 退出 3；注明删除 Flex 的 `INT_MAX` 缓冲上限。
- [ ] **6.3 更新计划和指南。** 实施计划的 Architecture/Tech Stack 改为手写前端并指向本计划；历史任务 05 证据保留并加说明；项目步骤计划顶部加注“前端已于 2026-11-24 改为手写，历史步骤保留”；测试计划的工具前提和 `FaultPoint` 名称更新；README 流程图改为 `源码 → 手写 Lexer → 递归下降 Parser/AST`。
- [ ] **6.4 写验收报告。** 记录分支、提交、工具版本、Debug/Release 命令、内部/驱动/CLI/黑盒计数、无生成器构建、性能回归、独立审查、未完成项和旧报告保留说明。
- [ ] **6.5 只读文件建议。** 给用户提供 `docs/rules/CI与合并规则.md` 和 `AGENTS.md` 的具体替换文本，不直接编辑。
- [ ] **6.6 文档检查。** 检查链接、禁用词零命中、`git diff --check`、历史报告未被改写。
- [ ] **6.7 独立审查。** 由未参与实现的审查者对照本计划检查行为保持、位置范围、构建清理和文档一致性；发现的问题修复后重跑对应回归。
- [ ] **6.8 提交。** `docs: 记录前端递归下降重写与验收`。

**通过标准：** 文档不再把 Flex/Bison 描述为当前实现；历史报告保留原证据；链接有效；禁用词零命中。

## 7. 验证命令与通过标准

在仓库根目录执行。Debug/Release 均须退出 0，测试全部通过：

```powershell
pwsh -File ./tools/ci.ps1 -Configuration Debug -Msys2Root D:/msys64
pwsh -File ./tools/ci.ps1 -Configuration Release -Msys2Root D:/msys64
git diff --check
```

补充检查：

```powershell
# 在一个没有把 D:/msys64/usr/bin 加入 PATH 的新会话中确认没有 Flex/Bison 也能构建
Get-Command flex, bison -ErrorAction SilentlyContinue   # 预期无输出
$env:PATH = 'D:/msys64/ucrt64/bin;' + $env:PATH
cmake -S . -B build/no-generators -G Ninja `
  -DCMAKE_BUILD_TYPE=Debug `
  -DCMAKE_C_COMPILER=D:/msys64/ucrt64/bin/gcc.exe `
  -DCMAKE_CXX_COMPILER=D:/msys64/ucrt64/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/msys64/ucrt64/bin/ninja.exe `
  -DPython3_EXECUTABLE=D:/msys64/ucrt64/bin/python.exe `
  -DMYB_BUILD_INTERNAL_TESTS=ON
cmake --build build/no-generators --parallel

# 当前源码、构建脚本和文档中不应再有生成器依赖（历史报告除外）
Select-String -Path CMakeLists.txt, cmake/*.cmake, tools/*.ps1, .github/workflows/*.yml `
  -Pattern 'FLEX|BISON|flex|bison'
```

通过标准：

- Debug：新增 Lexer/Parser/位置测试、原 76 项以上内部测试、10 项驱动、9 项 CLI、372 项黑盒全部通过。
- Release：9 项 CLI、372 项黑盒、B01/B02 性能回归通过；编译命令无测试钩子或测试目录依赖。
- 无 Flex/Bison 的 PATH 下干净配置、构建、测试通过。
- Task 1 固定的 AST 形状和位置断言在旧、新前端上均通过；现有精确错误范围断言不变。
- 失败后连续解析、空文件、BOM/CRLF/CR/NUL、最小负整数、非法数字/字符串/运算符全部通过。
- 超深括号/嵌套块触发解析深度保护，以 Resource/Capacity 退出 3，不崩溃；合法 256 层 AST 仍能通过，超过 256 层仍按原有 Resource/Capacity 退出 3。
- `git diff --check` 无输出；文档链接有效；`docs/forbidden_terms.yaml` 零命中。
- 旧前端文件已从工作树删除，Git 历史仍可追溯；没有生成文件进入版本控制。

## 8. 风险、回退与检查点

| 风险 | 影响 | 处理 |
|---|---|---|
| 节点或错误范围偏移 | Checker/诊断位置变化，隐藏测试失败 | Task 1 固定位置；Task 3、4 逐项对照；精确范围测试 |
| 优先级/结合性错误 | 接受非法表达式或改变求值顺序 | 非链式比较、左结合算术、右结合一元、后缀循环测试；黑盒优先级用例 |
| 最长匹配错误 | 非法数字被拆成合法 token，或合法数字被误拒 | 数字/运算符/字符串错误表；边界用例 |
| AST 高度/所有权错误 | 深树栈溢出、部分树泄漏或重复释放 | `AstFactory` 不变；先子后父；256 层测试；异常展开测试 |
| 解析递归耗尽宿主栈 | 超深括号或嵌套块在 AST 高度检查前崩溃 | 1024 层解析深度保护；超限 Resource/Capacity 退出 3；超深输入测试 |
| 构建清理不完整 | 干净环境仍要求 Flex/Bison | Task 5 在无生成器 PATH 构建；grep 检查；CI 两配置 |
| 时间不足 | 影响 12 月底验收 | Task 4 后设检查点；未达条件回退旧前端 |

**回退方案：**

- Task 1～3 不改 `Driver`，新前端与旧前端并存；任何问题不影响现有验收。
- Task 4 是切换点；切换前记录 `dev` 上的旧前端提交号。若新前端在 2026-12-20 前未通过 Debug 全量回归，停止切换，`git revert` Task 4 的提交，保留旧 Flex/Bison 前端完成 12 月底验收；新代码留在分支，不删除。
- 回退不需要数据迁移；生成文件和构建目录可重新生成。
- 历史报告、旧 `.l/.y` 文件保留在 Git 历史，不作为当前实现的一部分。

## 9. 时间安排

按整日投入估算，执行顺序固定为 Task 1 → 2 → 3 → 4 → 5 → 6：

| 任务 | 估算 | 依赖 |
|---|---:|---|
| Task 1 固化行为 | 0.5–1 天 | 无 |
| Task 2 Lexer | 2–3 天 | Task 1 |
| Task 3 RdParser | 3–4 天 | Task 2 |
| Task 4 切换与删除 | 2–3 天 | Task 1–3 |
| Task 5 构建/CI 清理 | 0.5–1 天 | Task 4 |
| Task 6 文档/验收 | 1–2 天 | Task 4–5 |
| 缓冲 | 3–5 天 | 全部 |

合计约 9–14 个工作日，留出至少 3 天缓冲。若每天投入不足，优先保证 Task 1–4；Task 5、6 可以合并执行，但不能省略构建验证和文档一致性检查。课程任务 4、5（开发指南与 Agent 应用）和验收 PPT 同样要在 12 月底验收前完成；前端重写不得挤占这些评分项。若时间冲突，按“课程交付优先”缩小重写范围，必要时按第 8 节回退。

## 10. 交付物

- 手写 `Lexer` 与 `RdParser` 源码及 Doxygen 注释。
- 新增 Lexer/Parser/位置测试，更新后的内部、驱动、CLI 和黑盒回归结果。
- 删除 Flex/Bison 后的 CMake、CI、构建验收脚本和工具发现。
- 更新后的设计、讨论记录、实施计划、测试计划、构建指南、README 和需求覆盖表。
- 新验收报告及无生成器环境的构建证据。
- 历史报告和旧前端文件保留在 Git 历史，不进入当前工作树。
