#include "platform/console_layout.hpp"
#include "source/utf8.hpp"
#include <algorithm>
namespace myb::console {
namespace {
/** @brief 判断码点是否落在闭区间内。 */
constexpr bool within(std::uint32_t value, std::uint32_t low, std::uint32_t high) noexcept {
    return value >= low && value <= high;
}
/** @brief 判断码点是否属于占两列的东亚宽字符或全角形式范围。 */
constexpr bool wide(std::uint32_t value) noexcept {
    return within(value, 0x1100, 0x115f) || within(value, 0x2e80, 0x303e) ||
           within(value, 0x3041, 0x33ff) || within(value, 0x3400, 0x4dbf) ||
           within(value, 0x4e00, 0x9fff) || within(value, 0xa000, 0xa4cf) ||
           within(value, 0xac00, 0xd7a3) || within(value, 0xf900, 0xfaff) ||
           within(value, 0xfe30, 0xfe4f) || within(value, 0xff00, 0xff60) ||
           within(value, 0xffe0, 0xffe6) || within(value, 0x20000, 0x2fffd) ||
           within(value, 0x30000, 0x3fffd);
}
/** @brief 判断码点是否为组合附加符号。 */
constexpr bool combining(std::uint32_t value) noexcept {
    return within(value, 0x0300, 0x036f) || within(value, 0x1ab0, 0x1aff) ||
           within(value, 0x1dc0, 0x1dff) || within(value, 0x20d0, 0x20ff) ||
           within(value, 0xfe20, 0xfe2f);
}
} // namespace
std::optional<CodePoint> decode(std::string_view text, std::size_t offset) noexcept {
    if (offset >= text.size())
        return std::nullopt;
    const auto decoded = utf8::decode_one(text, offset);
    if (!decoded)
        return std::nullopt;
    return CodePoint{decoded->value, decoded->width};
}
void append_utf8(std::string &out, std::uint32_t codepoint) {
    if (codepoint < 0x80) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}
std::uint32_t display_width(std::uint32_t codepoint) noexcept {
    if (combining(codepoint))
        return 0;
    return wide(codepoint) ? 2 : 1;
}
SafeArea safe_area(ScreenSize size) noexcept {
    return SafeArea{size.width > 1 ? size.width - 1 : 0, size.height > 1 ? size.height - 1 : 0};
}
std::vector<Cell> clip_line(ScreenSize size, std::int64_t row, std::int64_t column,
                            std::string_view text) {
    const auto area = safe_area(size);
    if (row < 0 || static_cast<std::uint64_t>(row) >= area.rows || area.columns == 0)
        return {};
    std::vector<Cell> cells;
    std::int64_t position = column;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto codepoint = decode(text, offset);
        if (!codepoint)
            break; // MYB String 始终为合法 UTF-8；非法字节时停止绘制剩余文本。
        const auto width = display_width(codepoint->value);
        if (width == 0) {
            // 组合符并入前一单元，使宿主一次写入同一字形。
            if (!cells.empty()) {
                const auto start = offset;
                cells.back().text.append(text.substr(start, codepoint->bytes));
            }
            offset += codepoint->bytes;
            position += width;
            continue;
        }
        if (position < 0) {
            position += width;
            offset += codepoint->bytes;
            continue;
        }
        const auto start = static_cast<std::uint64_t>(position);
        if (start >= area.columns || start + width > area.columns)
            break;
        Cell cell{static_cast<std::uint32_t>(position), {}, width};
        cell.text.append(text.substr(offset, codepoint->bytes));
        cells.push_back(std::move(cell));
        position += width;
        offset += codepoint->bytes;
    }
    return cells;
}
} // namespace myb::console
