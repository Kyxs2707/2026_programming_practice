// 递归下降解析器端到端测试：直接组合 SourceManager、AstFactory、Lexer 与 RdParser。
#include "ast/factory.hpp"
#include "ast/nodes.hpp"
#include "frontend/lexer.hpp"
#include "frontend/rd_parser.hpp"
#include "source/source.hpp"
#include "test_support.hpp"
#include <cstdint>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
using namespace myb;
namespace {
/** @brief 一次完整解析得到的树及其实例编号。 */
struct ParseResult {
    std::unique_ptr<AstProgram> tree;
    SourceId source{};
};
/**
 * @brief 登记源码并执行一次完整文件解析。
 * @param[in,out] sources 源码管理器，新增记录后由调用者继续保活。
 * @param[in] factory 借用 AST 工厂，须覆盖解析器寿命。
 * @param[in] text 已校验的 UTF-8 源文本。
 * @return 新源码编号和解析出的树。
 */
ParseResult parse_source(SourceManager &sources, AstFactory &factory, std::string text) {
    ParseResult result;
    result.source = sources.add("rd_parser_case", std::move(text));
    const SourceFile &file = sources.get(result.source);
    Lexer lexer(file.bytes, result.source, sources.failure());
    RdParser parser(lexer, factory, sources.failure(), result.source);
    result.tree = parser.parse_program();
    return result;
}
/** @brief 对已登记的源码执行一次完整文件解析，供错误用例保留实例编号。 */
std::unique_ptr<AstProgram> parse_registered(SourceManager &sources, AstFactory &factory,
                                             SourceId source) {
    const SourceFile &file = sources.get(source);
    Lexer lexer(file.bytes, source, sources.failure());
    RdParser parser(lexer, factory, sources.failure(), source);
    return parser.parse_program();
}
/** @brief 断言源码范围与期望完全一致；不一致时报告实际范围便于定位。 */
void require_span(SourceSpan span, SourceId source, std::uint64_t begin, std::uint64_t end) {
    if (span.source == source && span.begin == begin && span.end == end)
        return;
    std::ostringstream message;
    message << "unexpected span " << span.source << ':' << span.begin << '-' << span.end
            << ", expected " << source << ':' << begin << '-' << end;
    throw std::runtime_error(message.str());
}
/** @brief 把节点转换为期望的具体类型，类型不符时使用例失败。 */
template <class T> const T &as(const Node &node) {
    const auto *casted = dynamic_cast<const T *>(&node);
    REQUIRE(casted != nullptr);
    return *casted;
}
/** @brief 取出只有一个顶层项目的程序的该项。 */
const TopItem &single_item(const AstProgram &tree) {
    REQUIRE(tree.items().size() == 1);
    return tree.items()[0];
}
/** @brief 一个语法错误用例及其期望的源码范围。 */
struct SyntaxErrorCase {
    std::string_view text; ///< 用例源码。
    std::uint64_t begin;   ///< 期望错误范围起点。
    std::uint64_t end;     ///< 期望错误范围终点。
};
/** @brief 执行语法错误用例并校验类别、原因与范围。 */
void check_syntax_error(SourceManager &sources, AstFactory &factory, const SyntaxErrorCase &item) {
    const SourceId source = sources.add("rd_parser_error", std::string(item.text));
    try {
        parse_registered(sources, factory, source);
        throw std::runtime_error("expected syntax error for: " + std::string(item.text));
    } catch (const FrontendFailure &failure) {
        if (failure.header().domain != FailureDomain::Frontend ||
            failure.header().reason != ReasonCode::Syntax)
            throw std::runtime_error("unexpected failure class for: " + std::string(item.text));
        if (!failure.header().span.has_value())
            throw std::runtime_error("missing error span for: " + std::string(item.text));
        try {
            require_span(*failure.header().span, source, item.begin, item.end);
        } catch (const std::exception &) {
            std::ostringstream message;
            message << "unexpected error span " << failure.header().span->begin << '-'
                    << failure.header().span->end << " for: " << item.text;
            throw std::runtime_error(message.str());
        }
    }
}
} // namespace

