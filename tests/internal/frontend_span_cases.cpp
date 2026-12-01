// 前端程序级 AST 位置与错误范围测试：固定前端重写前的可观察行为。
// 所有偏移都是原始 UTF-8 源码中的半开字节范围 [begin, end)，来源编号取 SourceId。
#include "frontend/driver.hpp"
#include "source/source.hpp"
#include "test_support.hpp"
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
using namespace myb;

namespace {

/**
 * @brief 断言一个节点或独立位置的来源编号与起止字节。
 * @param[in] label 被测节点或字段的名称，用于定位失败位置。
 * @param[in] actual 节点或字段提供的实际范围。
 * @param[in] source 期望的源码记录编号。
 * @param[in] begin 期望的起始字节偏移。
 * @param[in] end 期望的结束字节偏移。
 * @throws std::runtime_error 实际范围与期望不一致时报告双方取值。
 */
void require_range(const char *label, SourceSpan actual, SourceId source, std::uint64_t begin,
                   std::uint64_t end) {
    if (actual.source == source && actual.begin == begin && actual.end == end) {
        return;
    }
    std::ostringstream message;
    message << label << ": actual source=" << actual.source << " [" << actual.begin << ", "
            << actual.end << "), expected source=" << source << " [" << begin << ", " << end << ')';
    throw std::runtime_error(message.str());
}

/** @brief 断言二元算术或比较节点保存的操作种类。 */
void require_binary_op(const BinaryExpr &expression, BinaryOp op) {
    REQUIRE(std::holds_alternative<BinaryOp>(expression.op()));
    REQUIRE(std::get<BinaryOp>(expression.op()) == op);
}

/** @brief 断言二元比较节点保存的操作种类。 */
void require_compare_op(const BinaryExpr &expression, CompareOp op) {
    REQUIRE(std::holds_alternative<CompareOp>(expression.op()));
    REQUIRE(std::get<CompareOp>(expression.op()) == op);
}

/** @brief 断言一元节点保存的操作种类。 */
void require_unary_op(const UnaryExpr &expression, UnaryOp op) {
    REQUIRE(expression.op() == op);
}

/** @brief 断言逻辑节点保存的操作种类。 */
void require_logical_op(const LogicalExpr &expression, LogicalOp op) {
    REQUIRE(expression.op() == op);
}

/**
 * @brief 解析一段完整源码并返回独占的 AST，同时取得源码编号。
 *
 * 借用的首错记录随本次解析结束销毁，返回的树不借用源码记录。
 * @param[in] label 源码路径标签。
 * @param[in] text 待解析的源码字节。
 * @param[out] id 本次登记得到的源码编号。
 * @return 解析成功的完整程序；无错误记录说明已正常到达 EOF。
 */
std::unique_ptr<AstProgram> parse_text(const char *label, std::string_view text, SourceId &id) {
    EmergencyFailure first;
    SourceManager sources(first);
    id = sources.add(label, std::string(text));
    Driver driver(sources, id);
    auto program = driver.parse();
    REQUIRE(!first.is_set());
    return program;
}

/** @brief 一条解析错误用例：源码、期望的起始字节和期望的结束字节。 */
struct SyntaxCase {
    std::string text;
    std::uint64_t begin{};
    std::uint64_t end{};
};

/**
 * @brief 断言源码在词法或语法阶段以 Frontend/Syntax 失败，且范围精确。
 * @param[in] test_case 待验证的错误形式与期望字节范围。
 */
void require_syntax_error(const SyntaxCase &test_case) {
    EmergencyFailure first;
    SourceManager sources(first);
    auto id = sources.add("syntax_error", test_case.text);
    Driver driver(sources, id);
    try {
        driver.parse();
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        const FailureHeader &header = failure.header();
        REQUIRE(header.domain == FailureDomain::Frontend);
        REQUIRE(header.reason == ReasonCode::Syntax);
        REQUIRE(header.span.has_value());
        require_range("error span", *header.span, id, test_case.begin, test_case.end);
    }
}

} // namespace

