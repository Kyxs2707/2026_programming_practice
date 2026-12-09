#include "platform/frame_host_io.hpp"
#include <limits>
#include <stdexcept>
namespace myb {
FrameHostIO::FrameHostIO(HostIO &base, ScreenSize size, std::size_t max_bytes)
    : base_(base), screen_(size), max_bytes_(max_bytes) {
    frames_ = "myb-frames 1\n";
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
    return base_.read_key();
}
KeyPoll FrameHostIO::poll_key() {
    return base_.poll_key();
}
bool FrameHostIO::key_down(std::string_view key) {
    return base_.key_down(key);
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
void FrameHostIO::append_frame() {
    const auto frame = screen_.render_frame(next_frame_);
    if (frames_.size() > max_bytes_ || frame.size() > max_bytes_ - frames_.size())
        throw std::length_error("frame record byte limit exceeded");
    frames_.append(frame);
    ++next_frame_;
}
} // namespace myb
