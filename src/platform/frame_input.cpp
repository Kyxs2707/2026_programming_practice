#include "platform/frame_input.hpp"
#include "platform/console_layout.hpp"
#include <array>
#include <limits>
namespace myb {
namespace {
/** @brief 判断 UTF-8 脚本字段分隔符；只接受空格与制表符。 */
bool separator(char character) noexcept {
    return character == ' ' || character == '\t';
}
/** @brief 去掉字段两侧的空格与制表符。 */
std::string_view trim(std::string_view text) noexcept {
    std::size_t begin = 0;
    while (begin < text.size() && separator(text[begin]))
        ++begin;
    std::size_t end = text.size();
    while (end > begin && separator(text[end - 1]))
        --end;
    return text.substr(begin, end - begin);
}
/** @brief 已知命名键，顺序固定；与语言规范第 9.4 节的键名一致。 */
constexpr std::array<std::string_view, 27> named_keys = {
    "enter", "space",  "tab",   "esc",      "backspace", "delete",   "up",    "down",
    "left",  "right",  "home",  "end",      "page_up",   "page_down", "insert", "f1",
    "f2",    "f3",     "f4",    "f5",       "f6",        "f7",        "f8",    "f9",
    "f10",   "f11",    "f12",
};
/** @brief 十进制定时时间解析；拒绝空串、符号、非数字与 Int64 溢出。 */
bool parse_time(std::string_view text, std::int64_t &value) noexcept {
    if (text.empty())
        return false;
    std::int64_t result = 0;
    for (const char character : text) {
        if (character < '0' || character > '9')
            return false;
        const auto digit = static_cast<std::int64_t>(character - '0');
        if (result > (std::numeric_limits<std::int64_t>::max() - digit) / 10)
            return false;
        result = result * 10 + digit;
    }
    value = result;
    return true;
}
/** @brief 把键名字段规范化为宿主使用的键名；未知键名返回 false。 */
bool normalize_key(std::string_view raw, std::string &key) {
    for (const auto named : named_keys) {
        if (raw == named) {
            key.assign(raw);
            return true;
        }
    }
    const auto codepoint = console::decode(raw, 0);
    if (!codepoint || codepoint->bytes != raw.size())
        return false;
    const auto value = codepoint->value;
    // 控制字符不可打印，不作为输入脚本键名；C1 控制符同样拒绝。
    if (value < 0x20 || value == 0x7F || (value >= 0x80 && value <= 0x9F))
        return false;
    key.assign(raw);
    if (value >= 'A' && value <= 'Z')
        key.front() = static_cast<char>(value - 'A' + 'a');
    return true;
}
} // namespace
bool parse_frame_input(std::string_view text, std::vector<FrameInputEvent> &events,
                       FrameInputError &error) {
    std::vector<FrameInputEvent> parsed;
    std::int64_t last_at = 0;
    std::size_t line_number = 1;
    std::size_t offset = 0;
    while (offset <= text.size()) {
        const auto newline = text.find('\n', offset);
        const auto end = newline == std::string_view::npos ? text.size() : newline;
        auto line = text.substr(offset, end - offset);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        const auto content = trim(line);
        if (!content.empty() && content.front() != '#') {
            std::array<std::string_view, 3> fields{};
            std::size_t count = 0;
            std::size_t position = 0;
            while (position < content.size()) {
                while (position < content.size() && separator(content[position]))
                    ++position;
                if (position >= content.size())
                    break;
                const auto start = position;
                while (position < content.size() && !separator(content[position]))
                    ++position;
                if (count < fields.size())
                    fields[count] = content.substr(start, position - start);
                ++count;
            }
            FrameInputErrorKind kind{};
            bool valid = true;
            FrameInputEvent event;
            if (count != fields.size()) {
                kind = FrameInputErrorKind::Fields;
                valid = false;
            } else if (!parse_time(fields[0], event.at)) {
                kind = FrameInputErrorKind::Time;
                valid = false;
            } else if (!normalize_key(fields[1], event.key)) {
                kind = FrameInputErrorKind::Key;
                valid = false;
            } else if (fields[2] == "down") {
                event.action = FrameInputAction::Down;
            } else if (fields[2] == "up") {
                event.action = FrameInputAction::Up;
            } else if (fields[2] == "tap") {
                event.action = FrameInputAction::Tap;
            } else {
                kind = FrameInputErrorKind::Action;
                valid = false;
            }
            if (!valid) {
                error = {line_number, kind};
                events.clear();
                return false;
            }
            if (!parsed.empty() && event.at < last_at) {
                error = {line_number, FrameInputErrorKind::TimeOrder};
                events.clear();
                return false;
            }
            last_at = event.at;
            parsed.push_back(std::move(event));
        }
        if (newline == std::string_view::npos)
            break;
        offset = newline + 1;
        ++line_number;
    }
    events = std::move(parsed);
    return true;
}
std::string_view frame_input_error_message(FrameInputErrorKind kind) noexcept {
    switch (kind) {
    case FrameInputErrorKind::Fields:
        return "expected \"<time> <key> <down|up|tap>\"";
    case FrameInputErrorKind::Time:
        return "time must be a non-negative decimal Int64";
    case FrameInputErrorKind::TimeOrder:
        return "events must be ordered by non-decreasing time";
    case FrameInputErrorKind::Key:
        return "unknown key";
    case FrameInputErrorKind::Action:
        return "expected action down, up or tap";
    }
    return "invalid input script";
}
} // namespace myb