MYB_TEST(rd_parser_all_node_shapes) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    const std::string text = R"(fn add(a, b) {
let total = a + b * 2;
total = total - 1;
if (total < 10) { return total; } else if (total >= 20) { return -total; } else { return 0; }
}
struct Point { x: Int64; y: Float64?; }
let values = [1, 2.5, "text", true, false, null, add(1, 2)];
let empty = [];
let nothing;
let field = Point{x: 1}.x;
let upper = values[:1];
let lower = values[1:];
let all = values[:];
let between = values[1:2];
while (false) { break; }
for (let item in values) { continue; }
Point{x: 1, y: null};
fn none() { return; }
struct Empty {}
let grouped = (1 + 2) * -3;
let call = add(1 + 2, -3);
let nested = [[1], [2, [3]]];
let chained = [1][0];
let indexed = values[0];)";
    ParseResult parsed = parse_source(sources, factory, text);
    REQUIRE(parsed.tree->items().size() == 20);
    require_span(parsed.tree->span(), parsed.source, 0, text.size());

    const auto &function = as<FunctionDecl>(parsed.tree->items()[0]);
    REQUIRE(function.name() == "add");
    REQUIRE(function.parameters().size() == 2);
    REQUIRE(function.parameters()[0].name == "a");
    REQUIRE(function.parameters()[1].name == "b");
    REQUIRE(function.body().statements().size() == 3);
    const auto &total = as<LetStmt>(function.body().statements()[0]);
    REQUIRE(total.name() == "total");
    const auto &initializer = as<BinaryExpr>(*total.initializer());
    REQUIRE(std::get<BinaryOp>(initializer.op()) == BinaryOp::Add);
    REQUIRE(std::get<BinaryOp>(as<BinaryExpr>(initializer.right()).op()) == BinaryOp::Multiply);
    const auto &assignment = as<AssignStmt>(function.body().statements()[1]);
    REQUIRE(std::get<BinaryOp>(as<BinaryExpr>(assignment.value()).op()) == BinaryOp::Subtract);
    REQUIRE(as<NameExpr>(assignment.target()).name() == "total");
    const auto &conditional = as<IfStmt>(function.body().statements()[2]);
    REQUIRE(std::get<CompareOp>(as<BinaryExpr>(conditional.condition()).op()) == CompareOp::Less);
    REQUIRE(as<ReturnStmt>(conditional.then_body().statements()[0]).value() != nullptr);
    const auto *else_if = dynamic_cast<const IfStmt *>(conditional.else_body());
    REQUIRE(else_if != nullptr);
    REQUIRE(std::get<CompareOp>(as<BinaryExpr>(else_if->condition()).op()) ==
            CompareOp::GreaterEqual);
    const auto &negated = as<ReturnStmt>(else_if->then_body().statements()[0]);
    REQUIRE(as<UnaryExpr>(*negated.value()).op() == UnaryOp::Minus);
    REQUIRE(as<ReturnStmt>(as<BlockStmt>(*else_if->else_body()).statements()[0]).value() !=
            nullptr);

    const auto &structure = as<StructDecl>(parsed.tree->items()[1]);
    REQUIRE(structure.name() == "Point");
    REQUIRE(structure.fields().size() == 2);
    REQUIRE(structure.fields()[0].name == "x");
    REQUIRE(structure.fields()[0].type.name == "Int64");
    REQUIRE(!structure.fields()[0].type.nullable);
    REQUIRE(structure.fields()[1].name == "y");
    REQUIRE(structure.fields()[1].type.name == "Float64");
    REQUIRE(structure.fields()[1].type.nullable);

    const auto &values = as<LetStmt>(parsed.tree->items()[2]);
    const auto &array = as<ArrayExpr>(*values.initializer());
    REQUIRE(array.elements().size() == 7);
    REQUIRE(as<IntExpr>(array.elements()[0]).digits() == "1");
    REQUIRE(as<FloatExpr>(array.elements()[1]).text() == "2.5");
    REQUIRE(as<StringExpr>(array.elements()[2]).value() == "text");
    REQUIRE(as<BoolExpr>(array.elements()[3]).value());
    REQUIRE(!as<BoolExpr>(array.elements()[4]).value());
    REQUIRE(dynamic_cast<const NullExpr *>(&array.elements()[5]) != nullptr);
    const auto &invocation = as<CallExpr>(array.elements()[6]);
    REQUIRE(invocation.name() == "add");
    REQUIRE(invocation.args().size() == 2);

    const auto &empty_array = as<LetStmt>(parsed.tree->items()[3]);
    REQUIRE(as<ArrayExpr>(*empty_array.initializer()).elements().empty());
    const auto &uninitialized = as<LetStmt>(parsed.tree->items()[4]);
    REQUIRE(uninitialized.name() == "nothing");
    REQUIRE(uninitialized.initializer() == nullptr);

    const auto &field = as<LetStmt>(parsed.tree->items()[5]);
    const auto &field_access = as<FieldExpr>(*field.initializer());
    REQUIRE(field_access.name() == "x");
    const auto &creation = as<ConstructExpr>(field_access.receiver());
    REQUIRE(creation.name() == "Point");
    REQUIRE(creation.fields().size() == 1);
    REQUIRE(creation.fields()[0].name() == "x");
    REQUIRE(as<IntExpr>(creation.fields()[0].value()).digits() == "1");

    const auto &upper = as<SliceExpr>(*as<LetStmt>(parsed.tree->items()[6]).initializer());
    REQUIRE(upper.start() == nullptr);
    REQUIRE(upper.end() != nullptr);
    const auto &lower = as<SliceExpr>(*as<LetStmt>(parsed.tree->items()[7]).initializer());
    REQUIRE(lower.start() != nullptr);
    REQUIRE(lower.end() == nullptr);
    const auto &whole = as<SliceExpr>(*as<LetStmt>(parsed.tree->items()[8]).initializer());
    REQUIRE(whole.start() == nullptr);
    REQUIRE(whole.end() == nullptr);
    const auto &bounded = as<SliceExpr>(*as<LetStmt>(parsed.tree->items()[9]).initializer());
    REQUIRE(bounded.start() != nullptr);
    REQUIRE(bounded.end() != nullptr);

    const auto &loop = as<WhileStmt>(parsed.tree->items()[10]);
    REQUIRE(!as<BoolExpr>(loop.condition()).value());
    REQUIRE(dynamic_cast<const BreakStmt *>(&loop.body().statements()[0]) != nullptr);
    const auto &iteration = as<ForStmt>(parsed.tree->items()[11]);
    REQUIRE(iteration.name() == "item");
    REQUIRE(as<NameExpr>(iteration.source()).name() == "values");
    REQUIRE(dynamic_cast<const ContinueStmt *>(&iteration.body().statements()[0]) != nullptr);

    const auto &construction_statement = as<ExprStmt>(parsed.tree->items()[12]);
    const auto &pair = as<ConstructExpr>(construction_statement.expr());
    REQUIRE(pair.fields().size() == 2);
    REQUIRE(pair.fields()[0].name() == "x");
    REQUIRE(pair.fields()[1].name() == "y");
    REQUIRE(dynamic_cast<const NullExpr *>(&pair.fields()[1].value()) != nullptr);

    const auto &no_return = as<FunctionDecl>(parsed.tree->items()[13]);
    REQUIRE(no_return.body().statements().size() == 1);
    REQUIRE(as<ReturnStmt>(no_return.body().statements()[0]).value() == nullptr);
    const auto &empty_struct = as<StructDecl>(parsed.tree->items()[14]);
    REQUIRE(empty_struct.fields().empty());

    const auto &grouped = as<LetStmt>(parsed.tree->items()[15]);
    const auto &product = as<BinaryExpr>(*grouped.initializer());
    REQUIRE(std::get<BinaryOp>(product.op()) == BinaryOp::Multiply);
    const auto &group = as<GroupExpr>(product.left());
    REQUIRE(std::get<BinaryOp>(as<BinaryExpr>(group.expr()).op()) == BinaryOp::Add);
    REQUIRE(as<UnaryExpr>(product.right()).op() == UnaryOp::Minus);

    const auto &call = as<LetStmt>(parsed.tree->items()[16]);
    const auto &call_expression = as<CallExpr>(*call.initializer());
    REQUIRE(call_expression.name() == "add");
    REQUIRE(call_expression.args().size() == 2);
    REQUIRE(std::get<BinaryOp>(as<BinaryExpr>(call_expression.args()[0]).op()) ==
            BinaryOp::Add);
    REQUIRE(as<UnaryExpr>(call_expression.args()[1]).op() == UnaryOp::Minus);

    const auto &nested = as<LetStmt>(parsed.tree->items()[17]);
    const auto &nested_array = as<ArrayExpr>(*nested.initializer());
    REQUIRE(nested_array.elements().size() == 2);
    REQUIRE(as<ArrayExpr>(nested_array.elements()[0]).elements().size() == 1);
    REQUIRE(as<ArrayExpr>(nested_array.elements()[1]).elements().size() == 2);

    const auto &chained = as<LetStmt>(parsed.tree->items()[18]);
    const auto &chained_index = as<IndexExpr>(*chained.initializer());
    REQUIRE(dynamic_cast<const ArrayExpr *>(&chained_index.receiver()) != nullptr);
    const auto &indexed = as<LetStmt>(parsed.tree->items()[19]);
    const auto &index_expression = as<IndexExpr>(*indexed.initializer());
    REQUIRE(as<NameExpr>(index_expression.receiver()).name() == "values");
    REQUIRE(as<IntExpr>(index_expression.index()).digits() == "0");
}