// 固定程序覆盖函数声明、结构声明、顶层语句、块与全部语句节点。
MYB_TEST(frontend_span_statements) {
    const std::string text =
        "fn add(a, b) {\n"
        "    let total = a;\n"
        "    total = total + b;\n"
        "    if (total > 0) {\n"
        "        return total;\n"
        "    } else if (total == 0) {\n"
        "        return 0;\n"
        "    } else {\n"
        "        return -total;\n"
        "    }\n"
        "}\n"
        "fn stop() {\n"
        "    return;\n"
        "}\n"
        "struct Pair { left: Int64; right: String?; }\n"
        "let empty;\n"
        "while (empty == null) {\n"
        "    break;\n"
        "}\n"
        "for (let item in [1, 2]) {\n"
        "    continue;\n"
        "}\n"
        "{ let inner; print(inner); }\n";
    SourceId id{};
    auto program = parse_text("statements", text, id);
    require_range("program", program->span(), id, 0, 381);
    REQUIRE(program->items().size() == 7);

    // 函数声明：名称位置与参数名称位置独立记录。
    const auto &add = dynamic_cast<const FunctionDecl &>(program->items()[0]);
    require_range("add declaration", add.span(), id, 0, 190);
    REQUIRE(add.name() == "add");
    require_range("add name", add.name_span(), id, 3, 6);
    REQUIRE(add.parameters().size() == 2);
    REQUIRE(add.parameters()[0].name == "a");
    require_range("parameter a name", add.parameters()[0].name_span, id, 7, 8);
    REQUIRE(add.parameters()[1].name == "b");
    require_range("parameter b name", add.parameters()[1].name_span, id, 10, 11);
    const auto &add_body = add.body();
    require_range("add body", add_body.span(), id, 13, 190);
    REQUIRE(add_body.statements().size() == 3);

    // let 带初始化式：节点范围覆盖关键字到分号。
    const auto &total_let = dynamic_cast<const LetStmt &>(add_body.statements()[0]);
    require_range("let total", total_let.span(), id, 19, 33);
    REQUIRE(total_let.name() == "total");
    require_range("total name", total_let.name_span(), id, 23, 28);
    REQUIRE(total_let.initializer() != nullptr);
    const auto &total_initializer = dynamic_cast<const NameExpr &>(*total_let.initializer());
    require_range("total initializer", total_initializer.span(), id, 31, 32);
    REQUIRE(total_initializer.name() == "a");
    require_range("total initializer name", total_initializer.name_span(), id, 31, 32);

    // 赋值语句：赋值符位置与两侧表达式各自记录范围。
    const auto &assignment = dynamic_cast<const AssignStmt &>(add_body.statements()[1]);
    require_range("assignment", assignment.span(), id, 38, 56);
    require_range("assignment operator", assignment.operator_span(), id, 44, 45);
    const auto &assignment_target = dynamic_cast<const NameExpr &>(assignment.target());
    require_range("assignment target", assignment_target.span(), id, 38, 43);
    REQUIRE(assignment_target.name() == "total");
    require_range("assignment target name", assignment_target.name_span(), id, 38, 43);
    const auto &sum = dynamic_cast<const BinaryExpr &>(assignment.value());
    require_range("assignment value", sum.span(), id, 46, 55);
    require_range("addition operator", sum.operator_span(), id, 52, 53);
    require_binary_op(sum, BinaryOp::Add);
    REQUIRE(dynamic_cast<const NameExpr &>(sum.left()).name() == "total");
    REQUIRE(dynamic_cast<const NameExpr &>(sum.right()).name() == "b");

    // if / else if / else：else 分支依次为内层 IfStmt 与 BlockStmt。
    const auto &outer_if = dynamic_cast<const IfStmt &>(add_body.statements()[2]);
    require_range("if", outer_if.span(), id, 61, 188);
    const auto &outer_condition = dynamic_cast<const BinaryExpr &>(outer_if.condition());
    require_range("if condition", outer_condition.span(), id, 65, 74);
    require_range("if comparison", outer_condition.operator_span(), id, 71, 72);
    require_compare_op(outer_condition, CompareOp::Greater);
    require_range("if condition left", outer_condition.left().span(), id, 65, 70);
    require_range("if condition right", outer_condition.right().span(), id, 73, 74);
    const auto &then_block = outer_if.then_body();
    require_range("then block", then_block.span(), id, 76, 105);
    REQUIRE(then_block.statements().size() == 1);
    const auto &then_return = dynamic_cast<const ReturnStmt &>(then_block.statements()[0]);
    require_range("then return", then_return.span(), id, 86, 99);
    require_range("then return value", then_return.value()->span(), id, 93, 98);
    REQUIRE(outer_if.else_body() != nullptr);
    const auto &else_if = dynamic_cast<const IfStmt &>(*outer_if.else_body());
    require_range("else if", else_if.span(), id, 111, 188);
    const auto &else_if_condition = dynamic_cast<const BinaryExpr &>(else_if.condition());
    require_range("else if condition", else_if_condition.span(), id, 115, 125);
    require_range("else if comparison", else_if_condition.operator_span(), id, 121, 123);
    require_compare_op(else_if_condition, CompareOp::Equal);
    const auto &else_if_block = else_if.then_body();
    require_range("else if then block", else_if_block.span(), id, 127, 152);
    const auto &zero_return = dynamic_cast<const ReturnStmt &>(else_if_block.statements()[0]);
    require_range("zero return", zero_return.span(), id, 137, 146);
    require_range("zero return value", zero_return.value()->span(), id, 144, 145);
    REQUIRE(else_if.else_body() != nullptr);
    const auto &else_block = dynamic_cast<const BlockStmt &>(*else_if.else_body());
    require_range("else block", else_block.span(), id, 158, 188);
    const auto &negative_return = dynamic_cast<const ReturnStmt &>(else_block.statements()[0]);
    require_range("negative return", negative_return.span(), id, 168, 182);
    const auto &negation = dynamic_cast<const UnaryExpr &>(*negative_return.value());
    require_range("negation", negation.span(), id, 175, 181);
    require_range("negation operator", negation.operator_span(), id, 175, 176);
    require_unary_op(negation, UnaryOp::Minus);
    require_range("negation operand", negation.operand().span(), id, 176, 181);

    // 不带返回表达式的 return。
    const auto &stop = dynamic_cast<const FunctionDecl &>(program->items()[1]);
    require_range("stop declaration", stop.span(), id, 191, 216);
    REQUIRE(stop.name() == "stop");
    require_range("stop name", stop.name_span(), id, 194, 198);
    REQUIRE(stop.parameters().empty());
    require_range("stop body", stop.body().span(), id, 201, 216);
    const auto &stop_return = dynamic_cast<const ReturnStmt &>(stop.body().statements()[0]);
    require_range("stop return", stop_return.span(), id, 207, 214);
    REQUIRE(stop_return.value() == nullptr);

    // 结构声明：结构名称与各字段名称、类型拼写分别记录范围。
    const auto &pair = dynamic_cast<const StructDecl &>(program->items()[2]);
    require_range("struct declaration", pair.span(), id, 217, 261);
    REQUIRE(pair.name() == "Pair");
    require_range("struct name", pair.name_span(), id, 224, 228);
    REQUIRE(pair.fields().size() == 2);
    REQUIRE(pair.fields()[0].name == "left");
    require_range("field left name", pair.fields()[0].name_span, id, 231, 235);
    REQUIRE(pair.fields()[0].type.name == "Int64");
    REQUIRE(!pair.fields()[0].type.nullable);
    require_range("field left type", pair.fields()[0].type.span, id, 237, 242);
    REQUIRE(pair.fields()[1].name == "right");
    require_range("field right name", pair.fields()[1].name_span, id, 244, 249);
    REQUIRE(pair.fields()[1].type.name == "String");
    REQUIRE(pair.fields()[1].type.nullable);
    require_range("field right type", pair.fields()[1].type.span, id, 251, 258);

    // 顶层 let 无初始化式。
    const auto &empty_let = dynamic_cast<const LetStmt &>(program->items()[3]);
    require_range("let empty", empty_let.span(), id, 262, 272);
    REQUIRE(empty_let.name() == "empty");
    require_range("empty name", empty_let.name_span(), id, 266, 271);
    REQUIRE(empty_let.initializer() == nullptr);

    // while、break、for、continue。
    const auto &while_statement = dynamic_cast<const WhileStmt &>(program->items()[4]);
    require_range("while", while_statement.span(), id, 273, 309);
    const auto &while_condition = dynamic_cast<const BinaryExpr &>(while_statement.condition());
    require_range("while condition", while_condition.span(), id, 280, 293);
    require_range("while comparison", while_condition.operator_span(), id, 286, 288);
    require_compare_op(while_condition, CompareOp::Equal);
    require_range("while condition left", while_condition.left().span(), id, 280, 285);
    require_range("while null", while_condition.right().span(), id, 289, 293);
    const auto &while_body = while_statement.body();
    require_range("while body", while_body.span(), id, 295, 309);
    REQUIRE(while_body.statements().size() == 1);
    require_range("break", while_body.statements()[0].span(), id, 301, 307);
    REQUIRE(dynamic_cast<const BreakStmt *>(&while_body.statements()[0]) != nullptr);

    const auto &for_statement = dynamic_cast<const ForStmt &>(program->items()[5]);
    require_range("for", for_statement.span(), id, 310, 352);
    REQUIRE(for_statement.name() == "item");
    require_range("for name", for_statement.name_span(), id, 319, 323);
    const auto &for_source = dynamic_cast<const ArrayExpr &>(for_statement.source());
    require_range("for source", for_source.span(), id, 327, 333);
    REQUIRE(for_source.elements().size() == 2);
    require_range("for source first", for_source.elements()[0].span(), id, 328, 329);
    require_range("for source second", for_source.elements()[1].span(), id, 331, 332);
    const auto &for_body = for_statement.body();
    require_range("for body", for_body.span(), id, 335, 352);
    REQUIRE(for_body.statements().size() == 1);
    require_range("continue", for_body.statements()[0].span(), id, 341, 350);
    REQUIRE(dynamic_cast<const ContinueStmt *>(&for_body.statements()[0]) != nullptr);

    // 顶层块语句，内部含 let 与表达式语句。
    const auto &top_block = dynamic_cast<const BlockStmt &>(program->items()[6]);
    require_range("top block", top_block.span(), id, 353, 381);
    REQUIRE(top_block.statements().size() == 2);
    const auto &inner_let = dynamic_cast<const LetStmt &>(top_block.statements()[0]);
    require_range("inner let", inner_let.span(), id, 355, 365);
    REQUIRE(inner_let.name() == "inner");
    require_range("inner name", inner_let.name_span(), id, 359, 364);
    REQUIRE(inner_let.initializer() == nullptr);
    const auto &call_statement = dynamic_cast<const ExprStmt &>(top_block.statements()[1]);
    require_range("call statement", call_statement.span(), id, 366, 379);
    const auto &print_call = dynamic_cast<const CallExpr &>(call_statement.expr());
    require_range("print call", print_call.span(), id, 366, 378);
    REQUIRE(print_call.name() == "print");
    require_range("print name", print_call.name_span(), id, 366, 371);
    REQUIRE(print_call.args().size() == 1);
    require_range("print argument", print_call.args()[0].span(), id, 372, 377);
}

