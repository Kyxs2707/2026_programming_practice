#include "ast/factory.hpp"
#include "fixtures.hpp"
#include "frontend/driver.hpp"
#include "semantic/checker.hpp"
#include "source/source.hpp"
#include "test_hooks.hpp"
#include "test_support.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
using namespace myb;
static_assert(std::has_virtual_destructor_v<Node>);
static_assert(std::is_abstract_v<AstVisitor>);
MYB_TEST(ast_contract) {
    EmergencyFailure first;
    AstFactory f(first);
    SourceSpan span{0, 0, 1};
    std::unique_ptr<Expr> e = f.make<IntExpr>(span, std::string("1"));
    REQUIRE(e->height() == 1);
    for (std::uint32_t i = 1; i < kMaxAstHeight; ++i)
        e = f.make<GroupExpr>(span, std::move(e));
    REQUIRE(e->height() == kMaxAstHeight);
    try {
        e = f.make<GroupExpr>(span, std::move(e));
        REQUIRE(false);
    } catch (const HostFailure &h) {
        REQUIRE(h.header().reason == ReasonCode::Capacity);
    }
    REQUIRE(e->height() == kMaxAstHeight);
}
MYB_TEST(frontend_smoke) {
    EmergencyFailure first;
    SourceManager sources(first);
    auto id = sources.add("smoke", "print(1 + 2);");
    Driver d(sources, id);
    auto ast = d.parse();
    REQUIRE(ast->items().size() == 1);
    auto &statement = dynamic_cast<const ExprStmt &>(ast->items()[0]);
    auto &call = dynamic_cast<const CallExpr &>(statement.expr());
    REQUIRE(call.name() == "print");
    REQUIRE(call.name_span().begin == 0);
    REQUIRE(call.name_span().end == 5);
    REQUIRE(call.args().size() == 1);
    auto &add = dynamic_cast<const BinaryExpr &>(call.args()[0]);
    REQUIRE(std::get<BinaryOp>(add.op()) == BinaryOp::Add);
    REQUIRE(add.operator_span().begin == 8);
    Checker checker(first);
    auto checked = checker.check(*ast);
    REQUIRE(checked.literals.size() == 2);
    auto empty = sources.add("empty", "");
    Driver empty_driver(sources, empty);
    REQUIRE(empty_driver.parse()->items().empty());
    auto bad = sources.add("bad", std::string("@\0x", 3));
    try {
        Driver bad_driver(sources, bad);
        bad_driver.parse();
        REQUIRE(false);
    } catch (const FrontendFailure &) {
    }
    Driver again(sources, id);
    REQUIRE(again.parse()->items().size() == 1);
    TestHooks::fail_next(FaultPoint::FrontendAllocation);
    try {
        Driver injected(sources, id);
        injected.parse();
        REQUIRE(false);
    } catch (const HostFailure &h) {
        REQUIRE(h.header().domain == FailureDomain::Resource);
        REQUIRE(h.header().reason == ReasonCode::Allocation);
    }
    TestHooks::clear_fault();
    Driver after_fault(sources, id);
    REQUIRE(after_fault.parse()->items().size() == 1);
}

MYB_TEST(frontend_edges) {
    auto parse = [](SourceManager &s, std::string input) {
        auto id = s.add("edges", std::move(input));
        Driver d(s, id);
        return d.parse();
    };
    EmergencyFailure first;
    SourceManager sources(first);
    Checker checker(first);
    for (auto input : {"-9223372036854775808;", "(-9223372036854775808);",
                       "- 0009223372036854775808;", "-(-9223372036854775808);"}) {
        auto tree = parse(sources, input);
        auto c = checker.check(*tree);
        REQUIRE(!c.literals.empty());
    }
    for (auto input : {"9223372036854775808;", "-(9223372036854775808);", "9223372036854775809;"}) {
        try {
            auto tree = parse(sources, input);
            checker.check(*tree);
            REQUIRE(false);
        } catch (const FrontendFailure &f) {
            REQUIRE(f.header().reason == ReasonCode::Range);
        }
    }
    for (auto input : {"print(1,);", "1e;", "1e+;", "1.;", ".5;", "12abc;", "0x12;", ";",
                       "\"bad\\q\";", "\"bad\\u{D800}\";", "\"bad\\u{110000}\";",
                       "\"bad\\u{}\";", "\"bad\\0\";", "\"bad\n\";", "\"bad"}) {
        try {
            parse(sources, input);
            REQUIRE(false);
        } catch (const FrontendFailure &) {
        }
    }
    auto unicode = parse(sources, "\xEF\xBB\xBF\r\n# text\r'\\u{0}\\u{1F600}';");
    auto &literal = dynamic_cast<const StringExpr &>(
        dynamic_cast<const ExprStmt &>(unicode->items()[0]).expr());
    REQUIRE(literal.value() == std::string("\0\xF0\x9F\x98\x80", 5));
    REQUIRE(literal.span().begin == 12);
    try {
        parse(sources, std::string("1;\0print(1);", 12));
        REQUIRE(false);
    } catch (const FrontendFailure &f) {
        REQUIRE(f.header().span->begin == 2);
        REQUIRE(f.header().span->end == 3);
    }
    try {
        parse(sources, "\xF0\x9F\x98\x80;");
        REQUIRE(false);
    } catch (const FrontendFailure &f) {
        REQUIRE(f.header().span->begin == 0);
        REQUIRE(f.header().span->end == 4);
    }
}

