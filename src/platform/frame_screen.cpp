#include "platform/frame_screen.hpp"
#include "platform/console_layout.hpp"
#include "platform/frame_contract.hpp"
#include <stdexcept>
#include <string>
namespace myb {
FrameScreen::FrameScreen(ScreenSize size) : size_(size) {
    if (!valid_frame_size(size.width, size.height))
        throw std::length_error("frame screen size is outside the recording range");
    visible_.assign(cell_count(), Cell{});
    staged_.assign(cell_count(), Cell{});
}
void FrameScreen::begin() {
    if (active_)
        return;
    active_ = true;
    visible_.assign(cell_count(), Cell{});
    staged_.assign(cell_count(), Cell{});
    // 进入页面时后台是空白画面；下一次发布会产生一帧全空画面。
    dirty_ = true;
}
void FrameScreen::end() noexcept {
    if (!active_)
        return;
    active_ = false;
    staged_.clear();
    dirty_ = false;
}
void FrameScreen::clear() {
    if (!active_)
        return;
    staged_.assign(cell_count(), Cell{});
    dirty_ = true;
}
void FrameScreen::draw(std::int64_t row, std::int64_t column, std::string_view text) {
    if (!active_)
        return;
    const auto cells = console::clip_line(size_, row, column, text);
    if (cells.empty())
        return;
    for (const auto &cell : cells) {
        const auto index = static_cast<std::size_t>(row) * size_.width + cell.column;
        if (index >= staged_.size())
            continue;
        auto &target = staged_[index];
        target.text = cell.text;
        target.width = static_cast<std::uint8_t>(cell.width);
        target.continuation = false;
        if (cell.width == 2 && index + 1 < staged_.size()) {
            auto &next = staged_[index + 1];
            next.text.clear();
            next.width = 1;
            next.continuation = true;
        }
    }
    dirty_ = true;
}
bool FrameScreen::flush() {
    if (!active_ || !dirty_)
        return false;
    visible_ = staged_;
    dirty_ = false;
    return true;
}
std::vector<std::string> FrameScreen::visible_rows() const {
    std::vector<std::string> rows;
    rows.reserve(size_.height);
    for (std::uint32_t row = 0; row < size_.height; ++row)
        rows.push_back(render_row(row));
    return rows;
}
std::string FrameScreen::render_frame(std::uint64_t number) const {
    std::string out;
    out += "frame ";
    out += std::to_string(number);
    out += ' ';
    out += std::to_string(size_.width);
    out += 'x';
    out += std::to_string(size_.height);
    out += '\n';
    for (std::uint32_t row = 0; row < size_.height; ++row) {
        out += render_row(row);
        out += '\n';
    }
    return out;
}
std::size_t FrameScreen::cell_count() const noexcept {
    return static_cast<std::size_t>(size_.width) * size_.height;
}
std::string FrameScreen::render_row(std::uint32_t row) const {
    std::string text;
    const auto begin = static_cast<std::size_t>(row) * size_.width;
    if (begin + size_.width > visible_.size())
        return text;
    for (std::uint32_t column = 0; column < size_.width;) {
        const auto &cell = visible_[begin + column];
        if (cell.continuation) {
            ++column;
            continue;
        }
        text += cell.text;
        // 宽字符占两列；即使右半格后来被别的绘制覆盖，也按一个宽字符渲染。
        column += cell.width == 2 ? 2 : 1;
    }
    while (!text.empty() && text.back() == ' ')
        text.pop_back();
    return text;
}
} // namespace myb