// 固定程序覆盖全部表达式节点，包括分组、一元、二元、比较、逻辑、调用、构造、
// 数组、字段、下标与各种切片端点形式。
MYB_TEST(frontend_span_expressions) {
    const std::string text =
        "1;\n"
        "1.5;\n"
        "'text';\n"
        "true;\n"
        "false;\n"
        "null;\n"
        "name;\n"
        "(1 + 2) * 3;\n"
        "-value;\n"
        "!true;\n"
        "+1;\n"
        "1 - 2 * 3 / 4 // 5 % 6;\n"
        "1 < 2;\n"
        "1 <= 2;\n"
        "1 > 2;\n"
        "1 >= 2;\n"
        "1 == 2;\n"
        "1 != 2;\n"
        "true && false;\n"
        "true || false;\n"
        "print(1, 2);\n"
        "Pair{left: 1, right: null};\n"
        "[1, 2, 3];\n"
        "obj.field;\n"
        "arr[0];\n"
        "arr[:];\n"
        "arr[1:];\n"
        "arr[:2];\n"
        "arr[1:2];\n"
        "arr[null:null];\n"
        "arr[0].field;\n";
    SourceId id{};
    auto program = parse_text("expressions", text, id);
    require_range("program", program->span(), id, 0, 309);
    REQUIRE(program->items().size() == 31);
    auto expression = [&](std::size_t index) -> const Expr & {
        return dynamic_cast<const ExprStmt &>(program->items()[index]).expr();
    };

    // 字面量与名称。
    const auto &integer = dynamic_cast<const IntExpr &>(expression(0));
    require_range("int literal", integer.span(), id, 0, 1);
    REQUIRE(integer.digits() == "1");
    const auto &decimal = dynamic_cast<const FloatExpr &>(expression(1));
    require_range("float literal", decimal.span(), id, 3, 6);
    REQUIRE(decimal.text() == "1.5");
    const auto &string_literal = dynamic_cast<const StringExpr &>(expression(2));
    require_range("string literal", string_literal.span(), id, 8, 14);
    REQUIRE(string_literal.value() == "text");
    const auto &true_literal = dynamic_cast<const BoolExpr &>(expression(3));
    require_range("true literal", true_literal.span(), id, 16, 20);
    REQUIRE(true_literal.value());
    const auto &false_literal = dynamic_cast<const BoolExpr &>(expression(4));
    require_range("false literal", false_literal.span(), id, 22, 27);
    REQUIRE(!false_literal.value());
    require_range("null literal", expression(5).span(), id, 29, 33);
    REQUIRE(dynamic_cast<const NullExpr *>(&expression(5)) != nullptr);
    const auto &name = dynamic_cast<const NameExpr &>(expression(6));
    require_range("name expression", name.span(), id, 35, 39);
    REQUIRE(name.name() == "name");
    require_range("name expression name", name.name_span(), id, 35, 39);

    // 分组与乘法：分组范围包含括号，内部加法保持独立范围。
    const auto &product = dynamic_cast<const BinaryExpr &>(expression(7));
    require_range("product", product.span(), id, 41, 52);
    require_range("multiplication operator", product.operator_span(), id, 49, 50);
    require_binary_op(product, BinaryOp::Multiply);
    const auto &group = dynamic_cast<const GroupExpr &>(product.left());
    require_range("group", group.span(), id, 41, 48);
    const auto &group_sum = dynamic_cast<const BinaryExpr &>(group.expr());
    require_range("group sum", group_sum.span(), id, 42, 47);
    require_range("group addition operator", group_sum.operator_span(), id, 44, 45);
    require_binary_op(group_sum, BinaryOp::Add);
    require_range("group left", group_sum.left().span(), id, 42, 43);
    require_range("group right", group_sum.right().span(), id, 46, 47);
    require_range("product right", product.right().span(), id, 51, 52);

    // 一元运算：操作符范围与操作数范围分离，操作数右结合。
    const auto &minus = dynamic_cast<const UnaryExpr &>(expression(8));
    require_range("unary minus", minus.span(), id, 54, 60);
    require_range("unary minus operator", minus.operator_span(), id, 54, 55);
    require_unary_op(minus, UnaryOp::Minus);
    require_range("unary minus operand", minus.operand().span(), id, 55, 60);
    const auto &not_expression = dynamic_cast<const UnaryExpr &>(expression(9));
    require_range("unary not", not_expression.span(), id, 62, 67);
    require_range("unary not operator", not_expression.operator_span(), id, 62, 63);
    require_unary_op(not_expression, UnaryOp::Not);
    const auto &plus = dynamic_cast<const UnaryExpr &>(expression(10));
    require_range("unary plus", plus.span(), id, 69, 71);
    require_range("unary plus operator", plus.operator_span(), id, 69, 70);
    require_unary_op(plus, UnaryOp::Plus);
    require_range("unary plus operand", plus.operand().span(), id, 70, 71);

    // 算术优先级与左结合：减法、整除、除法、乘法、取余逐层嵌套。
    const auto &difference = dynamic_cast<const BinaryExpr &>(expression(11));
    require_range("difference", difference.span(), id, 73, 95);
    require_range("subtraction operator", difference.operator_span(), id, 75, 76);
    require_binary_op(difference, BinaryOp::Subtract);
    require_range("difference left", difference.left().span(), id, 73, 74);
    const auto &remainder = dynamic_cast<const BinaryExpr &>(difference.right());
    require_range("remainder", remainder.span(), id, 77, 95);
    require_range("remainder operator", remainder.operator_span(), id, 92, 93);
    require_binary_op(remainder, BinaryOp::Modulo);
    const auto &floor_division = dynamic_cast<const BinaryExpr &>(remainder.left());
    require_range("floor division", floor_division.span(), id, 77, 91);
    require_range("floor division operator", floor_division.operator_span(), id, 87, 89);
    require_binary_op(floor_division, BinaryOp::FloorDivide);
    const auto &division = dynamic_cast<const BinaryExpr &>(floor_division.left());
    require_range("division", division.span(), id, 77, 86);
    require_range("division operator", division.operator_span(), id, 83, 84);
    require_binary_op(division, BinaryOp::Divide);
    const auto &grouped_product = dynamic_cast<const BinaryExpr &>(division.left());
    require_range("nested product", grouped_product.span(), id, 77, 82);
    require_range("nested multiplication operator", grouped_product.operator_span(), id, 79, 80);
    require_binary_op(grouped_product, BinaryOp::Multiply);
    require_range("nested product left", grouped_product.left().span(), id, 77, 78);
    require_range("nested product right", grouped_product.right().span(), id, 81, 82);
    require_range("division right", division.right().span(), id, 85, 86);
    require_range("floor division right", floor_division.right().span(), id, 90, 91);
    require_range("remainder right", remainder.right().span(), id, 94, 95);

    // 比较运算：每层最多一个操作符。
    const auto &less = dynamic_cast<const BinaryExpr &>(expression(12));
    require_range("comparison less", less.span(), id, 97, 102);
    require_range("less operator", less.operator_span(), id, 99, 100);
    require_compare_op(less, CompareOp::Less);
    const auto &less_equal = dynamic_cast<const BinaryExpr &>(expression(13));
    require_range("comparison less equal", less_equal.span(), id, 104, 110);
    require_range("less equal operator", less_equal.operator_span(), id, 106, 108);
    require_compare_op(less_equal, CompareOp::LessEqual);
    const auto &greater = dynamic_cast<const BinaryExpr &>(expression(14));
    require_range("comparison greater", greater.span(), id, 112, 117);
    require_range("greater operator", greater.operator_span(), id, 114, 115);
    require_compare_op(greater, CompareOp::Greater);
    const auto &greater_equal = dynamic_cast<const BinaryExpr &>(expression(15));
    require_range("comparison greater equal", greater_equal.span(), id, 119, 125);
    require_range("greater equal operator", greater_equal.operator_span(), id, 121, 123);
    require_compare_op(greater_equal, CompareOp::GreaterEqual);
    const auto &equal = dynamic_cast<const BinaryExpr &>(expression(16));
    require_range("comparison equal", equal.span(), id, 127, 133);
    require_range("equal operator", equal.operator_span(), id, 129, 131);
    require_compare_op(equal, CompareOp::Equal);
    const auto &not_equal = dynamic_cast<const BinaryExpr &>(expression(17));
    require_range("comparison not equal", not_equal.span(), id, 135, 141);
    require_range("not equal operator", not_equal.operator_span(), id, 137, 139);
    require_compare_op(not_equal, CompareOp::NotEqual);

    // 逻辑运算。
    const auto &logical_and = dynamic_cast<const LogicalExpr &>(expression(18));
    require_range("logical and", logical_and.span(), id, 143, 156);
    require_range("logical and operator", logical_and.operator_span(), id, 148, 150);
    require_logical_op(logical_and, LogicalOp::And);
    require_range("logical and left", logical_and.left().span(), id, 143, 147);
    require_range("logical and right", logical_and.right().span(), id, 151, 156);
    const auto &logical_or = dynamic_cast<const LogicalExpr &>(expression(19));
    require_range("logical or", logical_or.span(), id, 158, 171);
    require_range("logical or operator", logical_or.operator_span(), id, 163, 165);
    require_logical_op(logical_or, LogicalOp::Or);

    // 调用：名称位置与实参顺序独立记录。
    const auto &call = dynamic_cast<const CallExpr &>(expression(20));
    require_range("call", call.span(), id, 173, 184);
    REQUIRE(call.name() == "print");
    require_range("call name", call.name_span(), id, 173, 178);
    REQUIRE(call.args().size() == 2);
    require_range("call first argument", call.args()[0].span(), id, 179, 180);
    require_range("call second argument", call.args()[1].span(), id, 182, 183);

    // 结构构造：类型名称与字段名称位置独立记录，字段值保持源码顺序。
    const auto &construct = dynamic_cast<const ConstructExpr &>(expression(21));
    require_range("construct", construct.span(), id, 186, 212);
    REQUIRE(construct.name() == "Pair");
    require_range("construct name", construct.name_span(), id, 186, 190);
    REQUIRE(construct.fields().size() == 2);
    REQUIRE(construct.fields()[0].name() == "left");
    require_range("field left init name", construct.fields()[0].name_span(), id, 191, 195);
    require_range("field left init value", construct.fields()[0].value().span(), id, 197, 198);
    REQUIRE(construct.fields()[1].name() == "right");
    require_range("field right init name", construct.fields()[1].name_span(), id, 200, 205);
    require_range("field right init value", construct.fields()[1].value().span(), id, 207, 211);

    // 数组字面量：节点范围包含方括号，元素按源码顺序。
    const auto &array = dynamic_cast<const ArrayExpr &>(expression(22));
    require_range("array", array.span(), id, 214, 223);
    REQUIRE(array.elements().size() == 3);
    require_range("array first element", array.elements()[0].span(), id, 215, 216);
    require_range("array second element", array.elements()[1].span(), id, 218, 219);
    require_range("array third element", array.elements()[2].span(), id, 221, 222);

    // 字段访问：点号位置与字段名称位置分别记录。
    const auto &field = dynamic_cast<const FieldExpr &>(expression(23));
    require_range("field", field.span(), id, 225, 234);
    REQUIRE(field.name() == "field");
    require_range("field access", field.access_span(), id, 228, 229);
    require_range("field name", field.name_span(), id, 229, 234);
    const auto &field_receiver = dynamic_cast<const NameExpr &>(field.receiver());
    require_range("field receiver", field_receiver.span(), id, 225, 228);
    REQUIRE(field_receiver.name() == "obj");

    // 下标访问：左方括号位置与接收表达式、下标表达式范围。
    const auto &index = dynamic_cast<const IndexExpr &>(expression(24));
    require_range("index", index.span(), id, 236, 242);
    require_range("index access", index.access_span(), id, 239, 240);
    const auto &index_receiver = dynamic_cast<const NameExpr &>(index.receiver());
    require_range("index receiver", index_receiver.span(), id, 236, 239);
    REQUIRE(index_receiver.name() == "arr");
    require_range("index value", index.index().span(), id, 240, 241);

    // 切片：省略端点为 nullptr，显式 null 为 NullExpr。
    const auto &full_slice = dynamic_cast<const SliceExpr &>(expression(25));
    require_range("full slice", full_slice.span(), id, 244, 250);
    require_range("full slice access", full_slice.access_span(), id, 247, 248);
    require_range("full slice receiver", full_slice.receiver().span(), id, 244, 247);
    REQUIRE(full_slice.start() == nullptr);
    REQUIRE(full_slice.end() == nullptr);
    const auto &open_start_slice = dynamic_cast<const SliceExpr &>(expression(26));
    require_range("open start slice", open_start_slice.span(), id, 252, 259);
    require_range("open start slice access", open_start_slice.access_span(), id, 255, 256);
    REQUIRE(open_start_slice.start() != nullptr);
    require_range("open start slice start", open_start_slice.start()->span(), id, 256, 257);
    REQUIRE(open_start_slice.end() == nullptr);
    const auto &open_end_slice = dynamic_cast<const SliceExpr &>(expression(27));
    require_range("open end slice", open_end_slice.span(), id, 261, 268);
    require_range("open end slice access", open_end_slice.access_span(), id, 264, 265);
    REQUIRE(open_end_slice.start() == nullptr);
    REQUIRE(open_end_slice.end() != nullptr);
    require_range("open end slice end", open_end_slice.end()->span(), id, 266, 267);
    const auto &bounded_slice = dynamic_cast<const SliceExpr &>(expression(28));
    require_range("bounded slice", bounded_slice.span(), id, 270, 278);
    require_range("bounded slice access", bounded_slice.access_span(), id, 273, 274);
    REQUIRE(bounded_slice.start() != nullptr);
    REQUIRE(bounded_slice.end() != nullptr);
    require_range("bounded slice start", bounded_slice.start()->span(), id, 274, 275);
    require_range("bounded slice end", bounded_slice.end()->span(), id, 276, 277);
    const auto &null_slice = dynamic_cast<const SliceExpr &>(expression(29));
    require_range("null slice", null_slice.span(), id, 280, 294);
    require_range("null slice access", null_slice.access_span(), id, 283, 284);
    REQUIRE(dynamic_cast<const NullExpr *>(null_slice.start()) != nullptr);
    REQUIRE(dynamic_cast<const NullExpr *>(null_slice.end()) != nullptr);
    require_range("null slice start", null_slice.start()->span(), id, 284, 288);
    require_range("null slice end", null_slice.end()->span(), id, 289, 293);

    // 连续后缀：先下标后字段，外层节点覆盖整个后缀链。
    const auto &chained_field = dynamic_cast<const FieldExpr &>(expression(30));
    require_range("chained field", chained_field.span(), id, 296, 308);
    REQUIRE(chained_field.name() == "field");
    require_range("chained field access", chained_field.access_span(), id, 302, 303);
    require_range("chained field name", chained_field.name_span(), id, 303, 308);
    const auto &chained_index = dynamic_cast<const IndexExpr &>(chained_field.receiver());
    require_range("chained index", chained_index.span(), id, 296, 302);
    require_range("chained index access", chained_index.access_span(), id, 299, 300);
    require_range("chained index receiver", chained_index.receiver().span(), id, 296, 299);
    require_range("chained index value", chained_index.index().span(), id, 300, 301);
}

