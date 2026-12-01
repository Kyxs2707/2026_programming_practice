#pragma once
#include "ast/factory.hpp"
#include "frontend/lexer.hpp"
#include "source/span.hpp"
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>
#ifndef MYB_PARSER_MAX_DEPTH
#define MYB_PARSER_MAX_DEPTH 4096
#endif
namespace myb {
/**
 * @brief 在词法单元流上执行一次完整文件的递归下降解析。
 *
 * 借用 lexer、factory 和 failure，三者须覆盖解析器寿命；只读取一个向前看
 * 词法单元，词法或语法错误在首错处终止。解析器不恢复、不收集第二个错误，
 * 异常展开时已构造的子树由 unique_ptr 清理。
 */
class RdParser {
  public:
    /**
     * @brief 为一次完整文件解析建立解析器。
     * @param[in] lexer 借用词法分析器，须覆盖解析器寿命。
     * @param[in] factory 借用 AST 工厂，须覆盖解析器寿命。
     * @param[in] failure 借用会话首错记录，须覆盖解析器寿命。
     * @param[in] source 当前源码编号。
     * @post 已读取第一个词法单元，作为解析器唯一的向前看单元。
     */
    RdParser(Lexer &lexer, AstFactory &factory, EmergencyFailure &failure, SourceId source);
    /**
     * @brief 解析完整文件并返回独占 AST。
     * @return 覆盖整个文件的程序节点；空文件也有有效节点且范围为零长度。
     * @throws FrontendFailure 词法或语法错误。
     * @throws HostFailure AST 高度或解析深度超限等受控宿主故障。
     */
    std::unique_ptr<AstProgram> parse_program();

  private:
    /**
     * @brief 解析递归入口深度上限。
     *
     * 合法程序的 AST 高度最多 kMaxAstHeight 层，嵌套每层约消耗 2–4 层解析递归；
     * 上限取 4096，使 AST 达到 1024 时不会先被解析器拒绝，同时仍在宿主栈耗尽前
     * 给出资源故障。测量构建可用编译定义覆盖。
     */
    static constexpr std::uint32_t kMaxDepth = MYB_PARSER_MAX_DEPTH;
    /**
     * @brief 在可递归入口进出时维护当前深度。
     * @pre 仅能在 RdParser 的成员函数内构造。
     * @post 成功构造后 depth_ 加一，析构时恢复。
     * @throws HostFailure 深度超过 kMaxDepth，故障为 Resource/Capacity。
     */
    class DepthGuard {
      public:
        explicit DepthGuard(RdParser &parser);
        ~DepthGuard();
        DepthGuard(const DepthGuard &) = delete;
        DepthGuard &operator=(const DepthGuard &) = delete;

      private:
        RdParser &parser_;
    };

    /** @brief 读取下一个词法单元覆盖当前向前看单元。 */
    void advance();
    /** @brief 判断当前向前看单元是否为指定类别。 */
    bool check(TokenKind kind) const noexcept;
    /**
     * @brief 当前向前看单元为指定类别时前进一次，否则不动。
     * @throws FrontendFailure 前进读取下一单元时发生词法错误。
     * @throws HostFailure 前进读取下一单元时发生受控宿主故障。
     */
    bool match(TokenKind kind);
    /** @brief 移出当前向前看单元并前进一次。 */
    Token take();
    /** @brief 要求当前向前看单元为指定类别，否则按当前位置失败；匹配后前进。 */
    void expect(TokenKind kind, std::string_view message);
    /** @brief 要求当前向前看单元为指定类别并移出；不匹配时按当前位置失败。 */
    Token expect_token(TokenKind kind, std::string_view message);
    /** @brief 以当前向前看单元范围和具体消息报告首个语法错误。 */
    [[noreturn]] void syntax_error(std::string_view message) const;
    /** @brief 合并两个范围，返回从 first 起点到 last 终点的节点范围。 */
    SourceSpan cover(SourceSpan first, SourceSpan last) const noexcept;

    /** @brief 解析一个顶层项目；声明只在此入口识别。 */
    std::unique_ptr<TopItem> parse_top_item();
    /** @brief 解析函数声明。 */
    std::unique_ptr<FunctionDecl> parse_function();
    /** @brief 解析结构声明。 */
    std::unique_ptr<StructDecl> parse_struct();
    /** @brief 解析 import 声明；路径必须是单个字符串字面量，节点范围到分号。 */
    std::unique_ptr<ImportDecl> parse_import();
    /** @brief 解析参数列表，空列表合法且不建节点。 */
    std::vector<Parameter> parse_parameters();
    /** @brief 解析结构字段声明序列，空序列合法且不建节点。 */
    std::vector<FieldDecl> parse_field_declarations();
    /** @brief 解析类型引用及可选可空标记。 */
    TypeRef parse_type_ref();
    /** @brief 解析花括号代码块，范围包含分隔符。 */
    std::unique_ptr<BlockStmt> parse_block();
    /** @brief 解析一条语句。 */
    std::unique_ptr<Stmt> parse_statement();
    /** @brief 解析 if 语句及其可选 else 分支。 */
    std::unique_ptr<IfStmt> parse_if();
    /** @brief 解析 else 分支；无 else 时返回空指针。 */
    std::unique_ptr<Stmt> parse_else_body();
    /** @brief 解析 do-while 语句；循环体必须是块，末尾分号强制。 */
    std::unique_ptr<DoWhileStmt> parse_do_while();
    /** @brief 解析完整表达式。 */
    std::unique_ptr<Expr> parse_expression();
    /** @brief 解析可省略的表达式；当前单元为冒号或右方括号时返回空指针。 */
    std::unique_ptr<Expr> parse_optional_expression();
    /** @brief 解析逻辑或层，左结合。 */
    std::unique_ptr<Expr> parse_logical_or();
    /** @brief 解析逻辑与层，左结合。 */
    std::unique_ptr<Expr> parse_logical_and();
    /** @brief 解析比较层，最多一个比较操作符。 */
    std::unique_ptr<Expr> parse_comparison();
    /** @brief 解析加减层，左结合。 */
    std::unique_ptr<Expr> parse_additive();
    /** @brief 解析乘除整除取余层，左结合。 */
    std::unique_ptr<Expr> parse_multiplicative();
    /** @brief 解析一元前缀层，右结合且低于后缀。 */
    std::unique_ptr<Expr> parse_unary();
    /** @brief 解析后缀字段访问、下标与切片链。 */
    std::unique_ptr<Expr> parse_postfix();
    /** @brief 解析基本表达式。 */
    std::unique_ptr<Expr> parse_primary();
    /**
     * @brief 解析逗号分隔的实参或数组元素，空列表合法且不建节点。
     * @param[in] close 列表结束单元类别，用于识别空列表；结束符本身由调用方消费。
     */
    std::vector<std::unique_ptr<Expr>> parse_arguments(TokenKind close);
    /** @brief 解析结构构造的字段初始化序列，空序列合法且不建节点。 */
    std::vector<FieldInit> parse_fields();

    Lexer &lexer_;
    AstFactory &factory_;
    EmergencyFailure &failure_;
    SourceId source_;
    Token current_{}; ///< 当前向前看词法单元。
    std::uint32_t depth_{}; ///< 当前递归入口深度。
};
} // namespace myb
