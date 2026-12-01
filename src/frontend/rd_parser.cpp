#include "frontend/rd_parser.hpp"
#include <optional>
#include <utility>
namespace myb {
namespace {
/** @brief 判断词法单元是否为比较操作符。 */
bool is_compare(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::Less:
    case TokenKind::LessEqual:
    case TokenKind::Greater:
    case TokenKind::GreaterEqual:
    case TokenKind::Equal:
    case TokenKind::NotEqual:
        return true;
    default:
        return false;
    }
}
/** @brief 把比较词法单元映射为比较种类；调用前须已确认属于比较操作符。 */
CompareOp compare_op(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::Less:
        return CompareOp::Less;
    case TokenKind::LessEqual:
        return CompareOp::LessEqual;
    case TokenKind::Greater:
        return CompareOp::Greater;
    case TokenKind::GreaterEqual:
        return CompareOp::GreaterEqual;
    case TokenKind::Equal:
        return CompareOp::Equal;
    default:
        return CompareOp::NotEqual;
    }
}
/** @brief 判断词法单元是否为普通或复合赋值符。 */
bool is_assign_operator(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::Assign:
    case TokenKind::PlusAssign:
    case TokenKind::MinusAssign:
    case TokenKind::StarAssign:
    case TokenKind::SlashAssign:
    case TokenKind::FloorDivideAssign:
    case TokenKind::PercentAssign:
        return true;
    default:
        return false;
    }
}
/**
 * @brief 把复合赋值词法单元映射为对应二元运算。
 * @return 普通赋值返回空值，其余返回 `=` 之前的算术运算。
 */
