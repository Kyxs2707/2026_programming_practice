#include "bytecode/compiler.hpp"
#include "bytecode/verify.hpp"
#include "frontend/driver.hpp"
#include "runtime/object.hpp"
#include "semantic/checker.hpp"
#include "test_hooks.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <type_traits>
using namespace myb;

namespace {
/** @brief 构造具有各类副表的单元，供测试分别核对指令和协议约束。 */
CodeUnit unit_with(std::vector<Instruction> instructions) {
    CodeUnit unit;
    unit.constants = {Value{true}};
    unit.local_count = 3;
    unit.calls = {{0, 0}, {0, 1}, {0, 2}};
    unit.constructions = {{0, {}}, {0, {0}}, {0, {0, 1}}};
    unit.local_compares = {{0, 1, CompareOp::Less}};
    unit.swap_sites = {{0, 1, 2, 0, {}, {}, {}}};
    unit.iterations = {{0}, {1}};
    unit.instructions = std::move(instructions);
    unit.locations.resize(unit.instructions.size());
    return unit;
}
/** @brief 要求损坏产物报告 Internal/Invariant，并保留宿主故障退出码。 */
void rejects(CodeUnit unit) {
    EmergencyFailure first;
    bool rejected = false;
    try {
        verify(unit, first);
    } catch (const HostFailure &ex) {
        rejected = ex.header().domain == FailureDomain::Internal &&
                   ex.header().reason == ReasonCode::Invariant && exit_code(ex.header()) == 3;
    }
    REQUIRE(rejected);
}
/** @brief 同时检查入口可达和不可达的损坏指令。 */
void rejects_both(std::vector<Instruction> instructions) {
    rejects(unit_with(instructions));
    // 在前方添加终止指令后，跳转编号仍须引用原指令。
    for (auto &ins : instructions) {
        if (ins.op == Op::JUMP || ins.op == Op::JUMP_FALSE || ins.op == Op::JUMP_TRUE ||
            ins.op == Op::JUMP_IF_FALSE_COMPARE || ins.op == Op::JUMP_IF_FALSE_COMPARE_LOCAL)
            ++ins.a;
        if (ins.op == Op::ITER_NEXT)
            ++ins.b;
    }
    instructions.insert(instructions.begin(), {Op::HALT, 0, 0});
    rejects(unit_with(std::move(instructions)));
}
/** @brief 核对预期最大操作数深度，并确认同一片段不可达时不增加容量。 */
void accepts_both(CodeUnit unit, std::uint32_t maximum) {
    EmergencyFailure first;
    verify(unit, first);
    REQUIRE(unit.max_operand == maximum);
    for (auto &ins : unit.instructions) {
        if (ins.op == Op::JUMP || ins.op == Op::JUMP_FALSE || ins.op == Op::JUMP_TRUE ||
            ins.op == Op::JUMP_IF_FALSE_COMPARE || ins.op == Op::JUMP_IF_FALSE_COMPARE_LOCAL)
            ++ins.a;
        if (ins.op == Op::ITER_NEXT)
            ++ins.b;
    }
    unit.instructions.insert(unit.instructions.begin(), {Op::HALT, 0, 0});
    unit.locations.resize(unit.instructions.size());
    verify(unit, first);
    REQUIRE(unit.max_operand == 0);
}
} // namespace