// 空形式：空程序、空块、空参数、空实参、空结构字段、空数组、空构造与尾部杂项。
MYB_TEST(frontend_span_empty_forms) {
    SourceId id{};
    // 空程序：节点范围为 {source,0,0}，无顶层项，EOF 正常结束。
    {
        auto program = parse_text("empty_program", "", id);
        require_range("empty program", program->span(), id, 0, 0);
        REQUIRE(program->items().empty());
    }
    // 空块：节点范围仍包含一对花括号。
    {
        auto program = parse_text("empty_block", "{}", id);
        REQUIRE(program->items().size() == 1);
        const auto &block = dynamic_cast<const BlockStmt &>(program->items()[0]);
        require_range("empty block", block.span(), id, 0, 2);
        REQUIRE(block.statements().empty());
    }
    // 空参数与空函数体：声明范围覆盖到右花括号。
    {
        auto program = parse_text("empty_parameters", "fn f(){}", id);
        const auto &function = dynamic_cast<const FunctionDecl &>(program->items()[0]);
        require_range("empty parameters function", function.span(), id, 0, 8);
        REQUIRE(function.parameters().empty());
        require_range("empty parameters name", function.name_span(), id, 3, 4);
        require_range("empty parameters body", function.body().span(), id, 6, 8);
        REQUIRE(function.body().statements().empty());
    }
    // 空实参：调用范围覆盖到右圆括号，实参序列为空。
    {
        auto program = parse_text("empty_arguments", "f();", id);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("empty arguments statement", statement.span(), id, 0, 4);
        const auto &call = dynamic_cast<const CallExpr &>(statement.expr());
        require_range("empty arguments call", call.span(), id, 0, 3);
        require_range("empty arguments name", call.name_span(), id, 0, 1);
        REQUIRE(call.args().empty());
    }
    // 空结构字段。
    {
        auto program = parse_text("empty_fields", "struct S{}", id);
        const auto &structure = dynamic_cast<const StructDecl &>(program->items()[0]);
        require_range("empty fields structure", structure.span(), id, 0, 10);
        require_range("empty fields name", structure.name_span(), id, 7, 8);
        REQUIRE(structure.fields().empty());
    }
    // 空数组字面量。
    {
        auto program = parse_text("empty_array", "[];", id);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("empty array statement", statement.span(), id, 0, 3);
        const auto &array = dynamic_cast<const ArrayExpr &>(statement.expr());
        require_range("empty array", array.span(), id, 0, 2);
        REQUIRE(array.elements().empty());
    }
    // 空构造。
    {
        auto program = parse_text("empty_construct", "P{};", id);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("empty construct statement", statement.span(), id, 0, 4);
        const auto &construct = dynamic_cast<const ConstructExpr &>(statement.expr());
        require_range("empty construct", construct.span(), id, 0, 3);
        require_range("empty construct name", construct.name_span(), id, 0, 1);
        REQUIRE(construct.fields().empty());
    }
    // 尾部注释与空白：到达 EOF 不记录错误，节点范围不延伸到尾部杂项。
    {
        auto program = parse_text("trailing_trivia", "f();  # comment\r\n\t", id);
        require_range("trailing program", program->span(), id, 0, 4);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("trailing statement", statement.span(), id, 0, 4);
        const auto &call = dynamic_cast<const CallExpr &>(statement.expr());
        require_range("trailing call", call.span(), id, 0, 3);
        REQUIRE(call.args().empty());
    }
    // 前导空白、注释与 BOM 不移动程序节点起点：空 items 归约固定在字节 0。
    {
        auto program = parse_text("leading_trivia", "  # c\r\n\t x;", id);
        require_range("leading trivia program", program->span(), id, 0, 11);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("leading trivia statement", statement.span(), id, 9, 11);
    }
    {
        auto program = parse_text("leading_bom", "\xEF\xBB\xBFx;", id);
        require_range("leading bom program", program->span(), id, 0, 5);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("leading bom statement", statement.span(), id, 3, 5);
    }
}

