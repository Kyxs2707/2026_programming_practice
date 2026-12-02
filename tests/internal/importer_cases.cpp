#include "fixtures.hpp"
#include "cli/session.hpp"
#include "diagnostic/failure.hpp"
#include "frontend/driver.hpp"
#include "source/source.hpp"
#include "test_support.hpp"
#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace myb;

namespace {
/** @brief 断言运行以指定阶段与原因失败，且退出码与该错误头一致。 */
void require_failure(const TestRun &run, FailureDomain domain, ReasonCode reason) {
    REQUIRE(run.failure.has_value());
    REQUIRE(run.failure->domain == domain);
    REQUIRE(run.failure->reason == reason);
    REQUIRE(run.exit_code == exit_code(*run.failure));
}
/** @brief 断言加载阶段失败且没有任何 stdout。 */
void require_silent_failure(const TestRun &run, FailureDomain domain, ReasonCode reason) {
    require_failure(run, domain, reason);
    REQUIRE(run.stdout_bytes.empty());
    REQUIRE(run.stderr_bytes.find("frontend error") != std::string_view::npos ||
            run.stderr_bytes.find("structure error") != std::string_view::npos ||
            run.stderr_bytes.find("resource error") != std::string_view::npos);
}
/** @brief 登记讨论记录 §3.63.9 的三文件程序：config → mathx → main → 15。 */
void add_three_file_program(VmFixture &fixture) {
    fixture.add_import_file("lib/mathx.myb", R"(import "config.myb";

fn sum_to(n) {
    let total = 0;
    for (let i in range(1, n + 1)) {
        total += i;
    }
    return total;
}

print("mathx：已加载");
)");
    fixture.add_import_file("lib/config.myb", R"(let limit = 5;
print("config：已加载");
)");
}
/** @brief 登记一条 import 链 d1 → d2 → ... → dlength，每个文件只含一个顶层 let。 */
void add_chain_files(VmFixture &fixture, std::size_t length) {
    for (std::size_t i = 1; i <= length; ++i) {
        std::string source;
        if (i < length) {
            source += "import \"d";
            source += std::to_string(i + 1);
            source += ".myb\";\n";
        }
        source += "let v";
        source += std::to_string(i);
        source += " = ";
        source += std::to_string(i);
        source += ";\n";
        fixture.add_import_file("d" + std::to_string(i) + ".myb", std::move(source));
    }
}
/**
 * @brief 入口读取必然失败的内存宿主，按 Windows 宿主的方式记录 EntryIO 首错。
 *
 * 导入加载器须原样传播该故障，不得把它改写成前端 I/O 或退出码 1。
 */
class MissingEntryHost final : public HostIO {
  public:
    EmergencyFailure &failure;
    std::string out, err;
    explicit MissingEntryHost(EmergencyFailure &first) : failure(first) {}
    EntryBytes read_entry(std::string_view path) override {
        std::string message = "cannot open source file: ";
        message.append(path);
        fail({failure, {}}, FailureDomain::EntryIO, ReasonCode::IO, message, 2);
    }
    EntryBytes read_import(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected read_import");
    }
    LineStatus read_line(Utf8Sink &) override {
        return LineStatus::End;
    }
    void read_text(std::string_view, Utf8Sink &) override {
        throw std::logic_error("unexpected read_text");
    }
    void write_text(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected write_text");
    }
    void write_text_lines(std::string_view, std::span<const std::string_view>) override {
        throw std::logic_error("unexpected write_text_lines");
    }
    void append_text(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected append_text");
    }
    bool file_exists(std::string_view) override { throw std::logic_error("unexpected file_exists"); }
    std::uint64_t file_size(std::string_view) override {
        throw std::logic_error("unexpected file_size");
    }
    void write_stdout(std::string_view text, bool newline) override {
        out += text;
        if (newline)
            out += '\n';
    }
    void write_stderr(std::string_view text) override {
        err += text;
    }
};
} // namespace

