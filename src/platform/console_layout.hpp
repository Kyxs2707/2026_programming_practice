#pragma once
#include "platform/host_io.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace myb::console {
/** @brief 一个严格解码的 UTF-8 码点及其字节宽度。 */
struct CodePoint {
    std::uint32_t value; ///< Unicode 标量值。
    std::size_t bytes;   ///< 该码点占用的 UTF-8 字节数。
};
/**
 * @brief 从给定偏移严格解码一个 UTF-8 码点。
 * @return 码点与字节数；偏移越界、截断、过长编码或非法标量返回空值。
 */
std::optional<CodePoint> decode(std::string_view text, std::size_t offset) noexcept;
/** @brief 把一个 Unicode 标量值按 UTF-8 追加到输出文本。 */
void append_utf8(std::string &out, std::uint32_t codepoint);
/**
 * @brief 返回码点的终端显示列数。
 * @return 组合符为 0，CJK、假名、谚文与全角形式为 2，其余码点为 1。
 */
std::uint32_t display_width(std::uint32_t codepoint) noexcept;
/** @brief 可见窗口去掉最后一列和最后一行后的绘制安全区。 */
struct SafeArea {
    std::uint32_t columns; ///< 可绘制列数，至少为 0。
    std::uint32_t rows;    ///< 可绘制行数，至少为 0。
};
/** @brief 按可见窗口计算安全区；窗口尺寸至少为 1。 */
SafeArea safe_area(ScreenSize size) noexcept;
/** @brief 一个待绘制字符单元，保存 UTF-8 文本、起始列与显示宽度。 */
struct Cell {
    std::uint32_t column; ///< 相对可见区左边缘的 0 基列。
    std::string text;     ///< 该字符单元的 UTF-8 文本；组合符并入前一单元。
    std::uint32_t width;  ///< 显示宽度：1 或 2 列。
};
/**
 * @brief 把一行文本裁剪到安全区，返回按列升序排列的字符单元。
 *
 * 行不在安全区时返回空结果；列可以为负，整格落在左边界之外的字符丢弃；
 * 越过右边界的字符与跨边界的宽字符不绘制，也不拆分。组合符并入前一单元。
 * @param[in] size 当前可见窗口尺寸。
 * @param[in] row 0 基行号。
 * @param[in] column 0 基起始列号，可为负。
 * @param[in] text 合法 UTF-8 的单行文本。
 */
std::vector<Cell> clip_line(ScreenSize size, std::int64_t row, std::int64_t column,
                            std::string_view text);
} // namespace myb::console