// 现有 frontend_edges、checker_cases 已断言的精确错误范围，集中到一张表。
MYB_TEST(frontend_span_error_ranges) {
    const SyntaxCase cases[] = {
        {"fn f(){let x=@;}", 13, 14},
        {"let a=[1,];", 9, 10},
        {"let s='bad\\q';", 10, 12},
        {"fn f(){'unterminated", 7, 20},
        {"for(let x in []){", 17, 17},
        {"let x=1;\r\n\xF0\x9F\x98\x80;", 10, 14},
        {std::string("1;\0print(1);", 12), 2, 3},
        {"\xF0\x9F\x98\x80;", 0, 4},
    };
    for (const SyntaxCase &test_case : cases) {
        require_syntax_error(test_case);
    }
}

// 词法错误范围：BOM、非法数字、非法字节组合、非法转义、未闭合字符串与非法字符。
MYB_TEST(frontend_span_lexical_errors) {
    const SyntaxCase cases[] = {
        {"fn f(){}\xEF\xBB\xBF;", 8, 11},
        {"1e;", 0, 2},
        {"1e+;", 0, 3},
        {"1.;", 0, 2},
        {"1..2;", 0, 4},
        {"1.2.3;", 0, 5},
        {"12abc;", 0, 5},
        {"0x12;", 0, 4},
        {"1_000;", 0, 5},
        {"\"bad\\q\";", 4, 6},
        {"\"bad\\u{D800}\";", 4, 12},
        {"\"bad\\u{110000}\";", 4, 14},
        {"\"bad\\u{}\";", 4, 6},
        {"\"bad\\0\";", 4, 6},
        {"\"bad\n\";", 4, 5},
        {"\"bad", 0, 4},
        {"@;", 0, 1},
    };
    for (const SyntaxCase &test_case : cases) {
        require_syntax_error(test_case);
    }
}