MYB_TEST(bytecode_layout) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source =
        sources.add("layout.myb",
                    "let x=3; fn f(p){let before=x;let x=x+1;if(false){let y=unknown;}return p;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    REQUIRE(program.units.size() == 2);
    const auto &fn = program.units[1];
    REQUIRE(fn.local_count == 4);
    REQUIRE(fn.instructions[0].op == Op::DECL_LOCAL);
    REQUIRE(fn.instructions[0].a == 1);
    REQUIRE(fn.instructions[1].op == Op::LOAD_GLOBAL);
    REQUIRE(program.names[fn.instructions[1].a] == "x");
    bool self = false, unknown = false;
    for (std::size_t i = 0; i + 1 < fn.instructions.size(); ++i) {
        if (fn.instructions[i].op == Op::DECL_LOCAL && fn.instructions[i].a == 2)
            self = fn.instructions[i + 1].op == Op::LOAD_LOCAL && fn.instructions[i + 1].a == 2;
        if (fn.instructions[i].op == Op::LOAD_GLOBAL)
            unknown |= program.names[fn.instructions[i].a] == "unknown";
    }
    REQUIRE(self);
    REQUIRE(unknown);

    const auto nested_source =
        sources.add("nested-layout.myb", "fn nested(a,b){let outside=a;while(b){let loop=a;"
                                         "if(a){let inside=b;continue;}else{let other=b;break;}}"
                                         "{let tail=b;}return a;}");
    auto nested_ast = Driver(sources, nested_source).parse();
    auto nested_checked = Checker(first).check(*nested_ast);
    auto layout = BindingLayout::build(nested_checked);
    const auto &decl = dynamic_cast<const FunctionDecl &>(nested_ast->items()[0]);
    const auto &body = decl.body();
    const auto &loop = dynamic_cast<const WhileStmt &>(body.statements()[1]);
    const auto &branch = dynamic_cast<const IfStmt &>(loop.body().statements()[1]);
    const auto &tail = dynamic_cast<const BlockStmt &>(body.statements()[2]);
    const auto &slots = layout.units[1];
    REQUIRE(slots.parameter_count == 2);
    REQUIRE(slots.local_count == 7);
    REQUIRE(slots.slots.at(&body.statements()[0]) == 2);
    REQUIRE(slots.slots.at(&loop.body().statements()[0]) == 3);
    REQUIRE(slots.slots.at(&branch.then_body().statements()[0]) == 4);
    REQUIRE(slots.slots.at(&dynamic_cast<const BlockStmt &>(*branch.else_body()).statements()[0]) ==
            5);
    REQUIRE(slots.slots.at(&tail.statements()[0]) == 6);
    REQUIRE(slots.ranges.at(&body).first == 2 && slots.ranges.at(&body).count == 5);
    REQUIRE(slots.ranges.at(&loop).first == 3 && slots.ranges.at(&loop).count == 3);
    REQUIRE(slots.ranges.at(&branch).first == 4 && slots.ranges.at(&branch).count == 2);
    CompiledProgram nested(roots);
    BytecodeCompiler(heap, roots, first).compile(nested_checked, nested);
    const auto &code = nested.units[1];
    REQUIRE(code.parameter_count == 2 && code.local_count == 7);
    bool parameter0 = false, parameter1 = false;
    std::size_t loop_clears = 0;
    for (std::size_t i = 0; i < code.instructions.size(); ++i) {
        const auto ins = code.instructions[i];
        if (ins.op == Op::LOAD_LOCAL) {
            parameter0 |= ins.a == 0;
            parameter1 |= ins.a == 1;
        }
        if (ins.op == Op::CLEAR_LOCALS && ins.a == 3 && ins.b == 3) {
            ++loop_clears;
            REQUIRE(code.instructions.at(i + 1).op == Op::JUMP);
        }
        REQUIRE(code.locations[i].source == nested_source);
    }
    REQUIRE(parameter0 && parameter1);
    REQUIRE(loop_clears == 3); // continue、break 和正常循环末尾均清除完整循环区间。
    REQUIRE(nested.units[0].instructions.back().op == Op::HALT);
    REQUIRE(code.instructions[code.instructions.size() - 2].op == Op::CONST);
    REQUIRE(std::holds_alternative<NullValue>(code.constants.back().data));
    REQUIRE(code.instructions.back().op == Op::RETURN);

    // 完整语法和动态错误均生成产物，编译过程不读取运行值。
    const auto syntax_source =
        sources.add("complete-syntax.myb",
                    "struct Pair{left:Int64;right:String;}let x=x;missing(1,2);"
                    "Pair{left:unknown,left:wrong()};Pair{};"
                    "let a=[1,2];a[0]=3;a[0];a[:];a[1:];a[:2];a[0:2];"
                    "let p=Pair{left:1,right:\"s\"};p.left=2;p.left;"
                    "fn f(a,b){return a;}f();"
                    "fn dead(){return;for(let item in [1]){let local=item;"
                    "if(true&&false||true){continue;}else{break;}}return 2;}"
                    "for(let item in a){while(false){break;}if(item==1){continue;}break;}");
    auto syntax_ast = Driver(sources, syntax_source).parse();
    auto syntax_checked = Checker(first).check(*syntax_ast);
    CompiledProgram syntax(roots);
    BytecodeCompiler(heap, roots, first).compile(syntax_checked, syntax);
    REQUIRE(syntax.units.size() == 3);
    const auto &plans = syntax.units[0].constructions;
    REQUIRE(plans[0].fields.size() == 2);
    REQUIRE(plans[0].fields[0] == plans[0].fields[1]);
    REQUIRE(syntax.names[plans[0].fields[0]] == "left");
    REQUIRE(plans[1].fields.empty());
    REQUIRE(syntax.units[0].calls[0].arity == 2);
}

MYB_TEST(bytecode_do_while_and_updates) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source = sources.add(
        "updates.myb",
        "struct P{n:Int64;} fn f(p,a){let i=0;do{i++;a[i-1]+=i;p.n+=1;p.n++;continue;}while(i<3);"
        "return i;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    REQUIRE(program.units.size() == 2);
    const auto &code = program.units[1];
    // 目标定位只使用接收对象与下标，不分配隐藏临时槽：参数 p、a 与局部 i 共三个槽。
    REQUIRE(code.local_count == 3);
    bool duplicated = false, swapped = false, rotated = false;
    for (const auto &ins : code.instructions) {
        duplicated |= ins.op == Op::DUP2;
        swapped |= ins.op == Op::SWAP;
        rotated |= ins.op == Op::ROT3;
    }
    REQUIRE(duplicated && swapped && rotated);
    // do-while 先编译循环体，随后条件与假跳转，最后是回到体首的回边跳转。
    std::size_t back_edge = code.instructions.size();
    for (std::size_t i = 0; i < code.instructions.size(); ++i) {
        const auto ins = code.instructions[i];
        if (ins.op == Op::JUMP && ins.a < i) {
            back_edge = i;
            break;
        }
    }
    REQUIRE(back_edge > 0);
    const auto exit = code.instructions[back_edge - 1];
    REQUIRE(exit.op == Op::JUMP_IF_FALSE_COMPARE);
    REQUIRE(exit.a == back_edge + 1);
    // continue 跳到条件入口，而不是循环体开头。
    const std::size_t condition_start = back_edge - 3; // LOAD_LOCAL/CONST/JUMP_IF_FALSE_COMPARE
    bool continue_to_condition = false;
    for (std::size_t i = 0; i < condition_start; ++i) {
        const auto ins = code.instructions[i];
        continue_to_condition |= ins.op == Op::JUMP && ins.a == condition_start;
    }
    REQUIRE(continue_to_condition);
}