MYB_TEST(rd_parser_empty_forms) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult empty = parse_source(sources, factory, "");
    REQUIRE(empty.tree->items().empty());
    REQUIRE(empty.tree->height() == 1);
    require_span(empty.tree->span(), empty.source, 0, 0);

    ParseResult function = parse_source(sources, factory, "fn f(){}");
    const auto &declaration = as<FunctionDecl>(single_item(*function.tree));
    REQUIRE(declaration.parameters().empty());
    REQUIRE(declaration.body().statements().empty());
    require_span(declaration.body().span(), function.source, 6, 8);

    ParseResult structure = parse_source(sources, factory, "struct S{}");
    REQUIRE(as<StructDecl>(single_item(*structure.tree)).fields().empty());

    ParseResult call = parse_source(sources, factory, "f();");
    REQUIRE(as<CallExpr>(as<ExprStmt>(single_item(*call.tree)).expr()).args().empty());

    ParseResult array = parse_source(sources, factory, "[];");
    REQUIRE(as<ArrayExpr>(as<ExprStmt>(single_item(*array.tree)).expr()).elements().empty());

    ParseResult nothing = parse_source(sources, factory, "let x;");
    REQUIRE(as<LetStmt>(single_item(*nothing.tree)).initializer() == nullptr);

    ParseResult returning = parse_source(sources, factory, "fn f(){return;}");
    const auto &body = as<FunctionDecl>(single_item(*returning.tree)).body();
    REQUIRE(as<ReturnStmt>(body.statements()[0]).value() == nullptr);

    ParseResult conditional = parse_source(sources, factory, "if(1){}");
    REQUIRE(as<IfStmt>(single_item(*conditional.tree)).else_body() == nullptr);

    ParseResult with_else = parse_source(sources, factory, "if(1){}else{}");
    const auto &else_branch = as<IfStmt>(single_item(*with_else.tree));
    REQUIRE(else_branch.else_body() != nullptr);
    REQUIRE(as<BlockStmt>(*else_branch.else_body()).statements().empty());

    ParseResult construction = parse_source(sources, factory, "P{};");
    REQUIRE(as<ConstructExpr>(as<ExprStmt>(single_item(*construction.tree)).expr())
                .fields()
                .empty());

    ParseResult block = parse_source(sources, factory, "{}");
    REQUIRE(as<BlockStmt>(single_item(*block.tree)).statements().empty());

    ParseResult loop = parse_source(sources, factory, "while(false){}");
    REQUIRE(as<WhileStmt>(single_item(*loop.tree)).body().statements().empty());

    ParseResult range = parse_source(sources, factory, "for(let x in []){}");
    REQUIRE(as<ForStmt>(single_item(*range.tree)).body().statements().empty());

    // 前导 trivia 不移动程序节点起点，末项终点决定范围终点。
    ParseResult leading = parse_source(sources, factory, "  # c\r\n\t x;");
    require_span(leading.tree->span(), leading.source, 0, 11);
    require_span(as<ExprStmt>(single_item(*leading.tree)).span(), leading.source, 9, 11);
    ParseResult leading_bom = parse_source(sources, factory, "\xEF\xBB\xBFx;");
    require_span(leading_bom.tree->span(), leading_bom.source, 0, 5);
    require_span(as<ExprStmt>(single_item(*leading_bom.tree)).span(), leading_bom.source, 3, 5);
}

MYB_TEST(rd_parser_statement_spans) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);

    ParseResult let_with_value = parse_source(sources, factory, "let a=1;");
    const auto &let = as<LetStmt>(single_item(*let_with_value.tree));
    require_span(let.span(), let_with_value.source, 0, 8);
    require_span(let.name_span(), let_with_value.source, 4, 5);
    require_span(as<IntExpr>(*let.initializer()).span(), let_with_value.source, 6, 7);

    ParseResult let_empty = parse_source(sources, factory, "let b;");
    const auto &bare = as<LetStmt>(single_item(*let_empty.tree));
    require_span(bare.span(), let_empty.source, 0, 6);
    require_span(bare.name_span(), let_empty.source, 4, 5);

    ParseResult assignment = parse_source(sources, factory, "a=1;");
    const auto &assign = as<AssignStmt>(single_item(*assignment.tree));
    require_span(assign.span(), assignment.source, 0, 4);
    require_span(assign.operator_span(), assignment.source, 1, 2);
    require_span(as<NameExpr>(assign.target()).name_span(), assignment.source, 0, 1);
    require_span(as<IntExpr>(assign.value()).span(), assignment.source, 2, 3);

    ParseResult breaking = parse_source(sources, factory, "break;");
    require_span(as<BreakStmt>(single_item(*breaking.tree)).span(), breaking.source, 0, 6);
    ParseResult continuing = parse_source(sources, factory, "continue;");
    require_span(as<ContinueStmt>(single_item(*continuing.tree)).span(), continuing.source, 0, 9);
    ParseResult returning = parse_source(sources, factory, "return;");
    require_span(as<ReturnStmt>(single_item(*returning.tree)).span(), returning.source, 0, 7);
    ParseResult returning_value = parse_source(sources, factory, "return 1;");
    const auto &return_statement = as<ReturnStmt>(single_item(*returning_value.tree));
    require_span(return_statement.span(), returning_value.source, 0, 9);
    require_span(as<IntExpr>(*return_statement.value()).span(), returning_value.source, 7, 8);

    ParseResult block = parse_source(sources, factory, "{}");
    require_span(as<BlockStmt>(single_item(*block.tree)).span(), block.source, 0, 2);

    ParseResult function = parse_source(sources, factory, "fn f(){return 1;}");
    const auto &declaration = as<FunctionDecl>(single_item(*function.tree));
    require_span(declaration.span(), function.source, 0, 17);
    require_span(declaration.name_span(), function.source, 3, 4);
    require_span(declaration.body().span(), function.source, 6, 17);
    const auto &inner_return = as<ReturnStmt>(declaration.body().statements()[0]);
    require_span(inner_return.span(), function.source, 7, 16);
    require_span(as<IntExpr>(*inner_return.value()).span(), function.source, 14, 15);

    ParseResult structure = parse_source(sources, factory, "struct S{a:Int64?;}");
    const auto &struct_declaration = as<StructDecl>(single_item(*structure.tree));
    require_span(struct_declaration.span(), structure.source, 0, 19);
    require_span(struct_declaration.name_span(), structure.source, 7, 8);
    REQUIRE(struct_declaration.fields().size() == 1);
    require_span(struct_declaration.fields()[0].name_span, structure.source, 9, 10);
    require_span(struct_declaration.fields()[0].type.span, structure.source, 11, 17);
    REQUIRE(struct_declaration.fields()[0].type.nullable);

    ParseResult plain_type = parse_source(sources, factory, "struct T{b:B;}");
    const auto &plain_struct = as<StructDecl>(single_item(*plain_type.tree));
    require_span(plain_struct.span(), plain_type.source, 0, 14);
    require_span(plain_struct.fields()[0].type.span, plain_type.source, 11, 12);
    REQUIRE(!plain_struct.fields()[0].type.nullable);

    ParseResult conditional = parse_source(sources, factory, "if(1){}");
    const auto &if_statement = as<IfStmt>(single_item(*conditional.tree));
    require_span(if_statement.span(), conditional.source, 0, 7);
    require_span(if_statement.then_body().span(), conditional.source, 5, 7);

    ParseResult with_else = parse_source(sources, factory, "if(1){}else{}");
    const auto &if_else = as<IfStmt>(single_item(*with_else.tree));
    require_span(if_else.span(), with_else.source, 0, 13);
    require_span(as<BlockStmt>(*if_else.else_body()).span(), with_else.source, 11, 13);

    ParseResult loop = parse_source(sources, factory, "while(0){}");
    const auto &while_statement = as<WhileStmt>(single_item(*loop.tree));
    require_span(while_statement.span(), loop.source, 0, 10);
    require_span(while_statement.body().span(), loop.source, 8, 10);

    ParseResult iteration = parse_source(sources, factory, "for(let i in x){}");
    const auto &for_statement = as<ForStmt>(single_item(*iteration.tree));
    require_span(for_statement.span(), iteration.source, 0, 17);
    require_span(for_statement.name_span(), iteration.source, 8, 9);
    require_span(as<NameExpr>(for_statement.source()).span(), iteration.source, 13, 14);
    require_span(for_statement.body().span(), iteration.source, 15, 17);
}