// 补充语法错误范围：缺少分隔符、缺少 let/in、块内声明、尾随逗号、
// 链式比较与赋值、调用形式、else 分支等非法形式。
MYB_TEST(frontend_span_parse_errors) {
    const SyntaxCase cases[] = {
        {";", 0, 1},
        {"let x=1", 7, 7},
        {"let a=[1;", 8, 9},
        {"while(true{}", 10, 11},
        {"do {}", 5, 5},
        {"do {} while(false)", 18, 18},
        {"do {} while false;", 12, 17},
        {"do 1; while(false);", 3, 4},
        {"fn f(){", 7, 7},
        {"struct S{a Int64;}", 11, 16},
        {"struct S{a:Int64,}", 16, 17},
        {"for(x in []){}", 4, 5},
        {"for(let x []){}", 10, 11},
        {"fn f(){fn g(){}}", 7, 9},
        {"{struct P{}}", 1, 7},
        {"a[];", 2, 3},
        {"print(1,);", 8, 9},
        {"fn f(a,){}", 7, 8},
        {"[1,];", 3, 4},
        {"P{a:1,};", 6, 7},
        {"1<2<3;", 3, 4},
        {"a=b=c;", 3, 4},
        {"(f)();", 3, 4},
        {"a.f();", 3, 4},
        {"1(2);", 1, 2},
        {"else {}", 0, 4},
        {"if true {}", 3, 7},
        {"if(true){};", 10, 11},
        {"a[::];", 3, 4},
        {"fn f(){};", 8, 9},
        {"struct S{};", 10, 11},
        {".5;", 0, 1},
    };
    for (const SyntaxCase &test_case : cases) {
        require_syntax_error(test_case);
    }
}