MYB_TEST(bytecode_local_updates) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source = sources.add(
        "local-updates.myb",
        "let g=1;g+=1;fn f(p){let i=1;i+=1;i++;--i;p+=1;let j;j+=1;"
        "let k=1;k+=1.0;let s=\"a\";s+=1;let a=[0];let x=0;a[x]+=1;return i;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    const auto &code = program.units[1];
    const auto contains = [](const CodeUnit &unit, Op op, std::uint32_t a, std::uint32_t b) {
        return std::any_of(unit.instructions.begin(), unit.instructions.end(),
                           [&](const Instruction &ins) {
                               return ins.op == op && ins.a == a && ins.b == b;
                           });
    };
    // 形参与带初始化器的 let 上的 +=1、++、-- 各融合为一条指令，结果模式区分前缀与后缀。
    REQUIRE(contains(code, Op::INC_LOCAL, 0, 0)); // p += 1
    REQUIRE(contains(code, Op::INC_LOCAL, 1, 0)); // i += 1
    REQUIRE(contains(code, Op::INC_LOCAL, 1, 2)); // i++
    REQUIRE(contains(code, Op::DEC_LOCAL, 1, 1)); // --i
    // String 目标在词法上已初始化，仍融合；类型错误留给运行时报告。
    REQUIRE(contains(code, Op::INC_LOCAL, 4, 0)); // s += 1
    // 未初始化的 let 与 Float64 字面量保持原读取序列，确保未初始化与类型错误位置不变。
    REQUIRE(!contains(code, Op::INC_LOCAL, 2, 0)); // let j; j += 1
    REQUIRE(!contains(code, Op::INC_LOCAL, 3, 0)); // k += 1.0
    // 下标目标保持 DUP2/GET_INDEX/BINARY/ROT3/SET_INDEX 序列。
    REQUIRE(contains(code, Op::SET_INDEX, 0, 0));
    // 文件顶层 let 是全局目标，不生成局部自增。
    REQUIRE(!contains(program.units[0], Op::INC_LOCAL, 0, 0));
}

MYB_TEST(bytecode_index_fusions) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source = sources.add(
        "index-fusions.myb",
        "let g=[0];g[0]=1;fn f(a,i,j){let x=a[i];a[i]=j;let y=a[j]+1;a[j]+=1;"
        "let k;a[k]=0;a[(i)]=(a)[(j)];let z=a[0];return x+y+z;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    REQUIRE(program.units.size() == 2);
    const auto &code = program.units[1];
    const auto count = [](const CodeUnit &unit, Op op) {
        return std::count_if(unit.instructions.begin(), unit.instructions.end(),
                             [&](const Instruction &ins) { return ins.op == op; });
    };
    const auto contains = [](const CodeUnit &unit, Op op, std::uint32_t a, std::uint32_t b) {
        return std::any_of(unit.instructions.begin(), unit.instructions.end(),
                           [&](const Instruction &ins) {
                               return ins.op == op && ins.a == a && ins.b == b;
                           });
    };
    // 读取与普通赋值的接收者、下标都是已初始化局部时各生成一条融合指令；分组只剥去语法包装。
    REQUIRE(contains(code, Op::GET_INDEX_LOCAL, 0, 1)); // x = a[i]
    REQUIRE(contains(code, Op::GET_INDEX_LOCAL, 0, 2)); // a[j] + 1 与 (a)[(j)]
    REQUIRE(contains(code, Op::SET_INDEX_LOCAL, 0, 1)); // a[i] = j 与 a[(i)] = ...
    REQUIRE(count(code, Op::GET_INDEX_LOCAL) == 3);
    REQUIRE(count(code, Op::SET_INDEX_LOCAL) == 2);
    // 复合赋值、未初始化下标与常量下标保持原序列。
    REQUIRE(count(code, Op::GET_INDEX) == 2); // a[j] += 1 的旧值读取与 a[0]
    REQUIRE(count(code, Op::SET_INDEX) == 2); // a[j] += 1 与 a[k] = 0
    REQUIRE(!contains(code, Op::SET_INDEX_LOCAL, 0, 5));
    REQUIRE(contains(code, Op::LOAD_LOCAL, 5, 0));
    // 文件顶层 let 是全局目标，接收者名称不解析为局部。
    REQUIRE(!contains(program.units[0], Op::SET_INDEX_LOCAL, 0, 0));
}