MYB_TEST(rd_parser_expression_spans) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);

    ParseResult access = parse_source(sources, factory, "a.b[0];");
    const auto &access_statement = as<ExprStmt>(single_item(*access.tree));
    require_span(access_statement.span(), access.source, 0, 7);
    const auto &index = as<IndexExpr>(access_statement.expr());
    require_span(index.span(), access.source, 0, 6);
    require_span(index.access_span(), access.source, 3, 4);
    require_span(as<IntExpr>(index.index()).span(), access.source, 4, 5);
    const auto &field = as<FieldExpr>(index.receiver());
    require_span(field.span(), access.source, 0, 3);
    require_span(field.access_span(), access.source, 1, 2);
    require_span(field.name_span(), access.source, 2, 3);
    REQUIRE(field.name() == "b");
    require_span(as<NameExpr>(field.receiver()).span(), access.source, 0, 1);

    ParseResult omitted = parse_source(sources, factory, "x[:];");
    const auto &both_omitted = as<SliceExpr>(as<ExprStmt>(single_item(*omitted.tree)).expr());
    require_span(both_omitted.span(), omitted.source, 0, 4);
    require_span(both_omitted.access_span(), omitted.source, 1, 2);
    REQUIRE(both_omitted.start() == nullptr);
    REQUIRE(both_omitted.end() == nullptr);

    ParseResult start_only = parse_source(sources, factory, "x[1:];");
    const auto &started = as<SliceExpr>(as<ExprStmt>(single_item(*start_only.tree)).expr());
    require_span(started.span(), start_only.source, 0, 5);
    require_span(as<IntExpr>(*started.start()).span(), start_only.source, 2, 3);
    REQUIRE(started.end() == nullptr);

    ParseResult end_only = parse_source(sources, factory, "x[:2];");
    const auto &ended = as<SliceExpr>(as<ExprStmt>(single_item(*end_only.tree)).expr());
    require_span(ended.span(), end_only.source, 0, 5);
    REQUIRE(ended.start() == nullptr);
    require_span(as<IntExpr>(*ended.end()).span(), end_only.source, 3, 4);

    ParseResult bounded = parse_source(sources, factory, "x[1:2];");
    const auto &both = as<SliceExpr>(as<ExprStmt>(single_item(*bounded.tree)).expr());
    require_span(both.span(), bounded.source, 0, 6);
    require_span(as<IntExpr>(*both.start()).span(), bounded.source, 2, 3);
    require_span(as<IntExpr>(*both.end()).span(), bounded.source, 4, 5);

    ParseResult grouped = parse_source(sources, factory, "(1);");
    const auto &group_statement = as<ExprStmt>(single_item(*grouped.tree));
    require_span(group_statement.span(), grouped.source, 0, 4);
    const auto &group = as<GroupExpr>(group_statement.expr());
    require_span(group.span(), grouped.source, 0, 3);
    require_span(as<IntExpr>(group.expr()).span(), grouped.source, 1, 2);

    ParseResult unary = parse_source(sources, factory, "-x;");
    const auto &negation = as<UnaryExpr>(as<ExprStmt>(single_item(*unary.tree)).expr());
    require_span(negation.span(), unary.source, 0, 2);
    require_span(negation.operator_span(), unary.source, 0, 1);
    require_span(as<NameExpr>(negation.operand()).span(), unary.source, 1, 2);

    ParseResult binary = parse_source(sources, factory, "1+2*3;");
    const auto &sum = as<BinaryExpr>(as<ExprStmt>(single_item(*binary.tree)).expr());
    require_span(sum.span(), binary.source, 0, 5);
    require_span(sum.operator_span(), binary.source, 1, 2);
    const auto &product = as<BinaryExpr>(sum.right());
    require_span(product.span(), binary.source, 2, 5);
    require_span(product.operator_span(), binary.source, 3, 4);

    ParseResult call = parse_source(sources, factory, "f(1,2);");
    const auto &call_statement = as<ExprStmt>(single_item(*call.tree));
    require_span(call_statement.span(), call.source, 0, 7);
    const auto &invocation = as<CallExpr>(call_statement.expr());
    require_span(invocation.span(), call.source, 0, 6);
    require_span(invocation.name_span(), call.source, 0, 1);
    require_span(as<IntExpr>(invocation.args()[0]).span(), call.source, 2, 3);
    require_span(as<IntExpr>(invocation.args()[1]).span(), call.source, 4, 5);

    ParseResult construction = parse_source(sources, factory, "P{a:1};");
    const auto &creation = as<ConstructExpr>(as<ExprStmt>(single_item(*construction.tree)).expr());
    require_span(creation.span(), construction.source, 0, 6);
    require_span(creation.name_span(), construction.source, 0, 1);
    require_span(creation.fields()[0].name_span(), construction.source, 2, 3);
    require_span(as<IntExpr>(creation.fields()[0].value()).span(), construction.source, 4, 5);

    ParseResult array = parse_source(sources, factory, "[1,2];");
    const auto &array_statement = as<ExprStmt>(single_item(*array.tree));
    require_span(array_statement.span(), array.source, 0, 6);
    const auto &literal = as<ArrayExpr>(array_statement.expr());
    require_span(literal.span(), array.source, 0, 5);
    require_span(as<IntExpr>(literal.elements()[0]).span(), array.source, 1, 2);
    require_span(as<IntExpr>(literal.elements()[1]).span(), array.source, 3, 4);
}

