// 手写词法分析器测试：词法单元流、位置、最长匹配、字符串解码与错误范围。
#include "frontend/lexer.hpp"
#include "test_hooks.hpp"
#include "test_support.hpp"
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
using namespace myb;

namespace {
/** @brief 期望的词法单元：类别、字节范围与交付文本。 */
struct ExpectedToken {
    TokenKind kind;
    std::uint64_t begin{};
    std::uint64_t end{};
    std::string text;
};
/** @brief 一份期望词素的源片段、类别与交付文本。 */
struct Lexeme {
    TokenKind kind;
    std::string_view source_text;
    std::string_view token_text;
};

/** @brief 把一段源码扫到 EOF，并收集全部词法单元。 */
std::vector<Token> scan_all(SourceId source, std::string_view bytes) {
    EmergencyFailure failure;
    Lexer lexer(bytes, source, failure);
    std::vector<Token> tokens;
    for (;;) {
        Token token = lexer.next();
        const bool last = token.kind == TokenKind::EndOfFile;
        tokens.push_back(std::move(token));
        if (last)
            return tokens;
    }
}

/** @brief 断言扫描结果与期望逐项相同，覆盖类别、来源、范围和文本。 */
void require_tokens(SourceId source, std::string_view bytes,
                    const std::vector<ExpectedToken> &expected) {
    const auto tokens = scan_all(source, bytes);
    REQUIRE(tokens.size() == expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        REQUIRE(tokens[index].kind == expected[index].kind);
        REQUIRE(tokens[index].span.source == source);
        REQUIRE(tokens[index].span.begin == expected[index].begin);
        REQUIRE(tokens[index].span.end == expected[index].end);
        REQUIRE(tokens[index].text == expected[index].text);
    }
}

/** @brief 只有源片段的词法单元：关键字与标点不交付文本。 */
Lexeme keyword(TokenKind kind, std::string_view text) {
    return {kind, text, {}};
}
/** @brief 只有源片段的词法单元：运算符与标点不交付文本。 */
Lexeme symbol(TokenKind kind, std::string_view text) {
    return {kind, text, {}};
}
/** @brief 原文即交付文本的词法单元：名称、整数与浮点。 */
Lexeme literal(TokenKind kind, std::string_view text) {
    return {kind, text, text};
}

/**
 * @brief 把词素表按单空格拼成源码并断言完整词法单元流。
 *
 * 范围由同一条拼接规则按源片段长度累加得到，避免手工错位。
 */
void require_spaced(SourceId source, const std::vector<Lexeme> &lexemes) {
    std::string bytes;
    std::vector<ExpectedToken> expected;
    std::uint64_t offset = 0;
    for (const auto &lexeme : lexemes) {
        if (!bytes.empty())
            bytes.push_back(' ');
        const auto length = static_cast<std::uint64_t>(lexeme.source_text.size());
        expected.push_back({lexeme.kind, offset, offset + length, std::string(lexeme.token_text)});
        offset += length + 1;
        bytes.append(lexeme.source_text);
    }
    if (!expected.empty())
        --offset;
    expected.push_back({TokenKind::EndOfFile, offset, offset, {}});
    require_tokens(source, bytes, expected);
}

/** @brief 词法失败的完整范围。 */
struct FailureExpectation {
    std::uint64_t begin{};
    std::uint64_t end{};
};
/** @brief 词法失败的字节范围与原因文本。 */
struct FailureMessageExpectation {
    std::uint64_t begin{};
    std::uint64_t end{};
    std::string message;
};

/**
 * @brief 扫描到首个词法错误并返回类别断言后的范围与原因文本。
 * @throws std::runtime_error 未产生词法错误。
 */
FailureMessageExpectation lexical_failure_message(SourceId source, std::string_view bytes) {
    EmergencyFailure failure;
    Lexer lexer(bytes, source, failure);
    try {
        for (;;) {
            if (lexer.next().kind == TokenKind::EndOfFile)
                break;
        }
    } catch (const FrontendFailure &frontend) {
        REQUIRE(frontend.header().domain == FailureDomain::Frontend);
        REQUIRE(frontend.header().reason == ReasonCode::Syntax);
        REQUIRE(frontend.header().span.has_value());
        REQUIRE(frontend.header().span->source == source);
        return {frontend.header().span->begin, frontend.header().span->end,
                std::string(frontend.message())};
    }
    throw std::runtime_error("expected a lexical failure");
}

/** @brief 扫描到首个词法错误并断言类别、原因与来源。 */
FailureExpectation lexical_failure(SourceId source, std::string_view bytes) {
    const auto failure = lexical_failure_message(source, bytes);
    return {failure.begin, failure.end};
}

/** @brief 断言给定源码在 begin..end 字节范围产生首错。 */
void require_failure(SourceId source, std::string_view bytes, std::uint64_t begin,
                     std::uint64_t end) {
    const auto failure = lexical_failure(source, bytes);
    REQUIRE(failure.begin == begin);
    REQUIRE(failure.end == end);
}

/** @brief 断言首错范围与原因文本完全一致。 */
void require_failure_message(SourceId source, std::string_view bytes, std::uint64_t begin,
                             std::uint64_t end, std::string_view message) {
    const auto failure = lexical_failure_message(source, bytes);
    REQUIRE(failure.begin == begin);
    REQUIRE(failure.end == end);
    REQUIRE(failure.message == std::string(message));
}

/** @brief 断言整段源码解码为一个字符串词法单元及其后的 EOF。 */
void require_decoded_string(SourceId source, const std::string &bytes,
                            const std::string &decoded) {
    const auto tokens = scan_all(source, bytes);
    const auto size = static_cast<std::uint64_t>(bytes.size());
    REQUIRE(tokens.size() == 2);
    REQUIRE(tokens[0].kind == TokenKind::String);
    REQUIRE(tokens[0].span.source == source);
    REQUIRE(tokens[0].span.begin == 0);
    REQUIRE(tokens[0].span.end == size);
    REQUIRE(tokens[0].text == decoded);
    REQUIRE(tokens[1].kind == TokenKind::EndOfFile);
    REQUIRE(tokens[1].span.begin == size);
    REQUIRE(tokens[1].span.end == size);
}
} // namespace