MYB_TEST(ast_dispatch_and_cleanup) {
    struct Counter final : AstVisitor {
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
    struct DestructionProbe final : Expr {
        int &destroyed;
        explicit DestructionProbe(int &d) : Expr({0, 0, 0}, 1), destroyed(d) {}
        ~DestructionProbe() noexcept override {
            ++destroyed;
        }
        void accept(AstVisitor &) const override {}
    };
    EmergencyFailure first;
    AstFactory f(first);
    SourceSpan s{0, 0, 0};
    Counter visitor;
    auto group = f.make<GroupExpr>(s, f.make<IntExpr>(s, std::string("1")));
    group->accept(visitor);
    REQUIRE(visitor.count == 1);
    int destroyed = 0;
    {
        std::unique_ptr<Node> root =
            f.make<GroupExpr>(s, std::make_unique<DestructionProbe>(destroyed));
    }
    REQUIRE(destroyed == 1);
    std::unique_ptr<Expr> expression = f.make<IntExpr>(s, std::string("1"));
    for (std::uint32_t i = 1; i < kMaxAstHeight - 2; ++i)
        expression = f.make<GroupExpr>(s, std::move(expression));
    std::vector<std::unique_ptr<TopItem>> items;
    items.push_back(f.make<ExprStmt>(s, std::move(expression)));
    auto root = f.make<AstProgram>(s, std::move(items));
    REQUIRE(root->height() == kMaxAstHeight);
    auto *one = static_cast<const ReadOnlyNodes<TopItem> *>(&root->items());
    static_assert(std::is_same_v<decltype((*one)[0]), const TopItem &>);
}

MYB_TEST(frontend_unicode_identifiers) {
    EmergencyFailure first;
    SourceManager sources(first);
    const std::string program =
        "struct 记录 { 名称: String; 数值: Int64; }\n"
        "fn 计算(左, 右) { let 和 = 左 + 右; return 和; }\n"
        "for (let 项 in [1, 2]) { print(项); }\n";
    auto id = sources.add("unicode", program);
    Driver driver(sources, id);
    auto ast = driver.parse();
    REQUIRE(ast->items().size() == 3);
    auto &record = dynamic_cast<const StructDecl &>(ast->items()[0]);
    REQUIRE(record.name() == "记录");
    REQUIRE(record.fields().size() == 2);
    REQUIRE(record.fields()[0].name == "名称");
    REQUIRE(record.fields()[1].name == "数值");
    auto &function = dynamic_cast<const FunctionDecl &>(ast->items()[1]);
    REQUIRE(function.name() == "计算");
    REQUIRE(function.parameters().size() == 2);
    REQUIRE(function.parameters()[0].name == "左");
    REQUIRE(function.parameters()[1].name == "右");
    auto &loop = dynamic_cast<const ForStmt &>(ast->items()[2]);
    REQUIRE(loop.name() == "项");
    Checker checker(first);
    auto checked = checker.check(*ast);
    REQUIRE(checked.literals.size() == 2);
}

MYB_TEST(frontend_unicode_identifiers_run) {
    VmFixture fixture;
    const std::string program =
        "struct 记录 { 名称: String; 数值: Int64; }\n"
        "fn 计算(左, 右) { return 左 + 右; }\n"
        "let 一条 = 记录 { 名称: \"甲\", 数值: 计算(1, 2) };\n"
        "print(一条.名称);\n"
        "print(一条.数值);\n";
    const auto run = fixture.run(program);
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == std::string("甲\n3\n"));
    REQUIRE(run.stderr_bytes.empty());
}

MYB_TEST(frontend_unicode_identifier_errors) {
    EmergencyFailure first;
    SourceManager sources(first);
    auto duplicate = sources.add("unicode-duplicate", "let 变量 = 1;\nlet 变量 = 2;\n");
    Driver duplicate_driver(sources, duplicate);
    auto duplicate_ast = duplicate_driver.parse();
    Checker duplicate_checker(first);
    try {
        duplicate_checker.check(*duplicate_ast);
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        REQUIRE(failure.header().reason == ReasonCode::Declaration);
        REQUIRE(failure.header().span.has_value());
        const auto position = sources.locate(duplicate, failure.header().span->begin);
        REQUIRE(position.line == 2);
        REQUIRE(position.column == 5);
    }
    auto protected_name = sources.add("unicode-protected", "let print = 1;");
    Driver protected_driver(sources, protected_name);
    auto protected_ast = protected_driver.parse();
    Checker protected_checker(first);
    try {
        protected_checker.check(*protected_ast);
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        REQUIRE(failure.header().reason == ReasonCode::Declaration);
    }
    auto fullwidth = sources.add("unicode-fullwidth", "let Ａ = 1;");
    try {
        Driver fullwidth_driver(sources, fullwidth);
        fullwidth_driver.parse();
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        REQUIRE(failure.header().reason == ReasonCode::Syntax);
        REQUIRE(failure.header().span.has_value());
        const auto position = sources.locate(fullwidth, failure.header().span->begin);
        REQUIRE(position.line == 1);
        REQUIRE(position.column == 5);
        REQUIRE(std::string_view(failure.message()).find("U+FF21 is a fullwidth form") !=
                std::string_view::npos);
    }
    auto compat = sources.add("unicode-compat", "let 丽 = 1;");
    try {
        Driver compat_driver(sources, compat);
        compat_driver.parse();
        REQUIRE(false);
    } catch (const FrontendFailure &failure) {
        REQUIRE(failure.header().reason == ReasonCode::Syntax);
        REQUIRE(failure.header().span.has_value());
        const auto position = sources.locate(compat, failure.header().span->begin);
        REQUIRE(position.line == 1);
        REQUIRE(position.column == 5);
        REQUIRE(std::string_view(failure.message()).find("U+4E3D") != std::string_view::npos);
    }
}