MYB_TEST(rd_parser_precedence_and_associativity) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(sources, factory,
                                      "a || b && c;1 + 2 * 3 - 4 / 5 % 6 // 7;!-+x;-a.b[0];"
                                      "a[b][c].d;(1 < 2) == true;1 + 2 == 3;");
    REQUIRE(parsed.tree->items().size() == 7);
    auto expression = [&](std::size_t i) -> const Expr & {
        return as<ExprStmt>(parsed.tree->items()[i]).expr();
    };
    const auto &disjunction = as<LogicalExpr>(expression(0));
    REQUIRE(disjunction.op() == LogicalOp::Or);
    REQUIRE(as<NameExpr>(disjunction.left()).name() == "a");
    const auto &conjunction = as<LogicalExpr>(disjunction.right());
    REQUIRE(conjunction.op() == LogicalOp::And);

    const auto &subtract = as<BinaryExpr>(expression(1));
    REQUIRE(std::get<BinaryOp>(subtract.op()) == BinaryOp::Subtract);
    const auto &first_sum = as<BinaryExpr>(subtract.left());
    REQUIRE(std::get<BinaryOp>(first_sum.op()) == BinaryOp::Add);
    const auto &multiply = as<BinaryExpr>(first_sum.right());
    REQUIRE(std::get<BinaryOp>(multiply.op()) == BinaryOp::Multiply);
    const auto &last_divide = as<BinaryExpr>(subtract.right());
    REQUIRE(std::get<BinaryOp>(last_divide.op()) == BinaryOp::FloorDivide);
    const auto &modulo = as<BinaryExpr>(last_divide.left());
    REQUIRE(std::get<BinaryOp>(modulo.op()) == BinaryOp::Modulo);
    const auto &divide = as<BinaryExpr>(modulo.left());
    REQUIRE(std::get<BinaryOp>(divide.op()) == BinaryOp::Divide);

    const auto &negation = as<UnaryExpr>(expression(2));
    REQUIRE(negation.op() == UnaryOp::Not);
    const auto &minus = as<UnaryExpr>(negation.operand());
    REQUIRE(minus.op() == UnaryOp::Minus);
    REQUIRE(as<UnaryExpr>(minus.operand()).op() == UnaryOp::Plus);

    const auto &outer_minus = as<UnaryExpr>(expression(3));
    REQUIRE(outer_minus.op() == UnaryOp::Minus);
    const auto &index = as<IndexExpr>(outer_minus.operand());
    const auto &accessed_field = as<FieldExpr>(index.receiver());
    REQUIRE(accessed_field.name() == "b");

    const auto &field_after_index = as<FieldExpr>(expression(4));
    REQUIRE(field_after_index.name() == "d");
    const auto &outer_index = as<IndexExpr>(field_after_index.receiver());
    const auto &inner_index = as<IndexExpr>(outer_index.receiver());
    REQUIRE(dynamic_cast<const NameExpr *>(&inner_index.receiver()) != nullptr);

    const auto &equality = as<BinaryExpr>(expression(5));
    REQUIRE(std::get<CompareOp>(equality.op()) == CompareOp::Equal);
    const auto &group = as<GroupExpr>(equality.left());
    REQUIRE(std::get<CompareOp>(as<BinaryExpr>(group.expr()).op()) == CompareOp::Less);
    REQUIRE(as<BoolExpr>(equality.right()).value());

    const auto &compare_sum = as<BinaryExpr>(expression(6));
    REQUIRE(std::get<CompareOp>(compare_sum.op()) == CompareOp::Equal);
    REQUIRE(std::get<BinaryOp>(as<BinaryExpr>(compare_sum.left()).op()) == BinaryOp::Add);
}

MYB_TEST(rd_parser_comparison_operators) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(sources, factory, "1<2;2<=3;3>2;4>=2;1==2;1!=2;");
    REQUIRE(parsed.tree->items().size() == 6);
    const CompareOp expected[] = {CompareOp::Less,      CompareOp::LessEqual,
                                  CompareOp::Greater,   CompareOp::GreaterEqual,
                                  CompareOp::Equal,     CompareOp::NotEqual};
    for (std::size_t i = 0; i < parsed.tree->items().size(); ++i) {
        const auto &comparison = as<BinaryExpr>(as<ExprStmt>(parsed.tree->items()[i]).expr());
        REQUIRE(std::get<CompareOp>(comparison.op()) == expected[i]);
    }
}

MYB_TEST(rd_parser_declarations) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(
        sources, factory, "fn f(a, b, c) { }struct S { a: Int64; b: Float64?; }fn g(){}");
    REQUIRE(parsed.tree->items().size() == 3);
    const auto &function = as<FunctionDecl>(parsed.tree->items()[0]);
    REQUIRE(function.name() == "f");
    REQUIRE(function.parameters().size() == 3);
    REQUIRE(function.parameters()[0].name == "a");
    REQUIRE(function.parameters()[1].name == "b");
    REQUIRE(function.parameters()[2].name == "c");
    require_span(function.name_span(), parsed.source, 3, 4);
    require_span(function.parameters()[0].name_span, parsed.source, 5, 6);
    const auto &structure = as<StructDecl>(parsed.tree->items()[1]);
    REQUIRE(structure.name() == "S");
    REQUIRE(structure.fields().size() == 2);
    REQUIRE(structure.fields()[0].name == "a");
    REQUIRE(structure.fields()[0].type.name == "Int64");
    REQUIRE(!structure.fields()[0].type.nullable);
    REQUIRE(structure.fields()[1].name == "b");
    REQUIRE(structure.fields()[1].type.name == "Float64");
    REQUIRE(structure.fields()[1].type.nullable);
    const auto &empty_function = as<FunctionDecl>(parsed.tree->items()[2]);
    REQUIRE(empty_function.name() == "g");
    REQUIRE(empty_function.parameters().empty());
    REQUIRE(empty_function.body().statements().empty());
}

