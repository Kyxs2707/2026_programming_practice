#pragma once
#include "diagnostic/failure.hpp"
#include "source/span.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
namespace myb {
/** @brief 手写词法分析器产出的词法单元类别。 */
enum class TokenKind : std::uint8_t {
    // 关键字
    Let,
    Fn,
    Struct,
    If,
    Else,
    While,
    Do,
    For,
    In,
    Import,
    Return,
    Break,
    Continue,
    True,
    False,
    Null,
    // 名称与字面量
    Identifier,
    Int,
    Float,
    String,
    // 运算符与标点
    Plus,
    Minus,
    Star,
    Slash,
    FloorDivide,
    Percent,
    PlusPlus,
    MinusMinus,
    Not,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual,
    AndAnd,
    OrOr,
    Assign,
    PlusAssign,
    MinusAssign,
    StarAssign,
    SlashAssign,
    FloorDivideAssign,
    PercentAssign,
    Dot,
    Colon,
    Question,
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Comma,
    Semicolon,
    EndOfFile,
};
/**
 * @brief 一个词法单元及其在原字节中的范围。
 *
 * span 为半开字节区间，EOF 为空范围。标识符、数字原文和已解码字符串
 * 由 text 拥有；关键字与标点不填文本。
 */
struct Token {
    TokenKind kind{};
    SourceSpan span{};
    std::string text{};
};
/**
 * @brief 在已通过 UTF-8 验证的源码字节上建立一次扫描。
 *
 * 借用的 bytes 和 failure 须覆盖分析器寿命；分析器从源码起点顺序前进，
 * 只维护自己的字节偏移，不保存跨解析的状态，也不读写全局可变状态。
 * 源码按最长匹配切分词法单元：关键字优先于名称，浮点优先于整数，
 * 复合赋值与自增自减按最长匹配整体识别。
 */
class Lexer {
  public:
    /**
     * @brief 为一次完整源码扫描建立分析状态。
     * @param[in] bytes 有效 UTF-8 原始字节，须覆盖分析器寿命。
     * @param[in] source 当前源码编号。
     * @param[in] failure 借用会话首错记录，须覆盖分析器寿命。
     */
    Lexer(std::string_view bytes, SourceId source, EmergencyFailure &failure);
    /**
     * @brief 返回下一个词法单元，正常结束时返回 EndOfFile。
     *
     * 连续调用超过源码末尾后仍返回同一空范围 EndOfFile，不重复报错。
     * @throws FrontendFailure 输入含非法词法单元或未闭合字符串。
     * @throws HostFailure 词法单元载荷分配失败，归为 Resource/Allocation。
     */
    Token next();

  private:
    /**
     * @brief 以已识别词素的半开范围构造词法单元。
     * @param[in] kind 词法单元类别。
     * @param[in] span 词素在源码中的字节范围。
     * @param[in] text 词素文本；关键字与标点传空视图。
     * @pre 范围已属于本次成功匹配的词素。
     * @throws HostFailure 文本分配失败，归为 Resource/Allocation。
     */
    Token make_token(TokenKind kind, SourceSpan span, std::string_view text);
    /**
     * @brief 以给定半开范围报告词法错误并终止扫描。
     * @throws FrontendFailure 故障类别固定为 Frontend/Syntax。
     */
    [[noreturn]] void lexical_error(std::size_t begin, std::size_t end,
                                    std::string_view message);
    /** @brief 返回源码末尾的空范围 EndOfFile 词法单元。 */
    Token end_of_file() const;
    /**
     * @brief 跳过空白、注释与位于字节 0 的开头 BOM。
     * @throws FrontendFailure 顶层扫描位置出现非开头 BOM。
     */
    void skip_trivia();
    /** @brief 扫描 ASCII 标识符，命中关键字表时返回对应关键字。 */
    Token scan_identifier();
    /**
     * @brief 按最长匹配扫描数字。
     *
     * 合法浮点、合法整数与两条非法数字规则各自取最长匹配，再按
     * 浮点、整数、非法的先后顺序裁决；非法命中时错误范围覆盖完整片段。
     * @throws FrontendFailure 匹配到非法数字片段。
     */
    Token scan_number();
    /**
     * @brief 从开引号扫描到闭引号并解码字符串转义。
     * @param[in] quote 开引号字符，单引号或双引号。
     * @throws FrontendFailure 非法转义、跨源码换行、未闭合或非标量转义。
     * @throws HostFailure 解码文本分配失败，归为 Resource/Allocation。
     */
    Token scan_string(char quote);
    /**
     * @brief 按最长匹配识别运算符与标点。
     * @return 已识别的类别，并前进词素字节；不能形成运算符时返回空值且不前进。
     */
    std::optional<TokenKind> scan_operator();
    /** @brief 构造半开字节范围。 */
    SourceSpan span(std::size_t begin, std::size_t end) const;

    std::string_view bytes_;      ///< 借用的原始源码字节。
    SourceId source_;             ///< 当前源码编号。
    EmergencyFailure &failure_;   ///< 借用的会话首错记录。
    std::size_t pos_{};           ///< 下一个待扫描字节偏移。
    bool finished_{};             ///< 是否已交付 EOF 词法单元。
};
} // namespace myb