MYB_TEST(bytecode_condition_branches) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source = sources.add(
        "condition-branches.myb",
        "fn f(a,b,c,d){if(a<b&&c<d){return 1;}while(a<b){a+=1;}"
        "do{c+=1;}while(c<d);if(a<b||c<d){return 2;}if(a){return 3;}return 0;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    const auto &code = program.units[1];
    std::size_t compared_jumps = 0, local_compared_jumps = 0, false_jumps = 0, true_jumps = 0;
    std::size_t bool_checks = 0;
    std::size_t compares = 0, dups = 0;
    for (const auto &ins : code.instructions) {
        compared_jumps += ins.op == Op::JUMP_IF_FALSE_COMPARE;
        local_compared_jumps += ins.op == Op::JUMP_IF_FALSE_COMPARE_LOCAL;
        false_jumps += ins.op == Op::JUMP_FALSE;
        true_jumps += ins.op == Op::JUMP_TRUE;
        bool_checks += ins.op == Op::CHECK_BOOL;
        compares += ins.op == Op::COMPARE;
        dups += ins.op == Op::DUP;
    }
    // if 的 && 两侧、while 与 do-while 条件各生成一次比较跳转，不物化 Bool。
    // 四个比较的操作数都是形参局部，全部使用槽位比较跳转。
    REQUIRE(compared_jumps == 0);
    REQUIRE(local_compared_jumps == 4);
    REQUIRE(code.local_compares.size() == 4);
    // `||` 与非比较条件保持“求值 + 严格检查 + 假跳转”，右操作数为比较时跳过冗余检查。
    REQUIRE(false_jumps == 2);
    REQUIRE(true_jumps == 1);
    REQUIRE(bool_checks == 0);
    REQUIRE(compares == 2);
    REQUIRE(dups == 1);
}

MYB_TEST(bytecode_condition_slots) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    const auto source = sources.add(
        "condition-slots.myb",
        "let g=1;let h=2;if(g<h){print(1);}fn f(a,b,c,d){if(a<b){return 1;}"
        "while(a<c){a+=1;}do{b+=1;}while(b<d);if(a<1){return 2;}if(a&&b){return 3;}return 0;}");
    auto ast = Driver(sources, source).parse();
    auto checked = Checker(first).check(*ast);
    CompiledProgram program(roots);
    BytecodeCompiler(heap, roots, first).compile(checked, program);
    REQUIRE(program.units.size() == 2);
    const auto &code = program.units[1];
    const auto count = [](const CodeUnit &unit, Op op) {
        return std::count_if(unit.instructions.begin(), unit.instructions.end(),
                             [&](const Instruction &ins) { return ins.op == op; });
    };
    // 形参 a、b、c、d 依次为槽位 0–3；三个条件比较各登记一个站点。
    REQUIRE(code.local_compares.size() == 3);
    REQUIRE(code.local_compares[0].lhs == 0 && code.local_compares[0].rhs == 1);
    REQUIRE(code.local_compares[1].lhs == 0 && code.local_compares[1].rhs == 2);
    REQUIRE(code.local_compares[2].lhs == 1 && code.local_compares[2].rhs == 3);
    for (const auto &site : code.local_compares)
        REQUIRE(site.op == CompareOp::Less);
    REQUIRE(count(code, Op::JUMP_IF_FALSE_COMPARE_LOCAL) == 3);
    // 常量操作数与 `&&` 的非比较操作数保持原序列。
    REQUIRE(count(code, Op::JUMP_IF_FALSE_COMPARE) == 1);
    REQUIRE(count(code, Op::JUMP_FALSE) == 2);
    // 文件顶层 let 是全局目标，不登记局部比较站点。
    REQUIRE(program.units[0].local_compares.empty());
    REQUIRE(count(program.units[0], Op::JUMP_IF_FALSE_COMPARE_LOCAL) == 0);
}