MYB_TEST(rd_parser_postfix_forms) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(sources, factory,
                                      "f(g(), h(1, 2));P{a: 1, b: [2, 3], c: Q{d: null}};"
                                      "[[1], [2, [3]]];f(1).g[0];P{}[0];a.b[0].c;");
    REQUIRE(parsed.tree->items().size() == 6);
    const auto &outer_call = as<CallExpr>(as<ExprStmt>(parsed.tree->items()[0]).expr());
    REQUIRE(outer_call.args().size() == 2);
    REQUIRE(as<CallExpr>(outer_call.args()[0]).args().empty());
    REQUIRE(as<CallExpr>(outer_call.args()[1]).args().size() == 2);

    const auto &outer_construction =
        as<ConstructExpr>(as<ExprStmt>(parsed.tree->items()[1]).expr());
    REQUIRE(outer_construction.fields().size() == 3);
    REQUIRE(outer_construction.fields()[0].name() == "a");
    REQUIRE(outer_construction.fields()[1].name() == "b");
    REQUIRE(outer_construction.fields()[2].name() == "c");
    REQUIRE(as<ArrayExpr>(outer_construction.fields()[1].value()).elements().size() == 2);
    const auto &inner_construction = as<ConstructExpr>(outer_construction.fields()[2].value());
    REQUIRE(inner_construction.name() == "Q");
    REQUIRE(dynamic_cast<const NullExpr *>(&inner_construction.fields()[0].value()) != nullptr);

    const auto &nested_array = as<ArrayExpr>(as<ExprStmt>(parsed.tree->items()[2]).expr());
    REQUIRE(nested_array.elements().size() == 2);
    const auto &second = as<ArrayExpr>(nested_array.elements()[1]);
    REQUIRE(second.elements().size() == 2);
    REQUIRE(as<ArrayExpr>(second.elements()[1]).elements().size() == 1);

    const auto &call_field = as<IndexExpr>(as<ExprStmt>(parsed.tree->items()[3]).expr());
    const auto &field = as<FieldExpr>(call_field.receiver());
    REQUIRE(field.name() == "g");
    const auto &called = as<CallExpr>(field.receiver());
    REQUIRE(called.name() == "f");
    REQUIRE(called.args().size() == 1);

    const auto &construct_index = as<IndexExpr>(as<ExprStmt>(parsed.tree->items()[4]).expr());
    REQUIRE(as<ConstructExpr>(construct_index.receiver()).name() == "P");

    const auto &chained_field = as<FieldExpr>(as<ExprStmt>(parsed.tree->items()[5]).expr());
    REQUIRE(chained_field.name() == "c");
    const auto &chained_index = as<IndexExpr>(chained_field.receiver());
    const auto &chained_receiver_field = as<FieldExpr>(chained_index.receiver());
    REQUIRE(chained_receiver_field.name() == "b");
    REQUIRE(as<NameExpr>(chained_receiver_field.receiver()).name() == "a");
}

MYB_TEST(rd_parser_do_while_forms) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(sources, factory, "do { break; } while (x);");
    const auto &loop = as<DoWhileStmt>(single_item(*parsed.tree));
    require_span(loop.span(), parsed.source, 0, 24);
    const auto &body = loop.body();
    require_span(body.span(), parsed.source, 3, 13);
    REQUIRE(body.statements().size() == 1);
    REQUIRE(dynamic_cast<const BreakStmt *>(&body.statements()[0]) != nullptr);
    const auto &condition = as<NameExpr>(loop.condition());
    require_span(condition.span(), parsed.source, 21, 22);
    REQUIRE(condition.name() == "x");

    ParseResult empty = parse_source(sources, factory, "do {} while (false);");
    const auto &empty_loop = as<DoWhileStmt>(single_item(*empty.tree));
    REQUIRE(empty_loop.body().statements().empty());
    REQUIRE(!as<BoolExpr>(empty_loop.condition()).value());

    ParseResult nested = parse_source(
        sources, factory, "fn f(){do{continue;}while(1<2);do{}while(false);}");
    const auto &function = as<FunctionDecl>(single_item(*nested.tree));
    REQUIRE(function.body().statements().size() == 2);
    const auto &continued = as<DoWhileStmt>(function.body().statements()[0]);
    require_span(continued.span(), nested.source, 7, 31);
    REQUIRE(dynamic_cast<const ContinueStmt *>(&continued.body().statements()[0]) != nullptr);
    const auto &comparison = as<BinaryExpr>(continued.condition());
    REQUIRE(std::get<CompareOp>(comparison.op()) == CompareOp::Less);
    const auto &second = as<DoWhileStmt>(function.body().statements()[1]);
    REQUIRE(second.body().statements().empty());
    REQUIRE(dynamic_cast<const BoolExpr *>(&second.condition()) != nullptr);
}

MYB_TEST(rd_parser_compound_assignment_forms) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult parsed = parse_source(
        sources, factory,
        "a += 1; b -= 2; c *= 3; d /= 4; e //= 5; f %= 6; g = 7; a.b += 1; a[0] %= 2;");
    REQUIRE(parsed.tree->items().size() == 9);
    const BinaryOp expected[] = {BinaryOp::Add,   BinaryOp::Subtract, BinaryOp::Multiply,
                                 BinaryOp::Divide, BinaryOp::FloorDivide, BinaryOp::Modulo};
    for (std::size_t i = 0; i < 6; ++i) {
        const auto &assignment = as<AssignStmt>(parsed.tree->items()[i]);
        REQUIRE(assignment.compound().has_value());
        REQUIRE(*assignment.compound() == expected[i]);
        REQUIRE(dynamic_cast<const NameExpr *>(&assignment.target()) != nullptr);
        REQUIRE(as<IntExpr>(assignment.value()).digits() == std::to_string(i + 1));
    }
    const auto &plain = as<AssignStmt>(parsed.tree->items()[6]);
    REQUIRE(!plain.compound().has_value());
    const auto &field_assignment = as<AssignStmt>(parsed.tree->items()[7]);
    REQUIRE(*field_assignment.compound() == BinaryOp::Add);
    const auto &field = as<FieldExpr>(field_assignment.target());
    REQUIRE(field.name() == "b");
    REQUIRE(as<NameExpr>(field.receiver()).name() == "a");
    const auto &index_assignment = as<AssignStmt>(parsed.tree->items()[8]);
    REQUIRE(*index_assignment.compound() == BinaryOp::Modulo);
    const auto &index = as<IndexExpr>(index_assignment.target());
    REQUIRE(as<NameExpr>(index.receiver()).name() == "a");
    REQUIRE(as<IntExpr>(index.index()).digits() == "0");

    // 运算符位置和节点范围按复合赋值符所在语句记录。
    ParseResult span_checked = parse_source(sources, factory, "total += 2;");
    const auto &spanned = as<AssignStmt>(single_item(*span_checked.tree));
    require_span(spanned.span(), span_checked.source, 0, 11);
    require_span(spanned.operator_span(), span_checked.source, 6, 8);
    require_span(spanned.target().span(), span_checked.source, 0, 5);
    require_span(spanned.value().span(), span_checked.source, 9, 10);
}