MYB_TEST(importer_ast_declaration_shape) {
    EmergencyFailure first;
    SourceManager sources(first);
    const auto id = sources.add("shape.myb", "import \"lib/a.myb\";\nlet x = 1;\n");
    Driver driver(sources, id);
    const auto program = driver.parse();
    REQUIRE(program->items().size() == 2);
    const auto *import = dynamic_cast<const ImportDecl *>(&program->items()[0]);
    REQUIRE(import != nullptr);
    REQUIRE(import->path() == "lib/a.myb");
    // 节点范围从 import 关键字到分号；路径位置只覆盖字符串字面量（含引号）。
    REQUIRE((import->span() == SourceSpan{id, 0, 19}));
    REQUIRE((import->path_span() == SourceSpan{id, 7, 18}));
    // 新增节点必须由 accept 分派到对应重载，不能在访问器中遗漏。
    struct ImportVisitor final : AstVisitor {
        int count{};
#define COUNT(T)                                                                                   \
    void visit(const T &) override {                                                               \
        ++count;                                                                                   \
    }
        COUNT(AstProgram)
        COUNT(FunctionDecl) COUNT(StructDecl) COUNT(ImportDecl) COUNT(IntExpr) COUNT(FloatExpr)
            COUNT(StringExpr)
                COUNT(BoolExpr) COUNT(NullExpr) COUNT(NameExpr) COUNT(GroupExpr) COUNT(UnaryExpr)
                    COUNT(IncrementExpr) COUNT(BinaryExpr) COUNT(LogicalExpr) COUNT(CallExpr)
                        COUNT(ArrayExpr) COUNT(ConstructExpr) COUNT(FieldExpr) COUNT(IndexExpr)
                            COUNT(SliceExpr) COUNT(LetStmt) COUNT(AssignStmt) COUNT(ExprStmt)
                                COUNT(BlockStmt) COUNT(IfStmt) COUNT(WhileStmt) COUNT(DoWhileStmt)
                                    COUNT(ForStmt) COUNT(ReturnStmt) COUNT(BreakStmt) COUNT(ContinueStmt)
#undef COUNT
    };
    ImportVisitor visitor;
    import->accept(visitor);
    REQUIRE(visitor.count == 1);
}

MYB_TEST(importer_inline_order_three_files) {
    VmFixture fixture;
    add_three_file_program(fixture);
    const auto result = fixture.run(R"(import "lib/mathx.myb";

print("main：开始");
let total = sum_to(limit);
print(total);
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "config：已加载\nmathx：已加载\nmain：开始\n15\n");
    REQUIRE(result.import_reads == 2);
    REQUIRE(result.imported_paths ==
            (std::vector<std::string>{"lib/mathx.myb", "lib/config.myb"}));
}

MYB_TEST(importer_diamond_and_repeat_execute_once) {
    VmFixture fixture;
    fixture.add_import_file("a.myb", "import \"shared.myb\";\nprint(\"a\");\n");
    fixture.add_import_file("b.myb", "import \"shared.myb\";\nprint(\"b\");\n");
    fixture.add_import_file("shared.myb", "print(\"shared\");\n");
    const auto result = fixture.run(R"(import "a.myb";
import "b.myb";
import "a.myb";
print("entry");
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    // 菱形依赖的 shared 与重复导入的 a 都只执行一次。
    REQUIRE(result.stdout_bytes == "shared\na\nb\nentry\n");
}

MYB_TEST(importer_relative_spellings_dedupe) {
    VmFixture fixture;
    fixture.add_import_file("lib/a.myb", "print(\"a\");\n");
    const auto result = fixture.run(R"(import "lib/a.myb";
import "lib/../lib/a.myb";
import "./lib/a.myb";
print("entry");
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "a\nentry\n");
    // 三种相对写法归一化到同一身份路径，只加载一次但每次 import 仍读取。
    REQUIRE(result.imported_paths ==
            (std::vector<std::string>{"lib/a.myb", "lib/a.myb", "lib/a.myb"}));
}

MYB_TEST(importer_absolute_path_literal) {
    VmFixture fixture;
    fixture.add_import_file("/virtual/lib/a.myb", "import \"b.myb\";\nprint(\"a\");\n");
    fixture.add_import_file("/virtual/lib/b.myb", "print(\"b\");\n");
    const auto result = fixture.run(R"(import "/virtual/lib/a.myb";
print("entry");
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "b\na\nentry\n");
    REQUIRE(result.imported_paths ==
            (std::vector<std::string>{"/virtual/lib/a.myb", "/virtual/lib/b.myb"}));
}

MYB_TEST(importer_module_top_level_let_global) {
    VmFixture fixture;
    fixture.add_import_file("settings.myb", R"(let limit = 5;
fn get_limit() {
    return limit;
}
print("settings loaded");
)");
    fixture.add_import_file("reader.myb", "print(base);\n");
    const auto imported = fixture.run(R"(import "settings.myb";
print(limit);
limit = 7;
print(get_limit());
)");
    REQUIRE(imported.exit_code == 0);
    REQUIRE(imported.stderr_bytes.empty());
    // 顶层 let 是普通全局绑定：导入后入口可读，也可重绑并被导入文件函数读到。
    REQUIRE(imported.stdout_bytes == "settings loaded\n5\n7\n");
    // 反方向同理：入口在 import 之前建立的全局绑定可被导入文件顶层代码读取。
    const auto shared = fixture.run(R"(let base = 10;
import "reader.myb";
print(base);
)");
    REQUIRE(shared.exit_code == 0);
    REQUIRE(shared.stderr_bytes.empty());
    REQUIRE(shared.stdout_bytes == "10\n10\n");
}

MYB_TEST(importer_forward_call_before_import) {
    VmFixture fixture;
    fixture.add_import_file("fwd-lib.myb", R"(fn add(a, b) {
    return a + b;
}
print("lib loaded");
)");
    const auto result = fixture.run(R"(print(add(2, 3));
import "fwd-lib.myb";
print("entry");
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    // 函数全程序预登记：import 之前的调用有效，模块顶层代码仍按 import 位置执行。
    REQUIRE(result.stdout_bytes == "5\nlib loaded\nentry\n");
}

MYB_TEST(importer_cross_file_mutual_recursion) {
    VmFixture fixture;
    fixture.add_import_file("mut-a.myb", R"(fn even(n) {
    if (n == 0) {
        return true;
    }
    return odd(n - 1);
}
)");
    fixture.add_import_file("mut-b.myb", R"(fn odd(n) {
    if (n == 0) {
        return false;
    }
    return even(n - 1);
}
)");
    const auto result = fixture.run(R"(import "mut-a.myb";
import "mut-b.myb";
print(even(10));
print(odd(7));
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "true\ntrue\n");
}

