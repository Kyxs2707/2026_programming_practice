#pragma once
#include "platform/frame_contract.hpp"
#include "platform/frame_screen.hpp"
#include "platform/host_io.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
namespace myb {
/**
 * @brief 把屏幕方法与虚拟时钟替换为帧记录的无头宿主包装。
 *
 * 非屏幕 I/O 全部转交被包装宿主；屏幕绘制写入 FrameScreen，成功发布后
 * 追加一帧文本。帧文本在 write_frames 时通过被包装宿主的 write_text 一次写出。
 * 虚拟时钟从 0 开始，sleep_ms 只推进时间；本对象不访问真实控制台。
 */
class FrameHostIO final : public HostIO {
  public:
    /**
     * @brief 包装给定宿主并建立指定尺寸的虚拟屏幕。
     * @param[in] base 被包装宿主，须覆盖本对象寿命。
     * @param[in] size 虚拟可见区尺寸。
     * @param[in] max_bytes 帧文本总量上限，默认使用 max_frame_bytes。
     * @throws std::length_error 尺寸非法或超过帧记录范围。
     * @throws std::bad_alloc 虚拟屏幕或帧文本分配失败。
     */
    FrameHostIO(HostIO &base, ScreenSize size, std::size_t max_bytes = max_frame_bytes);
    EntryBytes read_entry(std::string_view) override;
    EntryBytes read_import(std::string_view, std::string_view) override;
    LineStatus read_line(Utf8Sink &) override;
    void read_text(std::string_view, Utf8Sink &) override;
    void write_text(std::string_view, std::string_view) override;
    void write_stdout(std::string_view, bool) override;
    void write_stderr(std::string_view) override;
    /** @brief 使用被包装宿主的低资源故障写出路径。 */
    void write_emergency() noexcept override;
    KeyEvent read_key() override;
    KeyPoll poll_key() override;
    bool key_down(std::string_view) override;
    /** @brief 返回虚拟单调毫秒，初始为 0。 */
    std::int64_t now_ms() override;
    /** @brief 把虚拟时间推进给定毫秒；0 不推进，超出上限时饱和。 */
    void sleep_ms(std::int64_t) override;
    void screen_begin() override;
    /** @brief 丢弃未发布的后台画面；不访问真实控制台。 */
    void screen_end() noexcept override;
    void screen_clear() override;
    ScreenSize screen_size() override;
    void screen_draw(std::int64_t, std::int64_t, std::string_view, std::uint8_t,
                     std::uint8_t) override;
    /** @brief 发布后台画面；有修改时追加一帧，否则为空操作。 */
    void screen_flush() override;
    /** @brief 返回已记录的完整帧文本，含文件头。 */
    const std::string &frames_text() const noexcept { return frames_; }
    /** @brief 返回已记录帧数。 */
    std::uint64_t frame_count() const noexcept { return next_frame_ - 1; }
    /**
     * @brief 通过被包装宿主把帧文本写入文件。
     * @param[in] path 目标路径；相对路径按宿主启动工作目录解析。
     * @throws IoFailure 创建、写入或关闭失败，或文本不是合法 UTF-8。
     */
    void write_frames(std::string_view path);

  private:
    /** @brief 把当前可见画面追加到帧文本并检查总量上限。 */
    void append_frame();
    HostIO &base_;
    FrameScreen screen_;
    std::string frames_;
    std::uint64_t next_frame_{1};
    std::int64_t clock_{};
    std::size_t max_bytes_;
};
} // namespace myb