MYB_TEST(bytecode_verify) {
    EmergencyFailure first;
    CodeUnit unit;
    unit.constants = {Value{true}};
    unit.instructions = {{Op::CONST, 0, 0},
                         {Op::JUMP_FALSE, 4, 0},
                         {Op::CONST, 0, 0},
                         {Op::DROP, 0, 0},
                         {Op::HALT, 0, 0}};
    unit.locations.resize(unit.instructions.size());
    verify(unit, first);
    REQUIRE(unit.max_operand == 1);
    rejects_both({{Op::JUMP, 99, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::JUMP_FALSE, 3, 0}, {Op::CONST, 0, 0}, {Op::HALT, 0, 0}});

    // 每个 Op 至少有一个合法路径；GET_SLICE 的四个端点组合分别核对。
    auto all =
        unit_with({{Op::DECL_LOCAL, 0, 0},  {Op::DECL_GLOBAL, 0, 0},  {Op::CONST, 0, 0},
                   {Op::DUP, 0, 0},         {Op::SWAP, 0, 0},         {Op::DUP2, 0, 0},
                   {Op::ROT3, 0, 0},        {Op::ROT4, 0, 0},         {Op::DROP, 0, 0},
                   {Op::DROP, 0, 0},        {Op::STORE_LOCAL, 0, 0},  {Op::STORE_GLOBAL, 0, 0},
                   {Op::LOAD_LOCAL, 0, 0},  {Op::LOAD_GLOBAL, 0, 0},  {Op::BINARY, 0, 0},
                   {Op::UNARY, 0, 0},       {Op::CONST, 0, 0},        {Op::COMPARE, 0, 0},
                   {Op::CHECK_BOOL, 0, 0},  {Op::DROP, 0, 0},         {Op::CONST, 0, 0},
                   {Op::JUMP_FALSE, 22, 0}, {Op::CONST, 0, 0},        {Op::JUMP_TRUE, 24, 0},
                   {Op::JUMP, 25, 0},       {Op::PRECALL, 0, 0},      {Op::CALL, 0, 0},
                   {Op::DROP, 0, 0},        {Op::PRECALL, 1, 0},      {Op::CONST, 0, 0},
                   {Op::CALL, 1, 0},        {Op::DROP, 0, 0},         {Op::PRECALL, 2, 0},
                   {Op::CONST, 0, 0},       {Op::CONST, 0, 0},        {Op::CALL, 2, 0},
                   {Op::DROP, 0, 0},        {Op::CONST, 0, 0},        {Op::CONST, 0, 0},
                   {Op::BUILD_ARRAY, 2, 0}, {Op::DROP, 0, 0},         {Op::CHECK_STRUCT, 2, 0},
                   {Op::CONST, 0, 0},       {Op::CHECK_FIELD, 2, 0},  {Op::CONST, 0, 0},
                   {Op::CHECK_FIELD, 2, 1}, {Op::BUILD_STRUCT, 2, 0}, {Op::DROP, 0, 0},
                   {Op::CONST, 0, 0},       {Op::GET_FIELD, 0, 0},    {Op::DROP, 0, 0},
                   {Op::CONST, 0, 0},       {Op::CONST, 0, 0},        {Op::GET_INDEX, 0, 0},
                   {Op::DROP, 0, 0},        {Op::GET_INDEX_LOCAL, 0, 1}, {Op::DROP, 0, 0},
                   {Op::CONST, 0, 0},       {Op::GET_SLICE, 0, 0},    {Op::DROP, 0, 0},
                   {Op::CONST, 0, 0},       {Op::CONST, 0, 0},
                   {Op::GET_SLICE, 1, 0},   {Op::DROP, 0, 0},         {Op::CONST, 0, 0},
                   {Op::CONST, 0, 0},       {Op::GET_SLICE, 2, 0},    {Op::DROP, 0, 0},
                   {Op::CONST, 0, 0},       {Op::CONST, 0, 0},        {Op::CONST, 0, 0},
                   {Op::GET_SLICE, 3, 0},   {Op::DROP, 0, 0},         {Op::CONST, 0, 0},
                   {Op::CONST, 0, 0},       {Op::SET_FIELD, 0, 0},    {Op::CONST, 0, 0},
                   {Op::CONST, 0, 0},       {Op::CONST, 0, 0},        {Op::SET_INDEX, 0, 0},
                   {Op::CONST, 0, 0},       {Op::SET_INDEX_LOCAL, 0, 1},
                   {Op::CONST, 0, 0},       {Op::ITER_BEGIN, 0, 0},   {Op::ITER_NEXT, 0, 85},
                   {Op::ITER_END, 0, 0},    {Op::INC_LOCAL, 0, 0},    {Op::DEC_LOCAL, 0, 2},
                   {Op::DROP, 0, 0},        {Op::CONST, 0, 0},        {Op::CONST, 0, 0},
                   {Op::JUMP_IF_FALSE_COMPARE, 92, static_cast<std::uint32_t>(CompareOp::Less)},
                   {Op::JUMP_IF_FALSE_COMPARE_LOCAL, 93, 0},
                   {Op::CLEAR_LOCALS, 0, 3}, {Op::SWAP_INDEX_LOCAL, 0, 0}, {Op::HALT, 0, 0}});
    std::array<bool, static_cast<std::size_t>(Op::ITER_END) + 1> covered{};
    for (const auto ins : all.instructions)
        covered[static_cast<std::size_t>(ins.op)] = true;
    covered[static_cast<std::size_t>(Op::RETURN)] = true;
    REQUIRE(std::all_of(covered.begin(), covered.end(), [](bool value) { return value; }));
    accepts_both(all, 4);
    accepts_both(unit_with({{Op::CONST, 0, 0}, {Op::RETURN, 0, 0}}), 1);
    accepts_both(unit_with({{Op::PRECALL, 2, 0},
                            {Op::CONST, 0, 0},
                            {Op::PRECALL, 1, 0},
                            {Op::CONST, 0, 0},
                            {Op::CALL, 1, 0},
                            {Op::CALL, 2, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 2);
    accepts_both(unit_with({{Op::CHECK_STRUCT, 1, 0},
                            {Op::CHECK_STRUCT, 0, 0},
                            {Op::BUILD_STRUCT, 0, 0},
                            {Op::CHECK_FIELD, 1, 0},
                            {Op::BUILD_STRUCT, 1, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 1);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::ITER_BEGIN, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::ITER_BEGIN, 1, 0},
                            {Op::ITER_END, 1, 0},
                            {Op::ITER_END, 0, 0},
                            {Op::HALT, 0, 0}}),
                 1);
    // RETURN 允许活动遍历交由帧统一清理。
    accepts_both(
        unit_with(
            {{Op::CONST, 0, 0}, {Op::ITER_BEGIN, 0, 0}, {Op::CONST, 0, 0}, {Op::RETURN, 0, 0}}),
        1);

    for (std::size_t i = 0; i < all.instructions.size(); ++i) {
        const auto op = all.instructions[i].op;
        if (op != Op::CLEAR_LOCALS && op != Op::CHECK_FIELD && op != Op::ITER_NEXT &&
            op != Op::INC_LOCAL && op != Op::DEC_LOCAL && op != Op::JUMP_IF_FALSE_COMPARE &&
            op != Op::JUMP_IF_FALSE_COMPARE_LOCAL && op != Op::GET_INDEX_LOCAL &&
            op != Op::SET_INDEX_LOCAL) {
            auto bad = all;
            bad.instructions[i].b = 1;
            rejects_both(std::move(bad.instructions));
        }
    }
    // 自增/自减的结果模式只接受 0、1、2，槽位必须落在局部区。
    for (const auto op : {Op::INC_LOCAL, Op::DEC_LOCAL}) {
        rejects_both({{op, 0, 3}, {Op::HALT, 0, 0}});
        rejects_both({{op, 3, 0}, {Op::HALT, 0, 0}});
    }
    // 下标融合指令的两个槽位都必须落在局部区，读取不消费操作数、写入消费一个。
    for (const auto op : {Op::GET_INDEX_LOCAL, Op::SET_INDEX_LOCAL}) {
        rejects_both({{op, 3, 0}, {Op::HALT, 0, 0}});
        rejects_both({{op, 0, 3}, {Op::HALT, 0, 0}});
    }
    rejects_both({{Op::SET_INDEX_LOCAL, 0, 1}, {Op::HALT, 0, 0}});
    accepts_both(unit_with({{Op::GET_INDEX_LOCAL, 0, 1}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}}), 1);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::SET_INDEX_LOCAL, 0, 1},
                            {Op::HALT, 0, 0}}),
                 1);
    // 条件比较跳转的目标必须在单元内，比较种类必须是六种之一。
    rejects_both({{Op::JUMP_IF_FALSE_COMPARE, 9, static_cast<std::uint32_t>(CompareOp::Less)},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::JUMP_IF_FALSE_COMPARE, 1, 99}, {Op::HALT, 0, 0}});
    // 局部槽比较跳转的目标与站点都必须在单元表内，站点槽位与比较种类须有效。
    rejects_both({{Op::JUMP_IF_FALSE_COMPARE_LOCAL, 9, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::JUMP_IF_FALSE_COMPARE_LOCAL, 1, 1}, {Op::HALT, 0, 0}});
    auto bad_compare = unit_with({{Op::JUMP_IF_FALSE_COMPARE_LOCAL, 1, 0}, {Op::HALT, 0, 0}});
    bad_compare.local_compares[0].rhs = 3;
    rejects(std::move(bad_compare));
    bad_compare = unit_with({{Op::JUMP_IF_FALSE_COMPARE_LOCAL, 1, 0}, {Op::HALT, 0, 0}});
    bad_compare.local_compares[0].op = static_cast<CompareOp>(99);
    rejects(std::move(bad_compare));
    accepts_both(unit_with({{Op::JUMP_IF_FALSE_COMPARE_LOCAL, 1, 0}, {Op::HALT, 0, 0}}), 0);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::JUMP_IF_FALSE_COMPARE, 3,
                             static_cast<std::uint32_t>(CompareOp::Less)},
                            {Op::HALT, 0, 0}}),
                 2);
    for (const auto op :
         {Op::DUP, Op::SWAP, Op::DUP2, Op::ROT3, Op::ROT4, Op::DROP, Op::CHECK_BOOL, Op::RETURN,
          Op::HALT, Op::GET_INDEX, Op::SET_INDEX})
        rejects_both({{op, 1, 0}, {Op::HALT, 0, 0}});
    // 四个栈操作指令的栈深效应与下溢。
    for (const auto op : {Op::SWAP, Op::DUP2, Op::ROT3, Op::ROT4})
        rejects_both({{op, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::SWAP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::DUP2, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::CONST, 0, 0}, {Op::ROT3, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0},
                  {Op::CONST, 0, 0},
                  {Op::CONST, 0, 0},
                  {Op::ROT4, 0, 0},
                  {Op::HALT, 0, 0}});
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::SWAP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 2);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::DUP2, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 4);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::ROT3, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 3);
    accepts_both(unit_with({{Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::CONST, 0, 0},
                            {Op::ROT4, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::DROP, 0, 0},
                            {Op::HALT, 0, 0}}),
                 4);
    for (const auto ins : std::vector<Instruction>{{static_cast<Op>(65535), 0, 0},
                                                   {Op::CONST, 1, 0},
                                                   {Op::DECL_LOCAL, 3, 0},
                                                   {Op::LOAD_LOCAL, 3, 0},
                                                   {Op::STORE_LOCAL, 3, 0},
                                                   {Op::CLEAR_LOCALS, 2, 2},
                                                   {Op::CLEAR_LOCALS, 4, 0},
                                                   {Op::UNARY, 3, 0},
                                                   {Op::BINARY, 6, 0},
                                                   {Op::COMPARE, 6, 0},
                                                   {Op::GET_SLICE, 4, 0},
                                                   {Op::PRECALL, 3, 0},
                                                   {Op::CALL, 3, 0},
                                                   {Op::CHECK_STRUCT, 3, 0},
                                                   {Op::BUILD_STRUCT, 3, 0},
                                                   {Op::CHECK_FIELD, 1, 1},
                                                   {Op::ITER_BEGIN, 2, 0},
                                                   {Op::ITER_NEXT, 0, 99},
                                                   {Op::ITER_END, 2, 0}})
        rejects_both({ins, {Op::HALT, 0, 0}});

    // 普通栈效应、终止深度、调用配对、字段顺序与遍历生命周期。
    for (const auto op : {Op::DUP, Op::STORE_LOCAL, Op::STORE_GLOBAL, Op::UNARY, Op::BINARY,
                          Op::COMPARE, Op::CHECK_BOOL, Op::GET_FIELD, Op::GET_INDEX, Op::GET_SLICE,
                          Op::SET_FIELD, Op::SET_INDEX, Op::ITER_BEGIN, Op::RETURN})
        rejects_both({{op, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::BUILD_ARRAY, 1, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::JUMP_FALSE, 1, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::JUMP_TRUE, 1, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::CONST, 0, 0}, {Op::RETURN, 0, 0}});
    rejects_both({{Op::CALL, 0, 0}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::PRECALL, 0, 0}, {Op::CALL, 1, 0}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::PRECALL, 1, 0}, {Op::CALL, 1, 0}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::PRECALL, 1, 0},
                  {Op::CONST, 0, 0},
                  {Op::CONST, 0, 0},
                  {Op::CALL, 1, 0},
                  {Op::DROP, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::PRECALL, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::PRECALL, 0, 0}, {Op::CONST, 0, 0}, {Op::RETURN, 0, 0}});
    rejects_both({{Op::CONST, 0, 0},
                  {Op::JUMP_FALSE, 4, 0},
                  {Op::PRECALL, 0, 0},
                  {Op::JUMP, 4, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::BUILD_STRUCT, 0, 0}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::CHECK_FIELD, 1, 0}, {Op::DROP, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 2, 0},
                  {Op::CONST, 0, 0},
                  {Op::CHECK_FIELD, 2, 1},
                  {Op::BUILD_STRUCT, 2, 0},
                  {Op::DROP, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 1, 0},
                  {Op::CONST, 0, 0},
                  {Op::CHECK_FIELD, 1, 0},
                  {Op::CHECK_FIELD, 1, 0},
                  {Op::BUILD_STRUCT, 1, 0},
                  {Op::DROP, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 1, 0},
                  {Op::CONST, 0, 0},
                  {Op::BUILD_STRUCT, 1, 0},
                  {Op::DROP, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 1, 0},
                  {Op::CONST, 0, 0},
                  {Op::CHECK_FIELD, 2, 0},
                  {Op::BUILD_STRUCT, 1, 0},
                  {Op::DROP, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CHECK_STRUCT, 0, 0}, {Op::CONST, 0, 0}, {Op::RETURN, 0, 0}});
    rejects_both({{Op::ITER_NEXT, 0, 1}, {Op::HALT, 0, 0}});
    rejects_both({{Op::ITER_END, 0, 0}, {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0},
                  {Op::ITER_BEGIN, 0, 0},
                  {Op::CONST, 0, 0},
                  {Op::ITER_BEGIN, 0, 0},
                  {Op::ITER_END, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0},
                  {Op::ITER_BEGIN, 0, 0},
                  {Op::CONST, 0, 0},
                  {Op::ITER_BEGIN, 1, 0},
                  {Op::ITER_END, 0, 0},
                  {Op::ITER_END, 1, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0},
                  {Op::ITER_BEGIN, 0, 0},
                  {Op::ITER_END, 0, 0},
                  {Op::ITER_END, 0, 0},
                  {Op::HALT, 0, 0}});
    rejects_both({{Op::CONST, 0, 0}, {Op::ITER_BEGIN, 0, 0}, {Op::HALT, 0, 0}});

    auto bad_table = unit_with({{Op::HALT, 0, 0}});
    bad_table.locations.clear();
    rejects(bad_table);
    bad_table = unit_with({{Op::HALT, 0, 0}});
    bad_table.parameter_count = 4;
    rejects(bad_table);
    bad_table = unit_with({{Op::HALT, 0, 0}});
    bad_table.iterations[0].slot = 3;
    rejects(bad_table);
    bad_table = unit_with({{Op::HALT, 0, 0}});
    bad_table.statement_boundaries = {1};
    bad_table.boundary_iterations = {{}};
    rejects(bad_table);
    bad_table.statement_boundaries = {0};
    bad_table.boundary_iterations = {{2}};
    rejects(bad_table);
    bad_table.statement_boundaries = {0};
    bad_table.boundary_iterations.clear();
    rejects(bad_table);

    // 程序级核验补充检查名称所属表，以及顶层和函数各自的终止指令。
    RootRegistry roots;
    const auto rejects_program = [&](auto damage) {
        EmergencyFailure failure;
        CompiledProgram program(roots);
        program.names = {"f", "T", "field"};
        program.units = {unit_with({{Op::HALT, 0, 0}}),
                         unit_with({{Op::CONST, 0, 0}, {Op::RETURN, 0, 0}})};
        program.functions = {{0, 0, 1, {}}};
        damage(program);
        bool rejected = false;
        try {
            verify(program, failure);
        } catch (const HostFailure &ex) {
            rejected = ex.header().domain == FailureDomain::Internal && exit_code(ex.header()) == 3;
        }
        REQUIRE(rejected);
    };
    for (const auto op :
         {Op::DECL_GLOBAL, Op::LOAD_GLOBAL, Op::STORE_GLOBAL, Op::GET_FIELD, Op::SET_FIELD})
        rejects_program([&](CompiledProgram &p) { p.units[1].instructions[0] = {op, 3, 0}; });
    rejects_program([](CompiledProgram &p) { p.units[1].calls[0].target = 3; });
    rejects_program([](CompiledProgram &p) { p.units[1].constructions[0].type = 3; });
    rejects_program([](CompiledProgram &p) { p.units[1].constructions[1].fields[0] = 3; });
    rejects_program([](CompiledProgram &p) { p.functions[0].name = 3; });
    rejects_program([](CompiledProgram &p) { p.functions[0].unit = 2; });
    rejects_program([](CompiledProgram &p) { p.functions[0].unit = 0; });
    rejects_program([](CompiledProgram &p) { p.functions[0].arity = 1; });
    rejects_program(
        [](CompiledProgram &p) { p.units.emplace_back(unit_with({{Op::HALT, 0, 0}})); });
    rejects_program([](CompiledProgram &p) { p.top_unit = 2; });
    rejects_program([](CompiledProgram &p) {
        p.units[0] = unit_with({{Op::CONST, 0, 0}, {Op::RETURN, 0, 0}});
    });
    rejects_program([](CompiledProgram &p) { p.units[1] = unit_with({{Op::HALT, 0, 0}}); });
}

