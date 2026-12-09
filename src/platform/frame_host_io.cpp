#include "platform/frame_host_io.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
namespace myb {
FrameHostIO::FrameHostIO(HostIO &base, ScreenSize size, std::size_t max_bytes)
    : base_(base), screen_(size), max_bytes_(max_bytes) {
    frames_ = "myb-frames 1\n";
    frame_times_ = "myb-frame-times 1\n";
}
FrameHostIO::FrameHostIO(HostIO &base, ScreenSize size, std::vector<FrameInputEvent> events,
                         std::size_t max_bytes)
    : base_(base), screen_(size), input_events_(std::move(events)), max_bytes_(max_bytes),
      input_enabled_(true) {
    frames_ = "myb-frames 1\n";
    frame_times_ = "myb-frame-times 1\n";
}
EntryBytes FrameHostIO::read_entry(std::string_view path) {
    return base_.read_entry(path);
}
EntryBytes FrameHostIO::read_import(std::string_view path, std::string_view base_directory) {
    return base_.read_import(path, base_directory);
}
LineStatus FrameHostIO::read_line(Utf8Sink &sink) {
    return base_.read_line(sink);
}
void FrameHostIO::read_text(std::string_view path, Utf8Sink &sink) {
    base_.read_text(path, sink);
}
void FrameHostIO::write_text(std::string_view path, std::string_view text) {
    base_.write_text(path, text);
}
void FrameHostIO::write_stdout(std::string_view text, bool append_lf) {
    base_.write_stdout(text, append_lf);
}
void FrameHostIO::write_stderr(std::string_view text) {
    base_.write_stderr(text);
}
void FrameHostIO::write_emergency() noexcept {
    base_.write_emergency();
}
KeyEvent FrameHostIO::read_key() {
    if (!input_enabled_)
        return base_.read_key();
    // 阻塞语义：没有待交出按键时把虚拟时间推进到下一个事件；只更新按住状态的
    // up 事件不产生返回值，因此继续向后寻找，直到交出按键或事件耗尽。
    for (;;) {
        deliver_input_events();
        if (!pending_keys_.empty()) {
            auto key = std::move(pending_keys_.front());
            pending_keys_.pop_front();
            return {false, std::move(key)};
        }
        if (input_cursor_ >= input_events_.size())
            return {true, {}};
        const auto at = input_events_[input_cursor_].at;
        if (at > clock_)
            clock_ = at;
    }
}
KeyPoll FrameHostIO::poll_key() {
    if (!input_enabled_)
        return base_.poll_key();
    deliver_input_events();
    if (pending_keys_.empty())
        return {KeyStatus::None, {}};
    auto key = std::move(pending_keys_.front());
    pending_keys_.pop_front();
    return {KeyStatus::Key, std::move(key)};
}
bool FrameHostIO::key_down(std::string_view key) {
    if (!input_enabled_)
        return base_.key_down(key);
    deliver_input_events();
    return std::find(held_keys_.begin(), held_keys_.end(), key) != held_keys_.end();
}
std::int64_t FrameHostIO::now_ms() {
    return clock_;
}
void FrameHostIO::sleep_ms(std::int64_t milliseconds) {
    if (milliseconds <= 0)
        return;
    const auto limit = std::numeric_limits<std::int64_t>::max();
    if (clock_ > limit - milliseconds)
        clock_ = limit;
    else
        clock_ += milliseconds;
    deliver_input_events();
}
void FrameHostIO::screen_begin() {
    screen_.begin();
}
void FrameHostIO::screen_end() noexcept {
    screen_.end();
}
void FrameHostIO::screen_clear() {
    screen_.clear();
}
ScreenSize FrameHostIO::screen_size() {
    return screen_.size();
}
void FrameHostIO::screen_draw(std::int64_t row, std::int64_t column, std::string_view text,
                              std::uint8_t, std::uint8_t) {
    screen_.draw(row, column, text);
}
void FrameHostIO::screen_flush() {
    if (screen_.flush())
        append_frame();
}
void FrameHostIO::write_frames(std::string_view path) {
    base_.write_text(path, frames_);
}
void FrameHostIO::write_frame_times(std::string_view path) {
    if (time_records_ != frame_count())
        throw std::logic_error("frame time record count mismatch");
    base_.write_text(path, frame_times_);
}
void FrameHostIO::append_frame() {
    const auto frame = screen_.render_frame(next_frame_);
    if (frames_.size() > max_bytes_ || frame.size() > max_bytes_ - frames_.size())
        throw std::length_error("frame record byte limit exceeded");
    frames_.append(frame);
    frame_times_.append("frame ");
    frame_times_.append(std::to_string(next_frame_));
    frame_times_.push_back(' ');
    frame_times_.append(std::to_string(clock_));
    frame_times_.push_back('\n');
    ++next_frame_;
    ++time_records_;
}
void FrameHostIO::deliver_input_events() {
    if (!input_enabled_)
        return;
    while (input_cursor_ < input_events_.size() && input_events_[input_cursor_].at <= clock_) {
        const auto &event = input_events_[input_cursor_];
        switch (event.action) {
        case FrameInputAction::Down:
            pending_keys_.push_back(event.key);
            held_keys_.push_back(event.key);
            break;
        case FrameInputAction::Up:
            // 抬起清除该键的全部按住记录，与平台宿主“一旦抬起即不再按住”一致。
            std::erase(held_keys_, event.key);
            break;
        case FrameInputAction::Tap:
            pending_keys_.push_back(event.key);
            break;
        }
        ++input_cursor_;
    }
}
} // namespace myb