MYB_TEST(rd_parser_increment_forms) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult postfix = parse_source(sources, factory, "i++;");
    const auto &increment = as<IncrementExpr>(as<ExprStmt>(single_item(*postfix.tree)).expr());
    REQUIRE(!increment.decrement());
    REQUIRE(!increment.prefix());
    require_span(increment.span(), postfix.source, 0, 3);
    require_span(increment.operator_span(), postfix.source, 1, 3);
    require_span(increment.target().span(), postfix.source, 0, 1);

    ParseResult prefix = parse_source(sources, factory, "++i;");
    const auto &before = as<IncrementExpr>(as<ExprStmt>(single_item(*prefix.tree)).expr());
    REQUIRE(!before.decrement());
    REQUIRE(before.prefix());
    require_span(before.span(), prefix.source, 0, 3);
    require_span(before.operator_span(), prefix.source, 0, 2);
    require_span(before.target().span(), prefix.source, 2, 3);

    ParseResult decrements = parse_source(sources, factory, "i--;--i;");
    const auto &after = as<IncrementExpr>(as<ExprStmt>(decrements.tree->items()[0]).expr());
    REQUIRE(after.decrement());
    REQUIRE(!after.prefix());
    const auto &before_decrement =
        as<IncrementExpr>(as<ExprStmt>(decrements.tree->items()[1]).expr());
    REQUIRE(before_decrement.decrement());
    REQUIRE(before_decrement.prefix());

    // 自增自减是表达式：可用于赋值右侧、实参、下标与条件。
    ParseResult uses = parse_source(
        sources, factory, "x = i++; f(i++); a[i++]; while (i++ < 3) { break; }");
    REQUIRE(uses.tree->items().size() == 4);
    const auto &assignment = as<AssignStmt>(uses.tree->items()[0]);
    REQUIRE(!as<IncrementExpr>(assignment.value()).prefix());
    const auto &call = as<CallExpr>(as<ExprStmt>(uses.tree->items()[1]).expr());
    REQUIRE(call.args().size() == 1);
    REQUIRE(dynamic_cast<const IncrementExpr *>(&call.args()[0]) != nullptr);
    const auto &index = as<IndexExpr>(as<ExprStmt>(uses.tree->items()[2]).expr());
    REQUIRE(dynamic_cast<const IncrementExpr *>(&index.index()) != nullptr);
    const auto &loop = as<WhileStmt>(uses.tree->items()[3]);
    const auto &condition = as<BinaryExpr>(loop.condition());
    REQUIRE(std::get<CompareOp>(condition.op()) == CompareOp::Less);
    REQUIRE(dynamic_cast<const IncrementExpr *>(&condition.left()) != nullptr);

    // 再自增在语法上形成嵌套节点；目标可写性由检查器在加载阶段拒绝。
    ParseResult chained = parse_source(sources, factory, "i++++;");
    const auto &outer = as<IncrementExpr>(as<ExprStmt>(single_item(*chained.tree)).expr());
    const auto &inner = as<IncrementExpr>(outer.target());
    REQUIRE(inner.target().span().begin == 0);
    ParseResult prefixed = parse_source(sources, factory, "++i++;");
    const auto &outer_prefix = as<IncrementExpr>(as<ExprStmt>(single_item(*prefixed.tree)).expr());
    REQUIRE(outer_prefix.prefix());
    REQUIRE(dynamic_cast<const IncrementExpr *>(&outer_prefix.target()) != nullptr);

    // 前缀与后缀混合的优先级：后缀先于一元运算，前缀低于后缀。
    ParseResult precedence = parse_source(sources, factory, "-i++;++i + 1;");
    const auto &negation = as<UnaryExpr>(as<ExprStmt>(precedence.tree->items()[0]).expr());
    REQUIRE(negation.op() == UnaryOp::Minus);
    REQUIRE(dynamic_cast<const IncrementExpr *>(&negation.operand()) != nullptr);
    const auto &sum = as<BinaryExpr>(as<ExprStmt>(precedence.tree->items()[1]).expr());
    REQUIRE(dynamic_cast<const IncrementExpr *>(&sum.left()) != nullptr);
}

MYB_TEST(rd_parser_ast_height_limits) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    // 表达式链：print(1 + 1 + ...) 有 N 个加号时程序高度为 N + 4。
    // 取 N = kMaxAstHeight - 4 恰好填满高度，再加一个加号由工厂按容量拒绝。
    // 左结合链不增加解析递归深度，因此该用例只受 AST 高度限制。
    const std::uint32_t exact_ops = kMaxAstHeight - 4;
    std::string exactly = "print(1";
    for (std::uint32_t i = 0; i < exact_ops; ++i)
        exactly += " + 1";
    exactly += ");";
    ParseResult maximal = parse_source(sources, factory, exactly);
    REQUIRE(maximal.tree->height() == kMaxAstHeight);
    std::string over = "print(1";
    for (std::uint32_t i = 0; i < exact_ops + 1; ++i)
        over += " + 1";
    over += ");";
    const SourceId over_source = sources.add("rd_parser_height", over);
    try {
        parse_registered(sources, factory, over_source);
        REQUIRE(false);
    } catch (const HostFailure &failure) {
        REQUIRE(failure.header().domain == FailureDomain::Resource);
        REQUIRE(failure.header().reason == ReasonCode::Capacity);
    }
    // 嵌套块：kMaxAstHeight - 1 层恰好填满程序高度，再多一层由工厂拒绝。
    std::string exact_blocks =
        std::string(kMaxAstHeight - 1, '{') + std::string(kMaxAstHeight - 1, '}');
    ParseResult block_tree = parse_source(sources, factory, exact_blocks);
    REQUIRE(block_tree.tree->height() == kMaxAstHeight);
    std::string too_many_blocks = std::string(kMaxAstHeight, '{') + std::string(kMaxAstHeight, '}');
    const SourceId block_source = sources.add("rd_parser_height", too_many_blocks);
    try {
        parse_registered(sources, factory, block_source);
        REQUIRE(false);
    } catch (const HostFailure &failure) {
        REQUIRE(failure.header().domain == FailureDomain::Resource);
        REQUIRE(failure.header().reason == ReasonCode::Capacity);
    }
    // 混合形式恰好用满高度：512 层块内放表达式链，总高度仍为 kMaxAstHeight；
    // 解析递归深度低于解析器上限。
    const std::uint32_t blocks = 512;
    const std::uint32_t mixed_ops = kMaxAstHeight - blocks - 4;
    std::string mixed = std::string(blocks, '{') + "print(1";
    for (std::uint32_t i = 0; i < mixed_ops; ++i)
        mixed += " + 1";
    mixed += ");";
    mixed += std::string(blocks, '}');
    ParseResult mixed_tree = parse_source(sources, factory, mixed);
    REQUIRE(mixed_tree.tree->height() == kMaxAstHeight);
}