MYB_TEST(lexer_keyword_tokens) {
    require_spaced(1, {keyword(TokenKind::Let, "let"),
                       keyword(TokenKind::Fn, "fn"),
                       keyword(TokenKind::Struct, "struct"),
                       keyword(TokenKind::If, "if"),
                       keyword(TokenKind::Else, "else"),
                       keyword(TokenKind::While, "while"),
                       keyword(TokenKind::Do, "do"),
                       keyword(TokenKind::For, "for"),
                       keyword(TokenKind::In, "in"),
                       keyword(TokenKind::Return, "return"),
                       keyword(TokenKind::Break, "break"),
                       keyword(TokenKind::Continue, "continue"),
                       keyword(TokenKind::True, "true"),
                       keyword(TokenKind::False, "false"),
                       keyword(TokenKind::Null, "null")});
}

MYB_TEST(lexer_operator_tokens) {
    require_spaced(2, {symbol(TokenKind::Plus, "+"),
                       symbol(TokenKind::Minus, "-"),
                       symbol(TokenKind::Star, "*"),
                       symbol(TokenKind::Slash, "/"),
                       symbol(TokenKind::FloorDivide, "//"),
                       symbol(TokenKind::Percent, "%"),
                       symbol(TokenKind::PlusPlus, "++"),
                       symbol(TokenKind::MinusMinus, "--"),
                       symbol(TokenKind::Not, "!"),
                       symbol(TokenKind::Less, "<"),
                       symbol(TokenKind::LessEqual, "<="),
                       symbol(TokenKind::Greater, ">"),
                       symbol(TokenKind::GreaterEqual, ">="),
                       symbol(TokenKind::Equal, "=="),
                       symbol(TokenKind::NotEqual, "!="),
                       symbol(TokenKind::AndAnd, "&&"),
                       symbol(TokenKind::OrOr, "||"),
                       symbol(TokenKind::Assign, "="),
                       symbol(TokenKind::PlusAssign, "+="),
                       symbol(TokenKind::MinusAssign, "-="),
                       symbol(TokenKind::StarAssign, "*="),
                       symbol(TokenKind::SlashAssign, "/="),
                       symbol(TokenKind::FloorDivideAssign, "//="),
                       symbol(TokenKind::PercentAssign, "%="),
                       symbol(TokenKind::Dot, "."),
                       symbol(TokenKind::Colon, ":"),
                       symbol(TokenKind::Question, "?"),
                       symbol(TokenKind::LParen, "("),
                       symbol(TokenKind::RParen, ")"),
                       symbol(TokenKind::LBrace, "{"),
                       symbol(TokenKind::RBrace, "}"),
                       symbol(TokenKind::LBracket, "["),
                       symbol(TokenKind::RBracket, "]"),
                       symbol(TokenKind::Comma, ","),
                       symbol(TokenKind::Semicolon, ";")});
}