MYB_TEST(bytecode_constant_roots) {
    EmergencyFailure first;
    RootRegistry roots;
    Heap heap(roots, first);
    SourceManager sources(first);
    CompiledProgram program(roots);
    static_assert(std::is_nothrow_constructible_v<CompiledProgram, RootRegistry &>);
    TestHooks::force_gc(true);
    try {
        std::string text = "fn f(){return \"kept\";} \"top\";";
        // 迫使各单元常量表与代码单元表增长，根提供者须重新枚举容器内容。
        for (int i = 0; i < 24; ++i)
            text += "fn unused" + std::to_string(i) + "(){\"first" + std::to_string(i) +
                    "\";\"second" + std::to_string(i) + "\";return \"last" + std::to_string(i) +
                    "\";}";
        const auto source = sources.add("roots.myb", text);
        auto ast = Driver(sources, source).parse();
        auto checked = Checker(first).check(*ast);
        BytecodeCompiler(heap, roots, first).compile(checked, program);
        ast.reset();
        heap.collect();
        REQUIRE(program.units.size() == 26);
        REQUIRE(std::get<StringRef>(program.units[0].constants[0].data).ptr->utf8 == "top");
        REQUIRE(std::get<StringRef>(program.units[1].constants[0].data).ptr->utf8 == "kept");
        for (std::size_t i = 2; i < program.units.size(); ++i) {
            const auto suffix = std::to_string(i - 2);
            const auto &constants = program.units[i].constants;
            REQUIRE(std::get<StringRef>(constants[0].data).ptr->utf8 == "first" + suffix);
            REQUIRE(std::get<StringRef>(constants[1].data).ptr->utf8 == "second" + suffix);
            REQUIRE(std::get<StringRef>(constants[2].data).ptr->utf8 == "last" + suffix);
        }
        REQUIRE(TestHooks::heap_counts(heap).live == 74);
        program.detach_roots();
        program.detach_roots();
        heap.collect();
        REQUIRE(TestHooks::heap_counts(heap).live == 0);

        for (const std::string_view source_text :
             {"\"unpublished\";", "fn f(){return \"unpublished\";}", "1;"}) {
            const auto failed_source =
                sources.add("constant-failure.myb", std::string(source_text));
            auto failed_ast = Driver(sources, failed_source).parse();
            auto failed_checked = Checker(first).check(*failed_ast);
            {
                // 根登记本身不分配。登记期间设置的故障须延后至实际常量追加。
                TestHooks::fail_next(FaultPoint::ProgramConstants);
                CompiledProgram failed_program(roots);
                bool failed = false;
                try {
                    BytecodeCompiler(heap, roots, first).compile(failed_checked, failed_program);
                } catch (const std::bad_alloc &) {
                    failed = true;
                }
                REQUIRE(failed);
                failed_ast.reset();
                heap.collect();
                REQUIRE(TestHooks::heap_counts(heap).live == 0);
            }
            heap.collect();
            REQUIRE(TestHooks::heap_counts(heap).live == 0);
        }
        // 一次失败的编译产物销毁后，同一根表仍可承接新的程序并回收。
        {
            CompiledProgram recovery(roots);
            const auto recovered_source = sources.add("recovered.myb", "\"recovered\";");
            auto recovered_ast = Driver(sources, recovered_source).parse();
            auto recovered_checked = Checker(first).check(*recovered_ast);
            BytecodeCompiler(heap, roots, first).compile(recovered_checked, recovery);
            recovered_ast.reset();
            heap.collect();
            REQUIRE(std::get<StringRef>(recovery.units[0].constants[0].data).ptr->utf8 ==
                    "recovered");
            REQUIRE(TestHooks::heap_counts(heap).live == 1);
        }
        heap.collect();
        REQUIRE(TestHooks::heap_counts(heap).live == 0);
    } catch (...) {
        TestHooks::clear_fault();
        TestHooks::force_gc(false);
        throw;
    }
    TestHooks::force_gc(false);
}