MYB_TEST(rd_parser_depth_limits) {
    // 超深分组括号：必须在宿主栈耗尽前报资源容量故障。
    {
        EmergencyFailure first;
        SourceManager sources(first);
        AstFactory factory(first);
        std::string text = std::string(30000, '(') + "1" + std::string(30000, ')') + ";";
        const SourceId source = sources.add("rd_parser_depth", text);
        try {
            parse_registered(sources, factory, source);
            REQUIRE(false);
        } catch (const HostFailure &failure) {
            REQUIRE(failure.header().domain == FailureDomain::Resource);
            REQUIRE(failure.header().reason == ReasonCode::Capacity);
            REQUIRE(std::string_view(failure.message()) == "parser nesting exceeds limit");
            REQUIRE(failure.header().span.has_value());
            REQUIRE(failure.header().span->source == source);
            REQUIRE(failure.header().span->begin > 0);
            REQUIRE(failure.header().span->begin < text.size());
        }
    }
    // 超深一元前缀链。
    {
        EmergencyFailure first;
        SourceManager sources(first);
        AstFactory factory(first);
        std::string text = std::string(30000, '!') + "1;";
        const SourceId source = sources.add("rd_parser_depth", text);
        try {
            parse_registered(sources, factory, source);
            REQUIRE(false);
        } catch (const HostFailure &failure) {
            REQUIRE(failure.header().domain == FailureDomain::Resource);
            REQUIRE(failure.header().reason == ReasonCode::Capacity);
            REQUIRE(std::string_view(failure.message()) == "parser nesting exceeds limit");
        }
    }
    // 超深嵌套块，且始终不出现右花括号。
    {
        EmergencyFailure first;
        SourceManager sources(first);
        AstFactory factory(first);
        std::string text(30000, '{');
        const SourceId source = sources.add("rd_parser_depth", text);
        try {
            parse_registered(sources, factory, source);
            REQUIRE(false);
        } catch (const HostFailure &failure) {
            REQUIRE(failure.header().domain == FailureDomain::Resource);
            REQUIRE(failure.header().reason == ReasonCode::Capacity);
            REQUIRE(std::string_view(failure.message()) == "parser nesting exceeds limit");
            REQUIRE(failure.header().span.has_value());
            REQUIRE(failure.header().span->end == failure.header().span->begin + 1);
        }
    }
    // 超深未闭合调用与分组混合形式。
    {
        EmergencyFailure first;
        SourceManager sources(first);
        AstFactory factory(first);
        std::string text;
        for (int i = 0; i < 15000; ++i)
            text += "f(";
        const SourceId source = sources.add("rd_parser_depth", text);
        try {
            parse_registered(sources, factory, source);
            REQUIRE(false);
        } catch (const HostFailure &failure) {
            REQUIRE(failure.header().domain == FailureDomain::Resource);
            REQUIRE(failure.header().reason == ReasonCode::Capacity);
            REQUIRE(std::string_view(failure.message()) == "parser nesting exceeds limit");
        }
    }
}

MYB_TEST(rd_parser_syntax_errors) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    const SyntaxErrorCase cases[] = {
        {";", 0, 1},
        {"let a=[1,];", 9, 10},
        {"f(1,);", 4, 5},
        {"P{a:1,};", 6, 7},
        {"fn f(a,){}", 7, 8},
        {"fn f(a b){}", 7, 8},
        {"struct P{a:Int64??;}", 17, 18},
        {"struct S{a:Int64}", 16, 17},
        {"struct S{a Int64;}", 11, 16},
        {"1<2<3;", 3, 4},
        {"1==2!=3;", 4, 6},
        {"a=b=c;", 3, 4},
        {"let a=b=c;", 7, 8},
        {"fn f(){fn g(){}}", 7, 9},
        {"{struct P{}}", 1, 7},
        {"if true {}", 3, 7},
        {"if(1){}else 1;", 12, 13},
        {"if(1){}else", 11, 11},
        {"if(1){};", 7, 8},
        {"for(x in []){}", 4, 5},
        {"for(let x []){}", 10, 11},
        {"for(let x in [])", 16, 16},
        {"for(let x in [] {}", 16, 17},
        {"while (true) 1;", 13, 14},
        {"do {}", 5, 5},
        {"do {} while;", 11, 12},
        {"do {} while ();", 13, 14},
        {"do {} while(false)", 18, 18},
        {"do {} while false;", 12, 17},
        {"do {} while (false) 1;", 20, 21},
        {"do 1; while(false);", 3, 4},
        {"a[::];", 3, 4},
        {"a[];", 2, 3},
        {"a[1 2];", 4, 5},
        {"a[1:2:3];", 5, 6},
        {"a[0", 3, 3},
        {"a[1:2;", 5, 6},
        {"(f)();", 3, 4},
        {"a.f();", 3, 4},
        {"else {}", 0, 4},
        {"fn f(){};", 8, 9},
        {"struct S{};", 10, 11},
        {"P{a 1};", 4, 5},
        {"P{a:1 b:2};", 6, 7},
        {"P{a:};", 4, 5},
        {"f(a b);", 4, 5},
        {"let x = ;", 8, 9},
        {"let x = 1 2;", 10, 11},
        {"let 1 = 2;", 4, 5},
        {"let = 1;", 4, 5},
        {"fn (){}", 3, 4},
        {"struct {}", 7, 8},
        {"a.;", 2, 3},
        {"fn f(){ break }", 14, 15},
        {"fn f(){ return 1 }", 17, 18},
        {"1 + ;", 4, 5},
        {"1 + (2;", 6, 7},
        {"fn f(){", 7, 7},
        {"if (1) {", 8, 8},
        {"a = ", 4, 4},
        {"1 +", 3, 3},
        {"{", 1, 1},
        // 逗号后的词法错误经由 match 读取下一 token，必须传播 FrontendFailure 而不是终止进程。
        {"f(1, @);", 5, 6},
        {"[1, 1e];", 4, 6},
        {"fn g(a, 1.);", 8, 10},
        {"S{a:1, 01.};", 7, 10},
    };
    for (const SyntaxErrorCase &item : cases)
        check_syntax_error(sources, factory, item);
    // 非法形式之外，顶层 return 仍然合法。
    ParseResult returning = parse_source(sources, factory, "return;");
    REQUIRE(dynamic_cast<const ReturnStmt *>(&single_item(*returning.tree)) != nullptr);
}

MYB_TEST(rd_parser_consecutive_parses) {
    EmergencyFailure first;
    SourceManager sources(first);
    AstFactory factory(first);
    ParseResult valid = parse_source(sources, factory, "fn f(a){return a;}");
    REQUIRE(valid.tree->items().size() == 1);
    REQUIRE(as<FunctionDecl>(valid.tree->items()[0]).name() == "f");
    const SourceId bad = sources.add("rd_parser_bad", "let x = ;");
    try {
        parse_registered(sources, factory, bad);
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        REQUIRE(failure.header().domain == FailureDomain::Frontend);
        REQUIRE(failure.header().reason == ReasonCode::Syntax);
    }
    ParseResult again = parse_source(sources, factory, "let x = 1;");
    REQUIRE(again.tree->items().size() == 1);
    REQUIRE(as<IntExpr>(*as<LetStmt>(single_item(*again.tree)).initializer()).digits() == "1");
    // 同一实例的源码可以重复解析，结果形状一致且互不影响。
    const SourceId repeated = sources.add("rd_parser_repeat", "let y = [1, 2];");
    auto first_parse = parse_registered(sources, factory, repeated);
    auto second_parse = parse_registered(sources, factory, repeated);
    REQUIRE(first_parse->items().size() == 1);
    REQUIRE(second_parse->items().size() == 1);
    REQUIRE(as<ArrayExpr>(*as<LetStmt>(single_item(*first_parse)).initializer()).elements().size() ==
            2);
    REQUIRE(as<ArrayExpr>(*as<LetStmt>(single_item(*second_parse)).initializer()).elements().size() ==
            2);
    // 失败记录保留首错，但不影响后续完整解析。
    REQUIRE(sources.failure().is_set());
}