std::optional<BinaryOp> compound_operation(TokenKind kind) noexcept {
    switch (kind) {
    case TokenKind::PlusAssign:
        return BinaryOp::Add;
    case TokenKind::MinusAssign:
        return BinaryOp::Subtract;
    case TokenKind::StarAssign:
        return BinaryOp::Multiply;
    case TokenKind::SlashAssign:
        return BinaryOp::Divide;
    case TokenKind::FloorDivideAssign:
        return BinaryOp::FloorDivide;
    case TokenKind::PercentAssign:
        return BinaryOp::Modulo;
    default:
        return std::nullopt;
    }
}
} // namespace
RdParser::RdParser(Lexer &lexer, AstFactory &factory, EmergencyFailure &failure, SourceId source)
    : lexer_(lexer), factory_(factory), failure_(failure), source_(source) {
    // 构造即读取首个词法单元，之后始终只保留一个向前看单元。
    advance();
}
RdParser::DepthGuard::DepthGuard(RdParser &parser) : parser_(parser) {
    if (++parser_.depth_ > kMaxDepth) {
        // 构造失败时析构不会执行，先恢复计数再报告资源容量故障。
        --parser_.depth_;
        fail({parser_.failure_, parser_.current_.span}, FailureDomain::Resource,
             ReasonCode::Capacity, "parser nesting exceeds limit");
    }
}
RdParser::DepthGuard::~DepthGuard() {
    --parser_.depth_;
}
void RdParser::advance() {
    current_ = lexer_.next();
}
bool RdParser::check(TokenKind kind) const noexcept {
    return current_.kind == kind;
}
bool RdParser::match(TokenKind kind) {
    if (!check(kind))
        return false;
    // 匹配成功后读取下一词法单元；词法错误经此传播，因此本函数不声明 noexcept。
    advance();
    return true;
}
Token RdParser::take() {
    // 先移出当前单元再读取下一单元，调用方可在移动前取得节点范围。
    Token token = std::move(current_);
    advance();
    return token;
}
void RdParser::expect(TokenKind kind, std::string_view message) {
    if (!check(kind))
        syntax_error(message);
    advance();
}
Token RdParser::expect_token(TokenKind kind, std::string_view message) {
    if (!check(kind))
        syntax_error(message);
    return take();
}
void RdParser::syntax_error(std::string_view message) const {
    fail({failure_, current_.span}, FailureDomain::Frontend, ReasonCode::Syntax, message);
}
SourceSpan RdParser::cover(SourceSpan first, SourceSpan last) const noexcept {
    return SourceSpan{source_, first.begin, last.end};
}
std::unique_ptr<AstProgram> RdParser::parse_program() {
    std::vector<std::unique_ptr<TopItem>> items;
    while (!check(TokenKind::EndOfFile))
        items.push_back(parse_top_item());
    // 与旧文法一致：空 items 归约在源码起点，非空程序沿用该零点作为起点，
    // 因此前导 trivia 也落在程序节点范围内；末项终点决定范围终点。
    SourceSpan span{source_, 0, 0};
    if (!items.empty())
        span = SourceSpan{source_, 0, items.back()->span().end};
    return factory_.make<AstProgram>(span, std::move(items));
}
std::unique_ptr<TopItem> RdParser::parse_top_item() {
    // 只有文件顶层识别声明；其余情况按语句解析，块内声明由 parse_statement 拒绝。
    switch (current_.kind) {
    case TokenKind::Fn:
        return parse_function();
    case TokenKind::Struct:
        return parse_struct();
    case TokenKind::Import:
        return parse_import();
    default:
        return parse_statement();
    }
}
std::unique_ptr<FunctionDecl> RdParser::parse_function() {
    // 名称文本与名称位置先取出再转移所有权；节点范围从 fn 关键字到函数体右花括号。
    const Token keyword = expect_token(TokenKind::Fn, "expected 'fn'");
    Token name = expect_token(TokenKind::Identifier, "expected function name");
    const SourceSpan name_span = name.span;
    std::string name_text = std::move(name.text);
    expect(TokenKind::LParen, "expected '(' after function name");
    std::vector<Parameter> parameters = parse_parameters();
    expect(TokenKind::RParen, "expected ')' after parameter list");
    std::unique_ptr<BlockStmt> body = parse_block();
    const SourceSpan body_span = body->span();
    return factory_.make<FunctionDecl>(cover(keyword.span, body_span), std::move(name_text),
                                      name_span, std::move(parameters), std::move(body));
}
std::unique_ptr<StructDecl> RdParser::parse_struct() {
    // 字段记录按源码顺序保存；节点范围从 struct 关键字到右花括号。
    const Token keyword = expect_token(TokenKind::Struct, "expected 'struct'");
    Token name = expect_token(TokenKind::Identifier, "expected struct name");
    const SourceSpan name_span = name.span;
    std::string name_text = std::move(name.text);
    expect(TokenKind::LBrace, "expected '{' after struct name");
    std::vector<FieldDecl> fields = parse_field_declarations();
    const Token rbrace = expect_token(TokenKind::RBrace, "expected '}' after struct fields");
    return factory_.make<StructDecl>(cover(keyword.span, rbrace.span), std::move(name_text),
                                     name_span, std::move(fields));
}
std::unique_ptr<ImportDecl> RdParser::parse_import() {
    // 路径必须是单个非空字符串字面量；字符串 token 的文本已完成转义解码。
    // 节点范围覆盖 import 关键字到分号，路径位置取字符串字面量本身。
    const Token keyword = expect_token(TokenKind::Import, "expected 'import'");
    Token path = expect_token(TokenKind::String, "expected import path string");
    const SourceSpan path_span = path.span;
    std::string path_text = std::move(path.text);
    if (path_text.empty())
        fail({failure_, path_span}, FailureDomain::Frontend, ReasonCode::Syntax,
             "import path must not be empty");
    const Token semicolon =
        expect_token(TokenKind::Semicolon, "expected ';' after import path");
    return factory_.make<ImportDecl>(cover(keyword.span, semicolon.span), std::move(path_text),
                                     path_span);
}
std::vector<Parameter> RdParser::parse_parameters() {
    // 空参数列表合法；逗号后必须继续出现参数名，尾随逗号在右圆括号处按当前单元报错。
    std::vector<Parameter> parameters;
    if (check(TokenKind::RParen))
        return parameters;
    for (;;) {
        Token name = expect_token(TokenKind::Identifier, "expected parameter name");
        const SourceSpan name_span = name.span;
        parameters.push_back(Parameter{std::move(name.text), name_span});
        if (!match(TokenKind::Comma))
            break;
    }
    return parameters;
}
std::vector<FieldDecl> RdParser::parse_field_declarations() {
    // 字段以分号分隔，直到右花括号或 EOF；缺失右花括号由调用方在 expect 处报告，
    // 因此循环遇到 EOF 也先返回已解析字段。
    std::vector<FieldDecl> fields;
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile)) {
        Token name = expect_token(TokenKind::Identifier, "expected field name");
        const SourceSpan name_span = name.span;
        std::string field_name = std::move(name.text);
        expect(TokenKind::Colon, "expected ':' after field name");
        TypeRef type = parse_type_ref();
        expect(TokenKind::Semicolon, "expected ';' after field declaration");
        fields.push_back(FieldDecl{std::move(field_name), name_span, std::move(type)});
    }
    return fields;
}
TypeRef RdParser::parse_type_ref() {
    Token name = expect_token(TokenKind::Identifier, "expected type name");
    TypeRef type;
    type.name = std::move(name.text);
    type.nullable = false;
    type.span = name.span;
    if (check(TokenKind::Question)) {
        // 可空标记参与类型引用范围，但不单独形成节点。
        type.nullable = true;
        type.span.end = current_.span.end;
        advance();
    }
    return type;
}
std::unique_ptr<BlockStmt> RdParser::parse_block() {
    // 块体会递归包含语句，进入前限制解析深度；范围保留左花括号起点到右花括号终点。
    DepthGuard guard(*this);
    const Token lbrace = expect_token(TokenKind::LBrace, "expected '{'");
    std::vector<std::unique_ptr<Stmt>> statements;
    while (!check(TokenKind::RBrace) && !check(TokenKind::EndOfFile))
        statements.push_back(parse_statement());
    const Token rbrace = expect_token(TokenKind::RBrace, "expected '}'");
    return factory_.make<BlockStmt>(cover(lbrace.span, rbrace.span), std::move(statements));
}
std::unique_ptr<Stmt> RdParser::parse_statement() {
    DepthGuard guard(*this);
    switch (current_.kind) {
    case TokenKind::LBrace:
        return parse_block();
    case TokenKind::Let: {
        const Token keyword = expect_token(TokenKind::Let, "expected 'let'");
        Token name = expect_token(TokenKind::Identifier, "expected variable name after 'let'");
        const SourceSpan name_span = name.span;
        std::string name_text = std::move(name.text);
        std::unique_ptr<Expr> initializer;
        if (check(TokenKind::Assign)) {
            advance();
            initializer = parse_expression();
            // 初始化表达式后直接遇到第二个 '=' 时报告链式赋值，避免解析成两次声明。
            if (check(TokenKind::Assign))
                syntax_error("assignment cannot be chained");
        }
        const Token semicolon =
            expect_token(TokenKind::Semicolon, "expected ';' after variable declaration");
        return factory_.make<LetStmt>(cover(keyword.span, semicolon.span), std::move(name_text),
                                     name_span, std::move(initializer));
    }
    case TokenKind::If:
        return parse_if();
    case TokenKind::Do:
        return parse_do_while();
    case TokenKind::While: {
        const Token keyword = expect_token(TokenKind::While, "expected 'while'");
        expect(TokenKind::LParen, "expected '(' after 'while'");
        std::unique_ptr<Expr> condition = parse_expression();
        expect(TokenKind::RParen, "expected ')' after while condition");
        std::unique_ptr<BlockStmt> body = parse_block();
        const SourceSpan body_span = body->span();
        return factory_.make<WhileStmt>(cover(keyword.span, body_span), std::move(condition),
                                        std::move(body));
    }
    case TokenKind::For: {
        const Token keyword = expect_token(TokenKind::For, "expected 'for'");
        expect(TokenKind::LParen, "expected '(' after 'for'");
        expect(TokenKind::Let, "expected 'let' in for loop");
        Token name = expect_token(TokenKind::Identifier, "expected loop variable name");
        const SourceSpan name_span = name.span;
        std::string name_text = std::move(name.text);
        expect(TokenKind::In, "expected 'in' after loop variable");
        std::unique_ptr<Expr> source_expression = parse_expression();
        expect(TokenKind::RParen, "expected ')' after for loop header");
        std::unique_ptr<BlockStmt> body = parse_block();
        const SourceSpan body_span = body->span();
        return factory_.make<ForStmt>(cover(keyword.span, body_span), std::move(name_text),
                                      name_span, std::move(source_expression), std::move(body));
    }
    case TokenKind::Return: {
        const Token keyword = expect_token(TokenKind::Return, "expected 'return'");
        std::unique_ptr<Expr> value;
        if (!check(TokenKind::Semicolon))
            value = parse_expression();
        const Token semicolon = expect_token(TokenKind::Semicolon, "expected ';' after 'return'");
        return factory_.make<ReturnStmt>(cover(keyword.span, semicolon.span), std::move(value));
    }
    case TokenKind::Break: {
        const Token keyword = expect_token(TokenKind::Break, "expected 'break'");
        const Token semicolon = expect_token(TokenKind::Semicolon, "expected ';' after 'break'");
        return factory_.make<BreakStmt>(cover(keyword.span, semicolon.span));
    }
    case TokenKind::Continue: {
        const Token keyword = expect_token(TokenKind::Continue, "expected 'continue'");
        const Token semicolon = expect_token(TokenKind::Semicolon, "expected ';' after 'continue'");
        return factory_.make<ContinueStmt>(cover(keyword.span, semicolon.span));
    }
    case TokenKind::Fn:
    case TokenKind::Struct:
        // 声明只允许出现在顶层；块内遇到时在关键字处终止。
        syntax_error("functions and structs are only allowed at the top level");
    case TokenKind::Semicolon:
        syntax_error("empty statement is not allowed");
    case TokenKind::Else:
        syntax_error("'else' without matching 'if'");
    default:
        break;
    }
    std::unique_ptr<Expr> expression = parse_expression();
    const SourceSpan expression_span = expression->span();
    if (is_assign_operator(current_.kind)) {
        // 语句先解析表达式再判断赋值符；左侧目标合法性留给结构检查阶段。
        const Token assign = take();
        std::unique_ptr<Expr> value = parse_expression();
        // 右侧表达式后再次出现赋值符即为链式赋值，按当前 token 位置报错。
        if (is_assign_operator(current_.kind))
            syntax_error("assignment cannot be chained");
        const Token semicolon = expect_token(TokenKind::Semicolon, "expected ';' after assignment");
        return factory_.make<AssignStmt>(cover(expression_span, semicolon.span),
                                         std::move(expression), std::move(value), assign.span,
                                         compound_operation(assign.kind));
    }
    const Token semicolon = expect_token(TokenKind::Semicolon, "expected ';'");
    return factory_.make<ExprStmt>(cover(expression_span, semicolon.span), std::move(expression));
}
std::unique_ptr<IfStmt> RdParser::parse_if() {
    // 节点范围终点取 else 分支或 then 块末单元；嵌套 else-if 由 parse_else_body 递归返回。
    DepthGuard guard(*this);
    const Token keyword = expect_token(TokenKind::If, "expected 'if'");
    expect(TokenKind::LParen, "expected '(' after 'if'");
    std::unique_ptr<Expr> condition = parse_expression();
    expect(TokenKind::RParen, "expected ')' after if condition");
    std::unique_ptr<BlockStmt> then_body = parse_block();
    std::unique_ptr<Stmt> else_body = parse_else_body();
    SourceSpan end = else_body ? else_body->span() : then_body->span();
    return factory_.make<IfStmt>(cover(keyword.span, end), std::move(condition),
                                 std::move(then_body), std::move(else_body));
}
std::unique_ptr<Stmt> RdParser::parse_else_body() {
    // else-if 链会再次进入 parse_if，因此本入口也纳入深度保护。
    DepthGuard guard(*this);
    if (!check(TokenKind::Else))
        return nullptr;
    advance();
    if (check(TokenKind::If))
        return parse_if();
    if (check(TokenKind::LBrace))
        return parse_block();
    syntax_error("expected '{' or 'if' after 'else'");
}
std::unique_ptr<DoWhileStmt> RdParser::parse_do_while() {
    // 循环体必须是块；条件必须带括号；末尾分号属于语句范围。
    DepthGuard guard(*this);
    const Token keyword = expect_token(TokenKind::Do, "expected 'do'");
    std::unique_ptr<BlockStmt> body = parse_block();
    expect(TokenKind::While, "expected 'while' after do block");
    expect(TokenKind::LParen, "expected '(' after 'while'");
    std::unique_ptr<Expr> condition = parse_expression();
    expect(TokenKind::RParen, "expected ')' after do-while condition");
    const Token semicolon =
        expect_token(TokenKind::Semicolon, "expected ';' after do-while statement");
    return factory_.make<DoWhileStmt>(cover(keyword.span, semicolon.span), std::move(body),
                                      std::move(condition));
}
std::unique_ptr<Expr> RdParser::parse_expression() {
    // 表达式按优先级分层：|| → && → 比较（至多一个）→ 加减 → 乘除整除取余
    // → 一元 → 后缀 → primary；算术与逻辑层用循环折叠左结合，一元用递归实现右结合。
    DepthGuard guard(*this);
    return parse_logical_or();
}
std::unique_ptr<Expr> RdParser::parse_optional_expression() {
    if (check(TokenKind::Colon) || check(TokenKind::RBracket))
        return nullptr;
    return parse_expression();
}
std::unique_ptr<Expr> RdParser::parse_logical_or() {
    std::unique_ptr<Expr> left = parse_logical_and();
    while (check(TokenKind::OrOr)) {
        const Token operation = take();
        std::unique_ptr<Expr> right = parse_logical_and();
        const SourceSpan span = cover(left->span(), right->span());
        // 左结合链在循环中折叠，每步范围取左操作数起点到右操作数终点。
        left = factory_.make<LogicalExpr>(span, LogicalOp::Or, operation.span, std::move(left),
                                          std::move(right));
    }
    return left;
}
std::unique_ptr<Expr> RdParser::parse_logical_and() {
    std::unique_ptr<Expr> left = parse_comparison();
    while (check(TokenKind::AndAnd)) {
        const Token operation = take();
        std::unique_ptr<Expr> right = parse_comparison();
        const SourceSpan span = cover(left->span(), right->span());
        left = factory_.make<LogicalExpr>(span, LogicalOp::And, operation.span, std::move(left),
                                          std::move(right));
    }
    return left;
}
std::unique_ptr<Expr> RdParser::parse_comparison() {
    std::unique_ptr<Expr> left = parse_additive();
    if (!is_compare(current_.kind))
        return left;
    const Token operation = take();
    std::unique_ptr<Expr> right = parse_additive();
    const SourceSpan span = cover(left->span(), right->span());
    left = factory_.make<BinaryExpr>(span, ArithmeticOrCompare{compare_op(operation.kind)},
                                     operation.span, std::move(left), std::move(right));
    // 比较不可链式；第二个比较操作符处即为首个非法单元。
    if (is_compare(current_.kind))
        syntax_error("comparison operators cannot be chained");
    return left;
}
std::unique_ptr<Expr> RdParser::parse_additive() {
    std::unique_ptr<Expr> left = parse_multiplicative();
    while (check(TokenKind::Plus) || check(TokenKind::Minus)) {
        const Token operation = take();
        const BinaryOp kind =
            operation.kind == TokenKind::Plus ? BinaryOp::Add : BinaryOp::Subtract;
        std::unique_ptr<Expr> right = parse_multiplicative();
        const SourceSpan span = cover(left->span(), right->span());
        left = factory_.make<BinaryExpr>(span, ArithmeticOrCompare{kind}, operation.span,
                                         std::move(left), std::move(right));
    }
    return left;
}
std::unique_ptr<Expr> RdParser::parse_multiplicative() {
    std::unique_ptr<Expr> left = parse_unary();
    while (check(TokenKind::Star) || check(TokenKind::Slash) || check(TokenKind::FloorDivide) ||
           check(TokenKind::Percent)) {
        const Token operation = take();
        BinaryOp kind = BinaryOp::Multiply;
        switch (operation.kind) {
        case TokenKind::Slash:
            kind = BinaryOp::Divide;
            break;
        case TokenKind::FloorDivide:
            kind = BinaryOp::FloorDivide;
            break;
        case TokenKind::Percent:
            kind = BinaryOp::Modulo;
            break;
        default:
            break;
        }
        std::unique_ptr<Expr> right = parse_unary();
        const SourceSpan span = cover(left->span(), right->span());
        left = factory_.make<BinaryExpr>(span, ArithmeticOrCompare{kind}, operation.span,
                                         std::move(left), std::move(right));
    }
    return left;
}
std::unique_ptr<Expr> RdParser::parse_unary() {
    DepthGuard guard(*this);
    if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
        // 前缀自增自减在 unary 层解析，操作数右结合；目标可写性留给检查器。
        const Token operation = take();
        std::unique_ptr<Expr> target = parse_unary();
        const SourceSpan span = cover(operation.span, target->span());
        return factory_.make<IncrementExpr>(span, operation.kind == TokenKind::MinusMinus, true,
                                            operation.span, std::move(target));
    }
    if (check(TokenKind::Plus) || check(TokenKind::Minus) || check(TokenKind::Not)) {
        const Token operation = take();
        UnaryOp kind = UnaryOp::Plus;
        if (operation.kind == TokenKind::Minus)
            kind = UnaryOp::Minus;
        else if (operation.kind == TokenKind::Not)
            kind = UnaryOp::Not;
        // 递归解析操作数形成右结合；操作数起点即操作符之后的首个词法单元。
        std::unique_ptr<Expr> operand = parse_unary();
        const SourceSpan span = cover(operation.span, operand->span());
        return factory_.make<UnaryExpr>(span, kind, operation.span, std::move(operand));
    }
    return parse_postfix();
}
std::unique_ptr<Expr> RdParser::parse_postfix() {
    std::unique_ptr<Expr> expression = parse_primary();
    for (;;) {
        if (check(TokenKind::Dot)) {
            const Token access = take();
            Token name = expect_token(TokenKind::Identifier, "expected field name after '.'");
            const SourceSpan name_span = name.span;
            std::string name_text = std::move(name.text);
            const SourceSpan span = cover(expression->span(), name_span);
            expression = factory_.make<FieldExpr>(span, std::move(expression),
                                                  std::move(name_text), name_span, access.span);
        } else if (check(TokenKind::LBracket)) {
            const Token access = take();
            // 先解析可选起点：随后遇到冒号即为切片，否则必须是非空下标表达式。
            std::unique_ptr<Expr> first = parse_optional_expression();
            if (check(TokenKind::Colon)) {
                advance();
                std::unique_ptr<Expr> second = parse_optional_expression();
                const Token rbracket =
                    expect_token(TokenKind::RBracket, "expected ']' after slice");
                const SourceSpan span = cover(expression->span(), rbracket.span);
                // 省略的端点不建节点，由空指针表示。
                expression = factory_.make<SliceExpr>(span, std::move(expression),
                                                      std::move(first), std::move(second),
                                                      access.span);
            } else {
                if (!first)
                    syntax_error("expected index expression or ':'");
                const Token rbracket =
                    expect_token(TokenKind::RBracket, "expected ']' after index");
                const SourceSpan span = cover(expression->span(), rbracket.span);
                expression = factory_.make<IndexExpr>(span, std::move(expression),
                                                      std::move(first), access.span);
            }
        } else if (check(TokenKind::LParen)) {
            // 调用目标只能是名称；普通表达式或方法访问后接圆括号按语法错误处理。
            syntax_error("only a name can be called");
        } else if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
            // 后缀自增自减在 postfix 层解析；再次后缀时形成对不可写目标的嵌套节点。
            const Token operation = take();
            const SourceSpan span = cover(expression->span(), operation.span);
            expression = factory_.make<IncrementExpr>(span, operation.kind == TokenKind::MinusMinus,
                                                      false, operation.span, std::move(expression));
        } else {
            break;
        }
    }
    return expression;
}
std::unique_ptr<Expr> RdParser::parse_primary() {
    DepthGuard guard(*this);
    switch (current_.kind) {
    case TokenKind::Int: {
        Token token = take();
        const SourceSpan span = token.span;
        return factory_.make<IntExpr>(span, std::move(token.text));
    }
    case TokenKind::Float: {
        Token token = take();
        const SourceSpan span = token.span;
        return factory_.make<FloatExpr>(span, std::move(token.text));
    }
    case TokenKind::String: {
        Token token = take();
        const SourceSpan span = token.span;
        return factory_.make<StringExpr>(span, std::move(token.text));
    }
    case TokenKind::True:
    case TokenKind::False: {
        Token token = take();
        const SourceSpan span = token.span;
        return factory_.make<BoolExpr>(span, token.kind == TokenKind::True);
    }
    case TokenKind::Null: {
        const Token token = take();
        return factory_.make<NullExpr>(token.span);
    }
    case TokenKind::Identifier: {
        Token name = take();
        const SourceSpan name_span = name.span;
        std::string name_text = std::move(name.text);
        // 标识符后接 '(' 或 '{' 时分别按命名调用与命名构造处理，否则是名称引用。
        if (check(TokenKind::LParen)) {
            advance();
            std::vector<std::unique_ptr<Expr>> arguments = parse_arguments(TokenKind::RParen);
            const Token rparen =
                expect_token(TokenKind::RParen, "expected ')' after arguments");
            return factory_.make<CallExpr>(cover(name_span, rparen.span), std::move(name_text),
                                           name_span, std::move(arguments));
        }
        if (check(TokenKind::LBrace)) {
            advance();
            std::vector<FieldInit> fields = parse_fields();
            const Token rbrace = expect_token(TokenKind::RBrace, "expected '}' after fields");
            return factory_.make<ConstructExpr>(cover(name_span, rbrace.span),
                                                std::move(name_text), name_span,
                                                std::move(fields));
        }
        return factory_.make<NameExpr>(name_span, std::move(name_text), name_span);
    }
    case TokenKind::LParen: {
        const Token lparen = take();
        std::unique_ptr<Expr> inner = parse_expression();
        const Token rparen = expect_token(TokenKind::RParen, "expected ')' after expression");
        return factory_.make<GroupExpr>(cover(lparen.span, rparen.span), std::move(inner));
    }
    case TokenKind::LBracket: {
        const Token lbracket = take();
        std::vector<std::unique_ptr<Expr>> elements = parse_arguments(TokenKind::RBracket);
        const Token rbracket = expect_token(TokenKind::RBracket, "expected ']' after array elements");
        return factory_.make<ArrayExpr>(cover(lbracket.span, rbracket.span), std::move(elements));
    }
    default:
        syntax_error("expected expression");
    }
}
std::vector<std::unique_ptr<Expr>> RdParser::parse_arguments(TokenKind close) {
    // 空列表由结束符直接识别；尾随逗号不会被吞掉，下一轮在结束符处按表达式缺失报错。
    std::vector<std::unique_ptr<Expr>> arguments;
    if (check(close))
        return arguments;
    for (;;) {
        arguments.push_back(parse_expression());
        if (!match(TokenKind::Comma))
            break;
    }
    return arguments;
}
std::vector<FieldInit> RdParser::parse_fields() {
    // 空字段由右花括号直接识别；尾随逗号在下一轮要求字段名时按当前单元报错。
    std::vector<FieldInit> fields;
    if (check(TokenKind::RBrace))
        return fields;
    for (;;) {
        Token name = expect_token(TokenKind::Identifier, "expected field name");
        const SourceSpan name_span = name.span;
        std::string field_name = std::move(name.text);
        expect(TokenKind::Colon, "expected ':' after field name");
        std::unique_ptr<Expr> value = parse_expression();
        fields.emplace_back(std::move(field_name), name_span, std::move(value));
        if (!match(TokenKind::Comma))
            break;
    }
    return fields;
}
} // namespace myb