MYB_TEST(importer_cross_file_struct_forward) {
    VmFixture fixture;
    // struct-a 的字段引用 struct-b 定义的结构；struct-b 在之后才被合并。
    fixture.add_import_file("struct-a.myb", "struct Wrapper {\n    holder: Holder;\n}\n");
    fixture.add_import_file("struct-b.myb", "struct Holder {\n    value: Int64;\n}\n");
    const auto result = fixture.run(R"(import "struct-a.myb";
import "struct-b.myb";
let wrapper = Wrapper { holder: Holder { value: 1 } };
print(wrapper.holder.value);
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "1\n");
}

MYB_TEST(importer_import_outside_top_level_syntax_error) {
    VmFixture fixture;
    const std::array<std::string_view, 4> sources{
        "fn f() {\n    import \"later.myb\";\n}\n",
        "{\n    import \"later.myb\";\n}\n",
        "if (true) {\n    import \"later.myb\";\n}\n",
        "while (false) {\n    import \"later.myb\";\n}\n"};
    for (const auto source : sources) {
        const auto result = fixture.run(source);
        require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Syntax);
        REQUIRE(result.stderr_bytes.find("frontend error [Syntax]") != std::string::npos);
        // 非顶层 import 在解析阶段拒绝，不产生读取。
        REQUIRE(result.import_reads == 0);
        REQUIRE(result.failure->span.has_value());
    }
}

MYB_TEST(importer_import_keyword_rejected_as_name) {
    VmFixture fixture;
    const std::array<std::string_view, 6> sources{
        "let import = 1;\n",
        "fn import() {\n    return 1;\n}\n",
        "struct import {\n    value: Int64;\n}\n",
        "fn f(import) {\n    return import;\n}\n",
        "for (let import in range(1, 2)) {\n    print(import);\n}\n",
        "struct S {\n    import: Int64;\n}\n"};
    for (const auto source : sources) {
        const auto result = fixture.run(source);
        require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Syntax);
        REQUIRE(result.stderr_bytes.find("frontend error [Syntax]") != std::string::npos);
        REQUIRE(result.import_reads == 0);
    }
}

