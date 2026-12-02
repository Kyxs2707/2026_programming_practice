#include "frontend/lexer.hpp"
#include "frontend/unicode_id.hpp"
#include "source/utf8.hpp"
#include <algorithm>
#include <cstdio>
#include <new>
#include <string>
#ifdef MYB_TEST_HOOKS
#include "test_hooks.hpp"
#endif
namespace myb {
namespace {
/** @brief 关键字表项；全部关键字先于名称规则识别。 */
struct KeywordEntry {
    std::string_view text;
    TokenKind kind;
};
constexpr KeywordEntry keywords[] = {
    {"break", TokenKind::Break},   {"continue", TokenKind::Continue},
    {"do", TokenKind::Do},         {"else", TokenKind::Else},
    {"false", TokenKind::False},   {"fn", TokenKind::Fn},
    {"for", TokenKind::For},       {"if", TokenKind::If},
    {"import", TokenKind::Import}, {"in", TokenKind::In},
    {"let", TokenKind::Let},
    {"null", TokenKind::Null},     {"return", TokenKind::Return},
    {"struct", TokenKind::Struct}, {"true", TokenKind::True},
    {"while", TokenKind::While},
};
bool is_digit(unsigned char c) noexcept {
    return c >= '0' && c <= '9';
}
/** @brief 判断 ASCII 字节能否作为标识符首字符。 */
bool is_ascii_identifier_start(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}
/** @brief 判断 ASCII 字节能否作为标识符后续字符。 */
bool is_ascii_identifier_continue(unsigned char c) noexcept {
    return is_ascii_identifier_start(c) || is_digit(c);
}
bool is_hex_digit(unsigned char c) noexcept {
    return is_digit(c) || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}
/** @brief 把已确认的十六进制字符转为数值。 */
std::uint32_t hex_digit_value(unsigned char c) noexcept {
    if (c <= '9')
        return static_cast<std::uint32_t>(c - '0');
    if (c <= 'F')
        return static_cast<std::uint32_t>(c - 'A' + 10);
    return static_cast<std::uint32_t>(c - 'a' + 10);
}
/** @brief 判断反斜杠后的字节是否属于简单转义集合 \\ \" \' n r t。 */
bool is_simple_escape(unsigned char c) noexcept {
    return c == '\\' || c == '"' || c == '\'' || c == 'n' || c == 'r' || c == 't';
}
/** @brief 返回简单转义对应的字节；调用前已确认属于该集合。 */
char simple_escape_value(unsigned char c) noexcept {
    switch (c) {
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    default:
        return static_cast<char>(c);
    }
}
/**
 * @brief 由 UTF-8 前导字节推算完整码点宽度。
 *
 * 源码已由 SourceManager 验证编码；非法前导字节按单字节处理，与逐字节
 * 兜底规则一致。
 */
std::size_t utf8_sequence_size(unsigned char lead) noexcept {
    if (lead < 0x80)
        return 1;
    if (lead >= 0xC2 && lead <= 0xDF)
        return 2;
    if (lead >= 0xE0 && lead <= 0xEF)
        return 3;
    if (lead >= 0xF0 && lead <= 0xF4)
        return 4;
    return 1;
}
/** @brief 返回从 position 开始的标识符首字符宽度；不是合法首字符时返回 0。 */
std::size_t identifier_start_width(std::string_view bytes, std::size_t position) noexcept {
    const unsigned char lead = static_cast<unsigned char>(bytes[position]);
    if (lead < 0x80)
        return is_ascii_identifier_start(lead) ? 1 : 0;
    const auto decoded = utf8::decode_one(bytes, position);
    if (!decoded || !unicode_id::is_identifier_start(decoded->value))
        return 0;
    return decoded->width;
}
/** @brief 返回从 position 开始的标识符续接字符宽度；不是合法续接时返回 0。 */
std::size_t identifier_continue_width(std::string_view bytes, std::size_t position) noexcept {
    const unsigned char lead = static_cast<unsigned char>(bytes[position]);
    if (lead < 0x80)
        return is_ascii_identifier_continue(lead) ? 1 : 0;
    const auto decoded = utf8::decode_one(bytes, position);
    if (!decoded || !unicode_id::is_identifier_continue(decoded->value))
        return 0;
    return decoded->width;
}
/** @brief 返回数字后缀字符宽度：点或合法标识符续接码点；不是时返回 0。 */
std::size_t number_tail_width(std::string_view bytes, std::size_t position) noexcept {
    if (bytes[position] == '.')
        return 1;
    return identifier_continue_width(bytes, position);
}
/** @brief 生成 D78 排除字符的专用诊断原因文本。 */
std::string exclusion_message(std::uint32_t code_point,
                              const unicode_id::ExclusionInfo &info) {
    char buffer[160];
    switch (info.kind) {
    case unicode_id::ExclusionKind::CompatibilityIdeograph:
        std::snprintf(buffer, sizeof buffer,
                      "U+%04X is a CJK compatibility ideograph, not a unified ideograph in "
                      "Unicode; use U+%04X instead",
                      static_cast<unsigned>(code_point), static_cast<unsigned>(info.replacement));
        break;
    case unicode_id::ExclusionKind::VariationSelector:
        std::snprintf(buffer, sizeof buffer,
                      "U+%04X is an invisible variation selector; it cannot be used in "
                      "identifiers",
                      static_cast<unsigned>(code_point));
        break;
    case unicode_id::ExclusionKind::JoinControl:
        std::snprintf(
            buffer, sizeof buffer,
            "U+%04X is an invisible join control; it cannot be used in identifiers",
            static_cast<unsigned>(code_point));
        break;
    case unicode_id::ExclusionKind::FormatCharacter:
        std::snprintf(
            buffer, sizeof buffer,
            "U+%04X is an invisible format character; it cannot be used in identifiers",
            static_cast<unsigned>(code_point));
        break;
    case unicode_id::ExclusionKind::FullwidthForm:
        std::snprintf(buffer, sizeof buffer,
                      "U+%04X is a fullwidth form; use U+%04X instead",
                      static_cast<unsigned>(code_point), static_cast<unsigned>(info.replacement));
        break;
    default:
        std::snprintf(buffer, sizeof buffer, "invalid source character");
        break;
    }
    return std::string(buffer);
}
/** @brief 按标量值追加最短 UTF-8 编码；值必须已通过标量检查。 */
void append_code_point(std::string &target, std::uint32_t cp) {
    if (cp < 0x80) {
        target.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        target.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        target.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        target.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        target.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        target.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        target.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        target.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        target.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        target.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}
/** @brief 单字符运算符与标点映射；未列入的字节返回空值。 */
std::optional<TokenKind> one_byte_operator(unsigned char c) noexcept {
    switch (c) {
    case '+':
        return TokenKind::Plus;
    case '-':
        return TokenKind::Minus;
    case '*':
        return TokenKind::Star;
    case '/':
        return TokenKind::Slash;
    case '%':
        return TokenKind::Percent;
    case '!':
        return TokenKind::Not;
    case '<':
        return TokenKind::Less;
    case '>':
        return TokenKind::Greater;
    case '=':
        return TokenKind::Assign;
    case '.':
        return TokenKind::Dot;
    case ':':
        return TokenKind::Colon;
    case '?':
        return TokenKind::Question;
    case '(':
        return TokenKind::LParen;
    case ')':
        return TokenKind::RParen;
    case '{':
        return TokenKind::LBrace;
    case '}':
        return TokenKind::RBrace;
    case '[':
        return TokenKind::LBracket;
    case ']':
        return TokenKind::RBracket;
    case ',':
        return TokenKind::Comma;
    case ';':
        return TokenKind::Semicolon;
    default:
        return std::nullopt;
    }
}
/** @brief 双字符运算符映射；调用前已排除三字节复合赋值。 */
std::optional<TokenKind> two_byte_operator(unsigned char first, unsigned char second) noexcept {
    if (first == '<' && second == '=')
        return TokenKind::LessEqual;
    if (first == '>' && second == '=')
        return TokenKind::GreaterEqual;
    if (first == '=' && second == '=')
        return TokenKind::Equal;
    if (first == '!' && second == '=')
        return TokenKind::NotEqual;
    if (first == '&' && second == '&')
        return TokenKind::AndAnd;
    if (first == '|' && second == '|')
        return TokenKind::OrOr;
    if (first == '/' && second == '/')
        return TokenKind::FloorDivide;
    if (first == '+' && second == '+')
        return TokenKind::PlusPlus;
    if (first == '-' && second == '-')
        return TokenKind::MinusMinus;
    if (second == '=') {
        // 复合赋值与单字符算术共享首字节，统一按第二字节 '=' 识别。
        switch (first) {
        case '+':
            return TokenKind::PlusAssign;
        case '-':
            return TokenKind::MinusAssign;
        case '*':
            return TokenKind::StarAssign;
        case '/':
            return TokenKind::SlashAssign;
        case '%':
            return TokenKind::PercentAssign;
        default:
            break;
        }
    }
    return std::nullopt;
}
} // namespace

Lexer::Lexer(std::string_view bytes, SourceId source, EmergencyFailure &failure)
    : bytes_(bytes), source_(source), failure_(failure) {}
Token Lexer::make_token(TokenKind kind, SourceSpan token_span, std::string_view text) {
    try {
        // 负载分配前命中注入点；钩子抛出的分配失败与真实失败走同一转换路径。
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::FrontendAllocation);
#endif
        return Token{kind, token_span, std::string(text)};
    } catch (const std::bad_alloc &) {
        fail({failure_, token_span}, FailureDomain::Resource, ReasonCode::Allocation,
             "lexer token text allocation failed");
    }
}
[[noreturn]] void Lexer::lexical_error(std::size_t begin, std::size_t end,
                                       std::string_view message) {
    fail({failure_, span(begin, end)}, FailureDomain::Frontend, ReasonCode::Syntax, message);
}
Token Lexer::end_of_file() const {
    const auto end = static_cast<std::uint64_t>(bytes_.size());
    return Token{TokenKind::EndOfFile, SourceSpan{source_, end, end}, {}};
}
SourceSpan Lexer::span(std::size_t begin, std::size_t end) const {
    return SourceSpan{source_, static_cast<std::uint64_t>(begin),
                      static_cast<std::uint64_t>(end)};
}
void Lexer::skip_trivia() {
    for (;;) {
        if (pos_ >= bytes_.size())
            return;
        const unsigned char current = static_cast<unsigned char>(bytes_[pos_]);
        if (current == ' ' || current == '\t' || current == '\r' || current == '\n') {
            ++pos_;
            continue;
        }
        if (current == '#') {
            // 注释延伸到行尾但不含换行；换行由下一轮空白跳过。
            ++pos_;
            while (pos_ < bytes_.size() && bytes_[pos_] != '\r' && bytes_[pos_] != '\n')
                ++pos_;
            continue;
        }
        if (current == 0xEF && bytes_.size() - pos_ >= 3 &&
            static_cast<unsigned char>(bytes_[pos_ + 1]) == 0xBB &&
            static_cast<unsigned char>(bytes_[pos_ + 2]) == 0xBF) {
            if (pos_ != 0)
                lexical_error(pos_, pos_ + 3, "unexpected BOM");
            pos_ += 3;
            continue;
        }
        return;
    }
}
Token Lexer::scan_identifier() {
    // 逐码点扫描标识符；整段字节相等才命中 ASCII 关键字表，
    // letter、truex 等前缀相同的名称仍按标识符交付。
    const std::size_t begin = pos_;
    pos_ += identifier_start_width(bytes_, pos_);
    while (pos_ < bytes_.size()) {
        const std::size_t width = identifier_continue_width(bytes_, pos_);
        if (width == 0)
            break;
        pos_ += width;
    }
    const std::string_view text = bytes_.substr(begin, pos_ - begin);
    for (const auto &keyword : keywords)
        if (keyword.text == text)
            return make_token(keyword.kind, span(begin, pos_), {});
    return make_token(TokenKind::Identifier, span(begin, pos_), text);
}
Token Lexer::scan_number() {
    // 复刻旧词法规则的四路最长匹配：合法浮点、整数、两条非法数字规则；
    // 非法片段只报告完整范围，不在词法阶段折叠数值。
    const std::size_t begin = pos_;
    const std::size_t size = bytes_.size();
    const auto digits_from = [this, size](std::size_t at) {
        while (at < size && is_digit(static_cast<unsigned char>(bytes_[at])))
            ++at;
        return at;
    };
    const std::size_t integer_end = digits_from(begin);
    const std::size_t integer_length = integer_end - begin;
    // 指数要求 e/E、可选正负号与至少一位数字；未匹配时返回原起点。
    const auto exponent_end = [&](std::size_t at) {
        if (at >= size || (bytes_[at] != 'e' && bytes_[at] != 'E'))
            return at;
        std::size_t cursor = at + 1;
        if (cursor < size && (bytes_[cursor] == '+' || bytes_[cursor] == '-'))
            ++cursor;
        const std::size_t digits = digits_from(cursor);
        return digits > cursor ? digits : at;
    };
    // 合法浮点: DIGIT+.DIGIT+ 可选指数, 或 DIGIT+EXP。
    std::size_t float_length = 0;
    if (integer_end + 1 < size && bytes_[integer_end] == '.' &&
        is_digit(static_cast<unsigned char>(bytes_[integer_end + 1]))) {
        float_length = exponent_end(digits_from(integer_end + 1)) - begin;
    }
    const std::size_t integer_exponent_end = exponent_end(integer_end);
    if (integer_exponent_end > integer_end)
        float_length = std::max(float_length, integer_exponent_end - begin);
    // 非法数字: DIGIT+[A-Za-z_0-9.]* 或 DIGIT+(\.DIGIT*)?[eE][+-]?[A-Za-z_0-9.]*。
    std::size_t plain_end = integer_end;
    while (plain_end < size) {
        const std::size_t width = number_tail_width(bytes_, plain_end);
        if (width == 0)
            break;
        plain_end += width;
    }
    std::size_t invalid_length = plain_end - begin;
    std::size_t exponent_body = integer_end;
    if (exponent_body < size && bytes_[exponent_body] == '.')
        exponent_body = digits_from(exponent_body + 1);
    if (exponent_body < size &&
        (bytes_[exponent_body] == 'e' || bytes_[exponent_body] == 'E')) {
        std::size_t cursor = exponent_body + 1;
        if (cursor < size && (bytes_[cursor] == '+' || bytes_[cursor] == '-'))
            ++cursor;
        while (cursor < size) {
            const std::size_t width = number_tail_width(bytes_, cursor);
            if (width == 0)
                break;
            cursor += width;
        }
        invalid_length = std::max(invalid_length, cursor - begin);
    }
    // 同长度时按浮点、整数、非法数字的先后顺序裁决。
    if (float_length >= integer_length && float_length >= invalid_length) {
        pos_ = begin + float_length;
        return make_token(TokenKind::Float, span(begin, pos_),
                          bytes_.substr(begin, float_length));
    }
    if (integer_length >= invalid_length) {
        // 整数保留原文，超出 INT64_MAX 的正幅值由检查器判定，词法阶段不拒绝。
        pos_ = begin + integer_length;
        return make_token(TokenKind::Int, span(begin, pos_),
                          bytes_.substr(begin, integer_length));
    }
    lexical_error(begin, begin + invalid_length, "invalid number token");
}
Token Lexer::scan_string(char quote) {
    // 等价于旧词法规则的单/双引号状态：普通片段整段复制，转义在词法阶段解码。
    // 字符串内的 BOM、NUL 与另一侧引号都按普通字节处理；换行与 EOF 直接报错。
    const std::size_t begin = pos_;
    ++pos_;
    std::string decoded;
    try {
        for (;;) {
            if (pos_ >= bytes_.size())
                lexical_error(begin, bytes_.size(), "unterminated string");
            const unsigned char current = static_cast<unsigned char>(bytes_[pos_]);
            if (current == static_cast<unsigned char>(quote)) {
                ++pos_;
                return make_token(TokenKind::String, span(begin, pos_), decoded);
            }
            if (current == '\\') {
                const std::size_t escape_begin = pos_;
                // 形状合法的 Unicode 转义整段解码；标量上界与代理区在此一次检查。
                if (pos_ + 2 < bytes_.size() && bytes_[pos_ + 1] == 'u' &&
                    bytes_[pos_ + 2] == '{') {
                    std::size_t hex_end = pos_ + 3;
                    std::size_t hex_count = 0;
                    while (hex_end < bytes_.size() && hex_count < 6 &&
                           is_hex_digit(static_cast<unsigned char>(bytes_[hex_end]))) {
                        ++hex_end;
                        ++hex_count;
                    }
                    if (hex_count > 0 && hex_end < bytes_.size() &&
                        bytes_[hex_end] == '}') {
                        std::uint32_t code_point = 0;
                        for (std::size_t index = pos_ + 3; index < hex_end; ++index)
                            code_point = (code_point << 4) |
                                         hex_digit_value(static_cast<unsigned char>(
                                             bytes_[index]));
                        if (code_point > 0x10FFFF ||
                            (code_point >= 0xD800 && code_point <= 0xDFFF))
                            lexical_error(escape_begin, hex_end + 1,
                                          "Unicode escape is not a scalar value");
                        append_code_point(decoded, code_point);
                        pos_ = hex_end + 1;
                        continue;
                    }
                }
                if (pos_ + 1 < bytes_.size()) {
                    const unsigned char escaped =
                        static_cast<unsigned char>(bytes_[pos_ + 1]);
                    if (is_simple_escape(escaped)) {
                        decoded.push_back(simple_escape_value(escaped));
                        pos_ += 2;
                        continue;
                    }
                    lexical_error(escape_begin, escape_begin + 2,
                                  "invalid string escape");
                }
                lexical_error(escape_begin, escape_begin + 1,
                              "unfinished string escape");
            }
            if (current == '\r' || current == '\n') {
                std::size_t newline_end = pos_ + 1;
                if (current == '\r' && newline_end < bytes_.size() &&
                    bytes_[newline_end] == '\n')
                    ++newline_end;
                lexical_error(pos_, newline_end, "string cannot cross a source newline");
            }
            // 普通内容最大连续片段；BOM、NUL 与另一侧引号都作为普通字节复制。
            std::size_t run_end = pos_;
            while (run_end < bytes_.size()) {
                const unsigned char byte = static_cast<unsigned char>(bytes_[run_end]);
                if (byte == '\\' || byte == static_cast<unsigned char>(quote) ||
                    byte == '\r' || byte == '\n')
                    break;
                ++run_end;
            }
            decoded.append(bytes_.data() + pos_, run_end - pos_);
            pos_ = run_end;
        }
    } catch (const std::bad_alloc &) {
        fail({failure_, span(begin, pos_)}, FailureDomain::Resource, ReasonCode::Allocation,
             "lexer string text allocation failed");
    }
}
std::optional<TokenKind> Lexer::scan_operator() {
    // 按三字节、双字节、单字节顺序尝试最长匹配；复合赋值与自增自减
    // 与算术运算符共享首字节，必须先于单字符规则整体识别。
    const auto matches = [this](std::string_view text) {
        return bytes_.size() - pos_ >= text.size() &&
               bytes_.compare(pos_, text.size(), text) == 0;
    };
    // 三字节 "//=" 先于两字节的整除和复合赋值。
    if (matches("//=")) {
        pos_ += 3;
        return TokenKind::FloorDivideAssign;
    }
    if (bytes_.size() - pos_ >= 2) {
        const auto first = static_cast<unsigned char>(bytes_[pos_]);
        const auto second = static_cast<unsigned char>(bytes_[pos_ + 1]);
        if (const auto kind = two_byte_operator(first, second)) {
            pos_ += 2;
            return kind;
        }
    }
    if (const auto kind = one_byte_operator(static_cast<unsigned char>(bytes_[pos_]))) {
        ++pos_;
        return kind;
    }
    return std::nullopt;
}
Token Lexer::next() {
    if (finished_)
        return end_of_file();
    // 每个词法单元都从跳过 trivia 后的当前位置重新分派；
    // EOF 之后固定返回同一空范围，不重复报错。
    for (;;) {
        skip_trivia();
        if (pos_ >= bytes_.size()) {
            finished_ = true;
            return end_of_file();
        }
        const std::size_t begin = pos_;
        const unsigned char current = static_cast<unsigned char>(bytes_[pos_]);
        if (current < 0x80) {
            if (is_ascii_identifier_start(current))
                return scan_identifier();
            if (is_digit(current))
                return scan_number();
            if (current == '"' || current == '\'')
                return scan_string(static_cast<char>(current));
            if (const auto kind = scan_operator())
                return make_token(*kind, span(begin, pos_), {});
            lexical_error(begin, begin + 1, "invalid source character");
        }
        const auto decoded = utf8::decode_one(bytes_, pos_);
        if (decoded && unicode_id::is_identifier_start(decoded->value))
            return scan_identifier();
        if (decoded) {
            if (const auto excluded = unicode_id::classify_excluded(decoded->value)) {
                const std::string message = exclusion_message(decoded->value, *excluded);
                lexical_error(begin, begin + decoded->width, message);
            }
        }
        // 其余字节按完整 UTF-8 码点报告非法源字符，不截断多字节字符。
        std::size_t width = utf8_sequence_size(current);
        if (width > bytes_.size() - pos_)
            width = bytes_.size() - pos_;
        lexical_error(begin, begin + width, "invalid source character");
    }
}
} // namespace myb