MYB_TEST(lexer_operator_longest_match) {
    require_tokens(3, "///",
                   {{TokenKind::FloorDivide, 0, 2, {}},
                    {TokenKind::Slash, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(4, "..",
                   {{TokenKind::Dot, 0, 1, {}},
                    {TokenKind::Dot, 1, 2, {}},
                    {TokenKind::EndOfFile, 2, 2, {}}});
    require_tokens(5, ".5",
                   {{TokenKind::Dot, 0, 1, {}},
                    {TokenKind::Int, 1, 2, "5"},
                    {TokenKind::EndOfFile, 2, 2, {}}});
    require_tokens(6, "/*",
                   {{TokenKind::Slash, 0, 1, {}},
                    {TokenKind::Star, 1, 2, {}},
                    {TokenKind::EndOfFile, 2, 2, {}}});
    require_tokens(7, "<==",
                   {{TokenKind::LessEqual, 0, 2, {}},
                    {TokenKind::Assign, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(8, "===",
                   {{TokenKind::Equal, 0, 2, {}},
                    {TokenKind::Assign, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(9, "!==",
                   {{TokenKind::NotEqual, 0, 2, {}},
                    {TokenKind::Assign, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(10, "><",
                   {{TokenKind::Greater, 0, 1, {}},
                    {TokenKind::Less, 1, 2, {}},
                    {TokenKind::EndOfFile, 2, 2, {}}});
    require_tokens(11, "::??",
                   {{TokenKind::Colon, 0, 1, {}},
                    {TokenKind::Colon, 1, 2, {}},
                    {TokenKind::Question, 2, 3, {}},
                    {TokenKind::Question, 3, 4, {}},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    // 复合赋值与自增自减按最长匹配整体识别，不再拆成两个单字符运算符。
    require_tokens(50, "//=",
                   {{TokenKind::FloorDivideAssign, 0, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(51, "//==",
                   {{TokenKind::FloorDivideAssign, 0, 3, {}},
                    {TokenKind::Assign, 3, 4, {}},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    require_tokens(52, "+++",
                   {{TokenKind::PlusPlus, 0, 2, {}},
                    {TokenKind::Plus, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(53, "----",
                   {{TokenKind::MinusMinus, 0, 2, {}},
                    {TokenKind::MinusMinus, 2, 4, {}},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    require_tokens(54, "++=",
                   {{TokenKind::PlusPlus, 0, 2, {}},
                    {TokenKind::Assign, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(55, "=+",
                   {{TokenKind::Assign, 0, 1, {}},
                    {TokenKind::Plus, 1, 2, {}},
                    {TokenKind::EndOfFile, 2, 2, {}}});
    require_tokens(56, "+=",
                   {{TokenKind::PlusAssign, 0, 2, {}},
                    {TokenKind::EndOfFile, 2, 2, {}}});
}

MYB_TEST(lexer_identifier_and_number_text) {
    require_spaced(12, {literal(TokenKind::Identifier, "foo"),
                        literal(TokenKind::Identifier, "_bar"),
                        literal(TokenKind::Identifier, "x1"),
                        literal(TokenKind::Identifier, "A9"),
                        literal(TokenKind::Int, "0"),
                        literal(TokenKind::Int, "007"),
                        literal(TokenKind::Int, "42"),
                        literal(TokenKind::Int, "9223372036854775808"),
                        literal(TokenKind::Float, "3.5"),
                        literal(TokenKind::Float, "1e5"),
                        literal(TokenKind::Float, "1E+5"),
                        literal(TokenKind::Float, "000.5E0")});
}

MYB_TEST(lexer_unicode_identifier_tokens) {
    // 中文、ASCII 混合、下划线与数字续接都作为单个名称交付 UTF-8 原文。
    require_spaced(60, {literal(TokenKind::Identifier, "\xE4\xB8\xAD\xE6\x96\x87"),
                        literal(TokenKind::Identifier, "\xE5\x8F\x98\xE9\x87\x8F_1"),
                        literal(TokenKind::Identifier, "\xE6\x95\xB0\xE6\x8D\xAE" "x"),
                        literal(TokenKind::Identifier, "\xF0\xA0\x80\x80"),
                        literal(TokenKind::Identifier, "\xE3\x80\x87"),
                        literal(TokenKind::Identifier, "\xE3\x80\x85")});
    // 关键字前缀不是关键字；名称从首个完整码点开始。
    require_tokens(61, "let\xE4\xB8\xAD",
                   {{TokenKind::Identifier, 0, 6, "let\xE4\xB8\xAD"},
                    {TokenKind::EndOfFile, 6, 6, {}}});
    require_tokens(61, "let \xE4\xB8\xAD\xE6\x96\x87",
                   {{TokenKind::Let, 0, 3, {}},
                    {TokenKind::Identifier, 4, 10, "\xE4\xB8\xAD\xE6\x96\x87"},
                    {TokenKind::EndOfFile, 10, 10, {}}});
}

MYB_TEST(lexer_unicode_identifier_bom) {
    const std::string bom = "\xEF\xBB\xBF";
    const std::string source = bom + "\xE4\xB8\xAD\xE6\x96\x87";
    require_tokens(62, source,
                   {{TokenKind::Identifier, 3, 9, "\xE4\xB8\xAD\xE6\x96\x87"},
                    {TokenKind::EndOfFile, 9, 9, {}}});
}

MYB_TEST(lexer_unicode_identifier_unique_compat) {
    // 12 个无规范分解的兼容区码位按普通标识符字符接受。
    const std::vector<std::string_view> accepted = {
        "\xEF\xA8\x8E", "\xEF\xA8\x8F", "\xEF\xA8\x91", "\xEF\xA8\x93", "\xEF\xA8\x94",
        "\xEF\xA8\x9F", "\xEF\xA8\xA1", "\xEF\xA8\xA3", "\xEF\xA8\xA4", "\xEF\xA8\xA7",
        "\xEF\xA8\xA8", "\xEF\xA8\xA9"};
    for (const auto text : accepted) {
        const auto size = static_cast<std::uint64_t>(text.size());
        require_tokens(63, text,
                       {{TokenKind::Identifier, 0, size, std::string(text)},
                        {TokenKind::EndOfFile, size, size, {}}});
    }
}

MYB_TEST(lexer_unicode_identifier_exclusions) {
    // E2：兼容汉字重复码位，原因文本带出对应统一码位。
    require_failure_message(
        64, "\xEF\xA4\x80", 0, 3,
        "U+F900 is a CJK compatibility ideograph, not a unified ideograph in Unicode; use U+8C48 instead");
    require_failure_message(
        64, "\xF0\xAF\xA0\x80", 0, 4,
        "U+2F800 is a CJK compatibility ideograph, not a unified ideograph in Unicode; use U+4E3D instead");
    require_failure_message(
        64, "\xE4\xB8\xAD\xEF\xA4\x80", 3, 6,
        "U+F900 is a CJK compatibility ideograph, not a unified ideograph in Unicode; use U+8C48 instead");
    // E1：变体选择符、连接符与其他不可见格式字符。
    require_failure_message(
        64, "\xE4\xB8\xAD\xEF\xB8\x8F", 3, 6,
        "U+FE0F is an invisible variation selector; it cannot be used in identifiers");
    require_failure_message(
        64, "a\xE1\xA0\x8B", 1, 4,
        "U+180B is an invisible variation selector; it cannot be used in identifiers");
    require_failure_message(
        64, "a\xE2\x80\x8D", 1, 4,
        "U+200D is an invisible join control; it cannot be used in identifiers");
    require_failure_message(
        64, "\xE3\x85\xA4", 0, 3,
        "U+3164 is an invisible format character; it cannot be used in identifiers");
    require_failure_message(
        64, "a\xCD\x8F", 1, 3,
        "U+034F is an invisible format character; it cannot be used in identifiers");
    require_failure_message(
        64, "\xE1\x85\x9F", 0, 3,
        "U+115F is an invisible format character; it cannot be used in identifiers");
    require_failure_message(
        64, "a\xE1\x9E\xB4", 1, 4,
        "U+17B4 is an invisible format character; it cannot be used in identifiers");
    require_failure_message(
        64, "\xEF\xBE\xA0", 0, 3,
        "U+FFA0 is an invisible format character; it cannot be used in identifiers");
    // 4 字节变体选择符覆盖完整码点；原因文本的码位排版以实现为准。
    require_failure(64, "a\xF3\xA0\x84\x80", 1, 5);
    // E3：全角 ASCII 按 cp-0xFEE0 提示 ASCII 目标。
    require_failure_message(64, "\xEF\xBC\xA1", 0, 3,
                            "U+FF21 is a fullwidth form; use U+0041 instead");
    require_failure_message(64, "x\xEF\xBC\x91", 1, 4,
                            "U+FF11 is a fullwidth form; use U+0031 instead");
    require_failure_message(64, "a\xEF\xBC\xBF", 1, 4,
                            "U+FF3F is a fullwidth form; use U+005F instead");
    require_failure_message(64, "\xEF\xBD\x8C\xEF\xBD\x85\xEF\xBD\x94", 0, 3,
                            "U+FF4C is a fullwidth form; use U+006C instead");
    // 其他非法源字符保持通用原因。
    require_failure_message(64, "\xF0\x9F\x98\x80", 0, 4, "invalid source character");
}

MYB_TEST(lexer_unicode_number_tail) {
    // 允许的标识符续接字符进入非法数字片段。
    require_failure_message(65, "12\xE4\xB8\xAD\xE6\x96\x87", 0, 8,
                            "invalid number token");
    // 排除字符不进入数字尾部：先交付整数，再在后续码点报 E2。
    require_failure_message(
        65, "12\xEF\xA4\x80", 2, 5,
        "U+F900 is a CJK compatibility ideograph, not a unified ideograph in Unicode; use U+8C48 instead");
}

MYB_TEST(lexer_unicode_excluded_in_strings_and_comments) {
    // D78 的排除只作用于标识符；字符串与注释中的这些码点仍是普通内容。
    const std::string string_source = "\"\xE4\xB8\xAD\xEF\xA4\x80\"";
    require_tokens(
        66, string_source,
        {{TokenKind::String, 0, 8, "\xE4\xB8\xAD\xEF\xA4\x80"},
         {TokenKind::EndOfFile, 8, 8, {}}});
    const std::string comment_source = "# \xEF\xA4\x80\xEF\xB8\x8F\nx";
    require_tokens(67, comment_source,
                   {{TokenKind::Identifier, 9, 10, "x"},
                    {TokenKind::EndOfFile, 10, 10, {}}});
}

MYB_TEST(lexer_string_decoding) {
    struct Case {
        std::string bytes;
        std::string decoded;
    };
    const std::vector<Case> cases = {
        {"\"\"", ""},
        {"''", ""},
        {"\"a\\nb\"", "a\nb"},
        {"\"a\\tb\\rc\"", "a\tb\rc"},
        {"\"a\\\\b\"", "a\\b"},
        {"\"a\\\"b\"", "a\"b"},
        {"\"a\\'b\"", "a'b"},
        {"'a\\\"b'", "a\"b"},
        {"'it\\'s'", "it's"},
        {"\"it's\"", "it's"},
        {"'say \"hi\"'", "say \"hi\""},
        {"\"\\u{0}\"", std::string("\0", 1)},
        {"\"\\u{000000}\"", std::string("\0", 1)},
        {"\"\\u{41}\"", "A"},
        {"\"\\u{4e2d}\"", "\xE4\xB8\xAD"},
        {"'\\u{4e2d}'", "\xE4\xB8\xAD"},
        {"\"\\u{1F600}\"", "\xF0\x9F\x98\x80"},
        {"'\\u{1F600}'", "\xF0\x9F\x98\x80"},
        {"'a\\\\b'", "a\\b"},
        {"\"A\\u{42}C\"", "ABC"},
        {"\"\\u{7F}\\u{80}\\u{7FF}\\u{800}\\u{FFFF}\"",
         "\x7F\xC2\x80\xDF\xBF\xE0\xA0\x80\xEF\xBF\xBF"},
        {"\"\\u{D7FF}\\u{E000}\"", "\xED\x9F\xBF\xEE\x80\x80"},
        {"\"\\u{10000}\\u{10FFFF}\"", "\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"},
        {"\"x\\n\\u{1F600}\\\\\"", "x\n\xF0\x9F\x98\x80\\"},
    };
    for (const auto &item : cases)
        require_decoded_string(13, item.bytes, item.decoded);
}

MYB_TEST(lexer_trivia_separators) {
    // 空格、Tab、LF、CRLF 与单独 CR 都只推进位置，不产生词法单元。
    const std::string source =
        std::string("  \t") + "1" + "\r\n" + "2" + "\r" + "3" + "\n" + "4";
    require_tokens(14, source,
                   {{TokenKind::Int, 3, 4, "1"},
                    {TokenKind::Int, 6, 7, "2"},
                    {TokenKind::Int, 8, 9, "3"},
                    {TokenKind::Int, 10, 11, "4"},
                    {TokenKind::EndOfFile, 11, 11, {}}});
}

MYB_TEST(lexer_mixed_trivia_spans) {
    const std::string bom = "\xEF\xBB\xBF";
    std::string source = bom;             // 开头 BOM：0..3
    source += " \t";                      // 空白：3..5
    source += "# line\r\n";               // 注释与 CRLF：5..13
    source += "let ";                     // 关键字：13..17
    source += "x";                        // 名称：17..18
    source += "=  ";                      // 赋值符：18..21
    source += "1.5e2";                    // 浮点：21..26
    source += ";\r";                      // 分号与单独 CR：26..28
    source += "y\n";                      // 名称与 LF：28..30
    require_tokens(15, source,
                   {{TokenKind::Let, 13, 16, {}},
                    {TokenKind::Identifier, 17, 18, "x"},
                    {TokenKind::Assign, 18, 19, {}},
                    {TokenKind::Float, 21, 26, "1.5e2"},
                    {TokenKind::Semicolon, 26, 27, {}},
                    {TokenKind::Identifier, 28, 29, "y"},
                    {TokenKind::EndOfFile, 30, 30, {}}});
}

MYB_TEST(lexer_comment_forms) {
    require_tokens(16, "#tail", {{TokenKind::EndOfFile, 5, 5, {}}});
    require_tokens(17, "#",
                   {{TokenKind::EndOfFile, 1, 1, {}}});
    require_tokens(18, "1#c",
                   {{TokenKind::Int, 0, 1, "1"},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(19, "#x\r\ny",
                   {{TokenKind::Identifier, 4, 5, "y"},
                    {TokenKind::EndOfFile, 5, 5, {}}});
    require_tokens(20, "# a\r b",
                   {{TokenKind::Identifier, 5, 6, "b"},
                    {TokenKind::EndOfFile, 6, 6, {}}});
}

MYB_TEST(lexer_bom_handling) {
    const std::string bom = "\xEF\xBB\xBF";
    // 只有开头 BOM 的源码在消费 BOM 后直接到达 EOF。
    require_tokens(21, bom, {{TokenKind::EndOfFile, 3, 3, {}}});
    // 开头 BOM 静默消费，随后位置从 3 开始。
    require_tokens(28, bom + "1",
                   {{TokenKind::Int, 3, 4, "1"},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    // 字符串内容的 BOM 是普通字节。
    const std::string in_string = "\"" + bom + "\"";
    require_tokens(22, in_string,
                   {{TokenKind::String, 0, 5, bom},
                    {TokenKind::EndOfFile, 5, 5, {}}});
    // 注释内的 BOM 是普通字节。
    const std::string in_comment = "#" + bom + "\n" + "1";
    require_tokens(23, in_comment,
                   {{TokenKind::Int, 5, 6, "1"},
                    {TokenKind::EndOfFile, 6, 6, {}}});
    // 非开头 BOM 覆盖完整三字节并报错；中文已是合法名称，改用 emoji 保持非法。
    require_failure(24, " " + bom + "1", 1, 4);
    require_failure(25, bom + bom, 3, 6);
    require_failure(26, "1;" + bom, 2, 5);
    require_failure(27, bom + "\xF0\x9F\x98\x80", 3, 7);
}

MYB_TEST(lexer_lexical_error_table) {
    struct Case {
        std::string text;
        std::uint64_t begin{};
        std::uint64_t end{};
    };
    const std::vector<Case> cases = {
        // 非法源字符：ASCII 单字节与 NUL。
        {"@", 0, 1},
        {"a@", 1, 2},
        {"&", 0, 1},
        {"|", 0, 1},
        {"\\", 0, 1},
        {"`", 0, 1},
        {"~", 0, 1},
        {"^", 0, 1},
        {std::string("\x7F"), 0, 1},
        {std::string("a\0b", 3), 1, 2},
        {std::string("\0x", 2), 0, 1},
        {std::string(";\0", 2), 1, 2},
        // 非法字节组合。
        {"&&&", 2, 3},
        {"|||", 2, 3},
    };
    for (const auto &item : cases)
        require_failure(28, item.text, item.begin, item.end);
}

MYB_TEST(lexer_number_longest_match) {
    require_tokens(29, "1.2e3;",
                   {{TokenKind::Float, 0, 5, "1.2e3"},
                    {TokenKind::Semicolon, 5, 6, {}},
                    {TokenKind::EndOfFile, 6, 6, {}}});
    require_tokens(30, "1e5;",
                   {{TokenKind::Float, 0, 3, "1e5"},
                    {TokenKind::Semicolon, 3, 4, {}},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    require_tokens(31, "1.2E+3",
                   {{TokenKind::Float, 0, 6, "1.2E+3"},
                    {TokenKind::EndOfFile, 6, 6, {}}});
    require_tokens(32, "42;",
                   {{TokenKind::Int, 0, 2, "42"},
                    {TokenKind::Semicolon, 2, 3, {}},
                    {TokenKind::EndOfFile, 3, 3, {}}});
    require_tokens(33, "000;",
                   {{TokenKind::Int, 0, 3, "000"},
                    {TokenKind::Semicolon, 3, 4, {}},
                    {TokenKind::EndOfFile, 4, 4, {}}});
    // 浮点与非法数字同长时浮点规则优先。
    require_tokens(34, "1.2",
                   {{TokenKind::Float, 0, 3, "1.2"},
                    {TokenKind::EndOfFile, 3, 3, {}}});
}

MYB_TEST(lexer_invalid_number_spans) {
    struct Case {
        std::string text;
        std::uint64_t begin{};
        std::uint64_t end{};
    };
    const std::vector<Case> cases = {
        {"1e", 0, 2},
        {"1e+", 0, 3},
        {"1e-", 0, 3},
        {"1.", 0, 2},
        {"1..2", 0, 4},
        {"1.2.3", 0, 5},
        {"12abc", 0, 5},
        {"0x12", 0, 4},
        {"1_000", 0, 5},
        {"1e5x", 0, 4},
        {"1.2e", 0, 4},
        {"1.2e+", 0, 5},
        {"1.e3", 0, 4},
        {"1.2e3.4", 0, 7},
        {"1.5e", 0, 4},
        {"1e0x", 0, 4},
        {"1.0.0e1", 0, 7},
        {"00.0.", 0, 5},
        {"1e+x", 0, 4},
        {"1.5x", 0, 4},
        {"1.2E5abc", 0, 8},
        {"x 1e", 2, 4},
        {"1;2e", 2, 4},
    };
    for (const auto &item : cases)
        require_failure(35, item.text, item.begin, item.end);
}

MYB_TEST(lexer_string_error_table) {
    struct Case {
        std::string text;
        std::uint64_t begin{};
        std::uint64_t end{};
    };
    const std::vector<Case> cases = {
        // 非法转义覆盖反斜杠与后一字符。
        {"\"\\q\"", 1, 3},
        {"\"\\0\"", 1, 3},
        {"\"a\\ b\"", 2, 4},
        {"\"\\\r\"", 1, 3},
        {"\"\\\n\"", 1, 3},
        // 未闭合字符串覆盖开引号到源码末尾。
        {"\"abc", 0, 4},
        {"'abc", 0, 4},
        {"\"", 0, 1},
        {"\"\\\"abc", 0, 6},
        // 末尾孤立反斜杠覆盖 1 字节。
        {"\"abc\\", 4, 5},
        {"\"\\", 1, 2},
        // 跨源码换行：CRLF 覆盖 2 字节，单独 CR/LF 覆盖 1 字节。
        {"\"ab\ncd\"", 3, 4},
        {"\"ab\r\ncd\"", 3, 5},
        {"\"ab\rcd\"", 3, 4},
        // 非标量 Unicode 转义覆盖完整转义片段。
        {"\"\\u{D800}\"", 1, 9},
        {"\"\\u{DFFF}\"", 1, 9},
        {"\"\\u{110000}\"", 1, 11},
        {"\"\\u{FFFFFF}\"", 1, 11},
        // 形状不合法的 Unicode 转义退化为 2 字节非法转义。
        {"\"\\u{}\"", 1, 3},
        {"\"\\u{1234567}\"", 1, 3},
        {"\"\\u{12x}\"", 1, 3},
        {"\"\\uX\"", 1, 3},
        {"\"\\u\"", 1, 3},
    };
    for (const auto &item : cases)
        require_failure(36, item.text, item.begin, item.end);
}

MYB_TEST(lexer_non_ascii_and_nul_spans) {
    // 已允许的 Unicode 名称字符见 lexer_unicode_identifier_*；这里保留仍非法的 emoji 与 NUL。
    struct Case {
        std::string text;
        std::uint64_t begin{};
        std::uint64_t end{};
    };
    const std::vector<Case> cases = {
        // 非 ASCII 且不属于标识符的码点按完整码点覆盖。
        {"\xF0\x9F\x98\x80", 0, 4},
        {"a\xF0\x9F\x98\x80", 1, 5},
        {"1 \xF0\x9F\x98\x80", 2, 6},
        // NUL 是单字节非法源字符。
        {std::string("a\0b", 3), 1, 2},
        {std::string("1;\0print", 8), 2, 3},
    };
    for (const auto &item : cases)
        require_failure(37, item.text, item.begin, item.end);
}

MYB_TEST(lexer_eof_repeated_calls) {
    {
        EmergencyFailure failure;
        Lexer lexer(std::string_view{}, 38, failure);
        for (int attempt = 0; attempt < 3; ++attempt) {
            const Token token = lexer.next();
            REQUIRE(token.kind == TokenKind::EndOfFile);
            REQUIRE(token.span.source == 38);
            REQUIRE(token.span.begin == 0);
            REQUIRE(token.span.end == 0);
            REQUIRE(token.text.empty());
        }
    }
    {
        const std::string source = "1";
        EmergencyFailure failure;
        Lexer lexer(source, 39, failure);
        const Token number = lexer.next();
        REQUIRE(number.kind == TokenKind::Int);
        for (int attempt = 0; attempt < 2; ++attempt) {
            const Token token = lexer.next();
            REQUIRE(token.kind == TokenKind::EndOfFile);
            REQUIRE(token.span.begin == 1);
            REQUIRE(token.span.end == 1);
        }
    }
    {
        const std::string source = " \t\r\n#x";
        EmergencyFailure failure;
        Lexer lexer(source, 40, failure);
        const Token token = lexer.next();
        REQUIRE(token.kind == TokenKind::EndOfFile);
        REQUIRE(token.span.begin == source.size());
        REQUIRE(token.span.end == source.size());
    }
}

MYB_TEST(lexer_independent_instances) {
    const std::string first_source = "1 + 2";
    const std::string second_source = "a b";
    EmergencyFailure first_failure, second_failure;
    Lexer first(first_source, 41, first_failure);
    Lexer second(second_source, 42, second_failure);
    // 两个分析器交错前进，各自维护位置。
    const Token first_number = first.next();
    const Token second_name = second.next();
    REQUIRE(first_number.kind == TokenKind::Int);
    REQUIRE(first_number.span.begin == 0);
    REQUIRE(second_name.kind == TokenKind::Identifier);
    REQUIRE(second_name.span.begin == 0);
    REQUIRE(first.next().kind == TokenKind::Plus);
    REQUIRE(second.next().kind == TokenKind::Identifier);
    REQUIRE(second.next().kind == TokenKind::EndOfFile);
    REQUIRE(first.next().kind == TokenKind::Int);
    REQUIRE(first.next().kind == TokenKind::EndOfFile);
    // 一个分析器失败不影响其他分析器，也不影响同源的新分析器。
    EmergencyFailure bad_failure;
    Lexer bad("@", 43, bad_failure);
    try {
        static_cast<void>(bad.next());
        REQUIRE(false);
    } catch (const FrontendFailure &frontend) {
        REQUIRE(frontend.header().domain == FailureDomain::Frontend);
    }
    EmergencyFailure fresh_failure;
    Lexer fresh(second_source, 44, fresh_failure);
    const Token fresh_name = fresh.next();
    REQUIRE(fresh_name.kind == TokenKind::Identifier);
    REQUIRE(fresh_name.text == "a");
    // 同源重复扫描得到相同词法单元流。
    const auto repeated = scan_all(45, first_source);
    const auto baseline = scan_all(46, first_source);
    REQUIRE(repeated.size() == baseline.size());
    for (std::size_t index = 0; index < repeated.size(); ++index) {
        REQUIRE(repeated[index].kind == baseline[index].kind);
        REQUIRE(repeated[index].span.begin == baseline[index].span.begin);
        REQUIRE(repeated[index].span.end == baseline[index].span.end);
        REQUIRE(repeated[index].text == baseline[index].text);
    }
}

MYB_TEST(lexer_allocation_failure) {
    // 数字词法单元的文本分配失败转换为 Resource/Allocation。
    {
        const std::string source = "1 + 2;";
        EmergencyFailure failure;
        Lexer lexer(source, 47, failure);
        TestHooks::fail_next(FaultPoint::FrontendAllocation);
        try {
            static_cast<void>(lexer.next());
            REQUIRE(false);
        } catch (const HostFailure &host) {
            REQUIRE(host.header().domain == FailureDomain::Resource);
            REQUIRE(host.header().reason == ReasonCode::Allocation);
            REQUIRE(host.header().span.has_value());
            REQUIRE(host.header().span->begin == 0);
            REQUIRE(host.header().span->end == 1);
        }
        TestHooks::clear_fault();
        // 注入只命中一次，清除后同源新扫描不受影响。
        EmergencyFailure fresh_failure;
        Lexer fresh(source, 48, fresh_failure);
        const Token token = fresh.next();
        REQUIRE(token.kind == TokenKind::Int);
        REQUIRE(token.text == "1");
    }
    // 关键字与标点同样在载荷分配前命中注入点。
    for (const auto &source : {std::string("let"), std::string(";"), std::string("\"x\"")}) {
        EmergencyFailure failure;
        Lexer lexer(source, 49, failure);
        TestHooks::fail_next(FaultPoint::FrontendAllocation);
        try {
            static_cast<void>(lexer.next());
            REQUIRE(false);
        } catch (const HostFailure &host) {
            REQUIRE(host.header().domain == FailureDomain::Resource);
            REQUIRE(host.header().reason == ReasonCode::Allocation);
            REQUIRE(host.header().span.has_value());
            REQUIRE(host.header().span->source == 49);
            REQUIRE(host.header().span->begin == 0);
            REQUIRE(host.header().span->end == source.size());
        }
        TestHooks::clear_fault();
    }
    TestHooks::clear_fault();
}