// do-while、复合赋值与自增自减表达式的节点、操作符与目标位置。
MYB_TEST(frontend_span_updates) {
    SourceId id{};
    {
        auto program = parse_text("do_while", "do { continue; } while (x);", id);
        const auto &loop = dynamic_cast<const DoWhileStmt &>(program->items()[0]);
        require_range("do while", loop.span(), id, 0, 27);
        require_range("do while body", loop.body().span(), id, 3, 16);
        const auto &continuation =
            dynamic_cast<const ContinueStmt &>(loop.body().statements()[0]);
        require_range("do while continue", continuation.span(), id, 5, 14);
        const auto &condition = dynamic_cast<const NameExpr &>(loop.condition());
        require_range("do while condition", condition.span(), id, 24, 25);
        REQUIRE(condition.name() == "x");
    }
    {
        auto program = parse_text("compound_name", "a += 1;", id);
        const auto &assignment = dynamic_cast<const AssignStmt &>(program->items()[0]);
        require_range("compound name", assignment.span(), id, 0, 7);
        require_range("compound name operator", assignment.operator_span(), id, 2, 4);
        REQUIRE(assignment.compound() == BinaryOp::Add);
        require_range("compound name target", assignment.target().span(), id, 0, 1);
        require_range("compound name value", assignment.value().span(), id, 5, 6);
    }
    {
        auto program = parse_text("compound_index", "a[0] //= 2;", id);
        const auto &assignment = dynamic_cast<const AssignStmt &>(program->items()[0]);
        require_range("compound index", assignment.span(), id, 0, 11);
        require_range("compound index operator", assignment.operator_span(), id, 5, 8);
        REQUIRE(assignment.compound() == BinaryOp::FloorDivide);
        const auto &index = dynamic_cast<const IndexExpr &>(assignment.target());
        require_range("compound index target", index.span(), id, 0, 4);
        require_range("compound index access", index.access_span(), id, 1, 2);
        require_range("compound index receiver", index.receiver().span(), id, 0, 1);
        require_range("compound index expression", index.index().span(), id, 2, 3);
        require_range("compound index value", assignment.value().span(), id, 9, 10);
    }
    {
        auto program = parse_text("compound_field", "p.n %= 2;", id);
        const auto &assignment = dynamic_cast<const AssignStmt &>(program->items()[0]);
        require_range("compound field", assignment.span(), id, 0, 9);
        require_range("compound field operator", assignment.operator_span(), id, 4, 6);
        REQUIRE(assignment.compound() == BinaryOp::Modulo);
        const auto &field = dynamic_cast<const FieldExpr &>(assignment.target());
        require_range("compound field target", field.span(), id, 0, 3);
        require_range("compound field access", field.access_span(), id, 1, 2);
        require_range("compound field name", field.name_span(), id, 2, 3);
        require_range("compound field value", assignment.value().span(), id, 7, 8);
    }
    {
        auto program = parse_text("postfix_increment", "i++;", id);
        const auto &statement = dynamic_cast<const ExprStmt &>(program->items()[0]);
        require_range("postfix statement", statement.span(), id, 0, 4);
        const auto &increment = dynamic_cast<const IncrementExpr &>(statement.expr());
        require_range("postfix increment", increment.span(), id, 0, 3);
        require_range("postfix operator", increment.operator_span(), id, 1, 3);
        require_range("postfix target", increment.target().span(), id, 0, 1);
        REQUIRE(!increment.decrement());
        REQUIRE(!increment.prefix());
    }
    {
        auto program = parse_text("prefix_increment", "++p.n;", id);
        const auto &increment = dynamic_cast<const IncrementExpr &>(
            dynamic_cast<const ExprStmt &>(program->items()[0]).expr());
        require_range("prefix increment", increment.span(), id, 0, 5);
        require_range("prefix operator", increment.operator_span(), id, 0, 2);
        const auto &field = dynamic_cast<const FieldExpr &>(increment.target());
        require_range("prefix target", field.span(), id, 2, 5);
        require_range("prefix field access", field.access_span(), id, 3, 4);
        require_range("prefix field name", field.name_span(), id, 4, 5);
        REQUIRE(increment.prefix());
    }
    {
        auto program = parse_text("element_decrement", "a[i]--;", id);
        const auto &increment = dynamic_cast<const IncrementExpr &>(
            dynamic_cast<const ExprStmt &>(program->items()[0]).expr());
        require_range("element decrement", increment.span(), id, 0, 6);
        require_range("element operator", increment.operator_span(), id, 4, 6);
        const auto &index = dynamic_cast<const IndexExpr &>(increment.target());
        require_range("element target", index.span(), id, 0, 4);
        REQUIRE(increment.decrement());
    }
    {
        auto program = parse_text("increment_index", "a[i++] = 1;", id);
        const auto &assignment = dynamic_cast<const AssignStmt &>(program->items()[0]);
        require_range("increment index assignment", assignment.span(), id, 0, 11);
        const auto &index = dynamic_cast<const IndexExpr &>(assignment.target());
        require_range("increment index target", index.span(), id, 0, 6);
        const auto &increment = dynamic_cast<const IncrementExpr &>(index.index());
        require_range("increment index expression", increment.span(), id, 2, 5);
        require_range("increment index operator", increment.operator_span(), id, 3, 5);
    }
    {
        auto program = parse_text("increment_argument", "f(i--);", id);
        const auto &call = dynamic_cast<const CallExpr &>(
            dynamic_cast<const ExprStmt &>(program->items()[0]).expr());
        require_range("increment argument call", call.span(), id, 0, 6);
        const auto &increment = dynamic_cast<const IncrementExpr &>(call.args()[0]);
        require_range("increment argument", increment.span(), id, 2, 5);
        require_range("increment argument operator", increment.operator_span(), id, 3, 5);
    }
    {
        auto program = parse_text("increment_condition", "while (i++ < 3) { }", id);
        const auto &loop = dynamic_cast<const WhileStmt &>(program->items()[0]);
        require_range("increment condition while", loop.span(), id, 0, 19);
        const auto &comparison = dynamic_cast<const BinaryExpr &>(loop.condition());
        require_range("increment condition", comparison.span(), id, 7, 14);
        require_range("increment condition compare", comparison.operator_span(), id, 11, 12);
        const auto &increment = dynamic_cast<const IncrementExpr &>(comparison.left());
        require_range("increment condition left", increment.span(), id, 7, 10);
        require_range("increment condition operator", increment.operator_span(), id, 8, 10);
    }
}