MYB_TEST(importer_import_path_must_be_single_string) {
    VmFixture fixture;
    const std::array<std::string_view, 3> sources{
        "import \"a\" + \"b\";\n", "import missing;\n", "import;\n"};
    for (const auto source : sources) {
        const auto result = fixture.run(source);
        require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Syntax);
        REQUIRE(result.stderr_bytes.find("frontend error [Syntax]") != std::string::npos);
        REQUIRE(result.import_reads == 0);
    }
}

MYB_TEST(importer_empty_path_rejected_at_syntax) {
    VmFixture fixture;
    const auto result = fixture.run("import \"\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Syntax);
    REQUIRE(result.import_reads == 0);
    REQUIRE(result.stderr_bytes.starts_with("fixture.myb:1:8: frontend error [Syntax]: "));
}

MYB_TEST(importer_missing_import_frontend_io) {
    VmFixture fixture;
    const auto result = fixture.run(R"(print("before");
import "missing/my file.myb";
print("after");
)");
    require_silent_failure(result, FailureDomain::Frontend, ReasonCode::IO);
    REQUIRE(result.exit_code == 1);
    REQUIRE(result.failure->os_code == 2u);
    REQUIRE(result.stderr_bytes ==
            "fixture.myb:2:8: frontend error [IO]: cannot open imported source file: "
            "missing/my file.myb (OS 2)\n");
}

MYB_TEST(importer_encoding_error_located_in_module) {
    VmFixture fixture;
    fixture.add_import_file("bad.myb", std::string("print(\"\xC3\x28\");\n"));
    const auto result = fixture.run("import \"bad.myb\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Encoding);
    REQUIRE(result.stderr_bytes.starts_with("bad.myb:1:8: frontend error [Encoding]: "));
}

MYB_TEST(importer_syntax_error_located_in_module) {
    VmFixture fixture;
    fixture.add_import_file("bad.myb", "\nlet x = ;\n");
    const auto result = fixture.run("import \"bad.myb\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Frontend, ReasonCode::Syntax);
    REQUIRE(result.stderr_bytes.starts_with("bad.myb:2:9: frontend error [Syntax]: "));
}

MYB_TEST(importer_direct_cycle) {
    VmFixture fixture;
    // 入口导入自身：解析后的路径与 read_entry 返回值相同，构成直接环。
    const auto result = fixture.run("import \"fixture.myb\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Structure, ReasonCode::Declaration);
    REQUIRE(result.exit_code == 1);
    REQUIRE(result.stderr_bytes.starts_with("fixture.myb:1:8: structure error [Declaration]: "));
    REQUIRE(result.stderr_bytes.find("cyclic import") != std::string::npos);
}

MYB_TEST(importer_indirect_cycle) {
    VmFixture fixture;
    fixture.add_import_file("a.myb", "import \"b.myb\";\n");
    fixture.add_import_file("b.myb", "import \"a.myb\";\n");
    const auto result = fixture.run("import \"a.myb\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Structure, ReasonCode::Declaration);
    // 环由 b 的 import 闭合，位置取该 import 的路径字面量。
    REQUIRE(result.stderr_bytes.starts_with("b.myb:1:8: structure error [Declaration]: "));
    REQUIRE(result.stderr_bytes.find("cyclic import") != std::string::npos);
}

MYB_TEST(importer_entry_imported_cycle) {
    VmFixture fixture;
    fixture.add_import_file("lib/a.myb", "import \"../fixture.myb\";\n");
    const auto result = fixture.run("import \"lib/a.myb\";\nprint(\"never\");\n");
    require_silent_failure(result, FailureDomain::Structure, ReasonCode::Declaration);
    REQUIRE(result.stderr_bytes.starts_with("lib/a.myb:1:8: structure error [Declaration]: "));
    REQUIRE(result.stderr_bytes.find("fixture.myb") != std::string::npos);
}

MYB_TEST(importer_depth_limit) {
    {
        // 256 层导入边是上限内，允许加载并执行。
        VmFixture fixture;
        add_chain_files(fixture, 256);
        const auto result = fixture.run("import \"d1.myb\";\nprint(\"depth ok\");\n");
        REQUIRE(result.exit_code == 0);
        REQUIRE(result.stderr_bytes.empty());
        REQUIRE(result.stdout_bytes == "depth ok\n");
        REQUIRE(result.import_reads == 256);
    }
    {
        // 第 257 层超限，位置取 d256 中触发超限的 import，退出码 3 且不执行。
        VmFixture fixture;
        add_chain_files(fixture, 257);
        const auto result = fixture.run("import \"d1.myb\";\nprint(\"never\");\n");
        require_silent_failure(result, FailureDomain::Resource, ReasonCode::Capacity);
        REQUIRE(result.exit_code == 3);
        REQUIRE(result.stderr_bytes.starts_with(
            "d256.myb:1:8: resource error [Capacity]: import depth exceeds 256"));
    }
}

MYB_TEST(importer_cross_file_declaration_conflict) {
    VmFixture fixture;
    fixture.add_import_file("conflict.myb", "fn dup() {\n    return 2;\n}\n");
    const auto result = fixture.run(R"(fn dup() {
    return 1;
}
import "conflict.myb";
print("never");
)");
    require_silent_failure(result, FailureDomain::Structure, ReasonCode::Declaration);
    REQUIRE(result.stderr_bytes.starts_with("conflict.myb:1:4: structure error [Declaration]: "));
    REQUIRE(result.stderr_bytes.find("conflicting global declaration") != std::string::npos);
}

MYB_TEST(importer_check_covers_closure_without_execution) {
    VmFixture fixture;
    fixture.add_import_file("deep.myb", "import \"deep2.myb\";\nprint(\"deep\");\n");
    fixture.add_import_file("deep2.myb", R"(print("deep2");
read_line();
let broken = 1 / 0;
)");
    const std::string source = "import \"deep.myb\";\nprint(\"main\");\n";
    const auto checked = fixture.check(source);
    REQUIRE(checked.exit_code == 0);
    REQUIRE(checked.stdout_bytes.empty());
    REQUIRE(checked.stderr_bytes.empty());
    // 闭包被完整加载（含传递导入），但顶层代码、内置调用与 stdin 读取都不执行。
    REQUIRE(checked.import_reads == 2);
    REQUIRE(checked.imported_paths ==
            (std::vector<std::string>{"deep.myb", "deep2.myb"}));
    REQUIRE(checked.native_calls == 0);
    REQUIRE(checked.stdin_reads == 0);
    // 同一程序在运行模式下会先执行模块顶层 print，再在运行时错误处停止。
    const auto executed = fixture.run(source);
    require_failure(executed, FailureDomain::Runtime, ReasonCode::Arithmetic);
    REQUIRE(executed.stdout_bytes == "deep2\n");
    REQUIRE(executed.stderr_bytes.find("deep2.myb:3:") != std::string::npos);
}

MYB_TEST(importer_module_runtime_error_preserves_output) {
    VmFixture fixture;
    fixture.add_import_file("broken.myb", "print(\"mod\");\nlet boom = 1 / 0;\n");
    const auto result = fixture.run(R"(print("start");
import "broken.myb";
print("after");
)");
    require_failure(result, FailureDomain::Runtime, ReasonCode::Arithmetic);
    REQUIRE(result.stdout_bytes == "start\nmod\n");
    REQUIRE(result.stderr_bytes.find("broken.myb:2:14: runtime error [Arithmetic]") !=
            std::string::npos);
}

MYB_TEST(importer_unicode_and_space_path) {
    VmFixture fixture;
    fixture.add_import_file("模块 目录/工具 模块.myb", "print(\"工具已加载\");\n");
    const auto result = fixture.run(R"(import "模块 目录/工具 模块.myb";
print("入口");
)");
    REQUIRE(result.exit_code == 0);
    REQUIRE(result.stderr_bytes.empty());
    REQUIRE(result.stdout_bytes == "工具已加载\n入口\n");
    REQUIRE(result.imported_paths == (std::vector<std::string>{"模块 目录/工具 模块.myb"}));
}

MYB_TEST(importer_entry_missing_exits_two) {
    for (const auto mode : {RunMode::Run, RunMode::Check}) {
        EmergencyFailure first;
        MissingEntryHost io(first);
        BuiltinRegistry registry;
        Session session(first, io, registry);
        REQUIRE(session.run({mode, "absent.myb"}) == 2);
        REQUIRE(first.is_set());
        REQUIRE(first.header().domain == FailureDomain::EntryIO);
        REQUIRE(first.header().reason == ReasonCode::IO);
        REQUIRE(first.header().os_code == 2u);
        REQUIRE(io.out.empty());
        REQUIRE(io.err.starts_with("myb: entry I/O error [IO]: cannot open source file: absent.myb"));
        REQUIRE(io.err.find("(OS 2)") != std::string::npos);
    }
}
