#pragma once
#include "diagnostic/failure.hpp"
#include "platform/utf8_sink.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
namespace myb {
/**
 * @brief 无分配地携带宿主 I/O 原因及 Windows 错误码，由调用方决定语言退出状态。
 * 消息须为静态存储期文本；异常不持有受管对象，也不记录会话首错。
 */
class IoFailure final : public std::exception {
  public:
    /** @brief 保存原因、可选 OS 代码及具有静态寿命的说明。 */
    IoFailure(ReasonCode reason, const char *message,
              std::optional<std::uint32_t> code = {}) noexcept
        : reason_(reason), message_(message), code_(code) {}
    /** @brief 返回宿主失败原因。 */
    ReasonCode reason() const noexcept { return reason_; }
    /** @brief 返回调用失败时保存的 OS 错误码。 */
    std::optional<std::uint32_t> os_code() const noexcept { return code_; }
    /** @brief 借用具有静态寿命的错误说明。 */
    const char *what() const noexcept override { return message_; }
  private:
    ReasonCode reason_;
    const char *message_;
    std::optional<std::uint32_t> code_;
};
/** @brief 入口读取结果，独占保存解析后的 UTF-8 路径与未经文本转换的源码字节。 */
struct EntryBytes {
    std::string path_utf8, bytes;
};
/** @brief 文本行读取状态，区分一行内容与输入结束。 */
enum class LineStatus { Line, End };
/** @brief 一次单键读取结果，区分输入结束与按键文本。 */
struct KeyEvent {
    bool end;        ///< 输入结束时为 true，此时 text 为空。
    std::string text; ///< 按键文本或名称，见语言规范第 9.4 节。
};
/** @brief 一次非阻塞按键查询的结果状态。 */
enum class KeyStatus {
    None, ///< 当前没有可返回的按键事件。
    Key,  ///< 返回一个按键文本。
    End   ///< 输入已经结束。
};
/** @brief 一次非阻塞按键查询结果；仅 Key 携带文本。 */
struct KeyPoll {
    KeyStatus status; ///< None、Key 或 End。
    std::string text; ///< 可返回按键的文本；其他状态为空。
};
/** @brief 可见窗口尺寸，单位为字符单元列数与行数。 */
struct ScreenSize {
    std::uint32_t width;  ///< 可见窗口列数，至少为 1。
    std::uint32_t height; ///< 可见窗口行数，至少为 1。
};
/**
 * @brief 隔离核心与平台 I/O，只交换宿主文本和字节，不持有受管对象。
 *
 * 传入视图只在调用期间借用；Utf8Sink 的存储增长可触发 GC，受管值由上层保活。
 */
class HostIO {
  public:
    virtual ~HostIO() noexcept = default;
    /** @brief 读取入口的原始字节并返回拥有存储的路径与内容。 */
    virtual EntryBytes read_entry(std::string_view) = 0;
    /**
     * @brief 读取一条 import 目标的原始字节，返回绝对路径与内容。
     * @param[in] path import 路径字面量的解码文本；可为相对或绝对路径。
     * @param[in] base_directory 导入方文件所在目录的绝对 UTF-8 路径；相对路径以此为基准。
     * @return 按 Windows 路径解析得到的绝对 UTF-8 路径，以及未经换行转换的源码字节。
     * @throws IoFailure 路径为空、含 NUL、无法解析、打开/读取/关闭失败或路径编码转换
     * 失败。本接口不记录会话首错，也不把失败归为入口 I/O；语言阶段映射由调用方决定。
     * 不自动补扩展名、不搜索路径、不展开环境变量，也不改变进程工作目录。
     */
    virtual EntryBytes read_import(std::string_view path, std::string_view base_directory) = 0;
    /** @brief 严格读取一行 UTF-8，移去 LF/CRLF；正常 EOF 返回 End，失败抛 IoFailure。 */
    virtual LineStatus read_line(Utf8Sink &) = 0;
    /** @brief 严格读取 UTF-8 文件，去一次开头 BOM，保留其余字节；失败抛 IoFailure。 */
    virtual void read_text(std::string_view, Utf8Sink &) = 0;
    /** @brief 创建或覆盖文本文件，按长度写尽并检查关闭；失败抛 IoFailure。 */
    virtual void write_text(std::string_view, std::string_view) = 0;
    /** @brief 写尽 stdout 字节和可选 LF；失败抛 IoFailure，由命令或 MYB 调用方分类。 */
    virtual void write_stdout(std::string_view, bool append_lf) = 0;
    /** @brief 写出全部 stderr 字节，失败交由诊断调用方处理。 */
    virtual void write_stderr(std::string_view) = 0;
    /**
     * @brief 尝试输出一次固定 ASCII 故障消息，失败后停止且不改动首错。
     * 测试宿主默认使用 stderr；正式平台实现须提供无需动态分配的写出路径。
     */
    virtual void write_emergency() noexcept {
        try {
            write_stderr("myb: failure (diagnostic unavailable)\n");
        } catch (...) {
        }
    }
    /**
     * @brief 阻塞读取一个按键；输入结束返回 end。
     * 默认实现立即报告输入结束，不读取标准输入，也不分配内存。
     * @throws IoFailure 宿主控制台读取或模式切换失败，或管道输入非法 UTF-8；
     * 默认实现不抛出。
     */
    virtual KeyEvent read_key() { return {true, {}}; }
    /**
     * @brief 非阻塞读取一个按键；没有可返回事件时立即返回 None。
     *
     * 默认实现返回 End，等同于输入已经结束；不读取标准输入，也不分配内存。
     * 与 read_key 共用输入缓冲，每次调用最多交出一个可返回事件。
     * @throws IoFailure 宿主控制台读取或可读量查询失败，或管道输入非法 UTF-8；
     * 默认实现不抛出。
     */
    virtual KeyPoll poll_key() { return {KeyStatus::End, {}}; }
    /**
     * @brief 返回查询瞬间给定键名是否按住；未知键名返回 false。
     *
     * 调用前先处理宿主已排队的输入事件，但不会丢弃可返回的按键文本。
     * 默认实现始终返回 false。
     * @throws IoFailure 宿主控制台事件读取失败；默认实现不抛出。
     */
    virtual bool key_down(std::string_view) { return false; }
    /**
     * @brief 返回单调毫秒时钟；起点不固定，同一次会话内不回退。
     * 默认实现使用 steady_clock，测试宿主可覆盖为虚拟时钟。
     */
    virtual std::int64_t now_ms();
    /**
     * @brief 至少等待给定毫秒；0 只让出执行机会。
     * @param[in] milliseconds 等待时长，调用方已保证非负。
     * 默认实现使用 std::this_thread::sleep_for 分块等待。
     */
    virtual void sleep_ms(std::int64_t milliseconds);
    /**
     * @brief 进入独立页面并保存可恢复的终端状态；默认无效果。
     * 默认实现为空操作，供不支持控制台的宿主使用。
     * @throws IoFailure 控制台缓冲创建、切换、光标、属性或代码页设置失败；
     * 默认实现不抛出。
     */
    virtual void screen_begin() {}
    /** @brief 恢复进入页面前的终端状态；未进入页面时无效果，默认实现为空操作。 */
    virtual void screen_end() noexcept {}
    /** @brief 用默认颜色清空可见区并把光标移回左上；默认实现为空操作。 */
    virtual void screen_clear() {}
    /**
     * @brief 返回可见窗口尺寸，至少为 1；默认实现返回 80×25。
     * @throws IoFailure 控制台尺寸查询失败；默认实现不抛出。
     */
    virtual ScreenSize screen_size() { return {80, 25}; }
    /**
     * @brief 在 0 基位置用指定颜色绘制一行文本，按可见区安全区裁剪。
     * @param[in] row 0 基行号；可越界，越界时不绘制。
     * @param[in] col 0 基起始列号；可为负，整格越界的字符丢弃。
     * @param[in] text 合法 UTF-8 的单行文本，借用至调用结束。
     * @param[in] fg 前景色 0–15。
     * @param[in] bg 背景色 0–15。
     * 默认实现为空操作；绘制不换行、不滚动、不拆分宽字符。
     * @throws IoFailure 控制台定位、设色或写入失败；默认实现不抛出。
     */
    virtual void screen_draw(std::int64_t, std::int64_t, std::string_view, std::uint8_t,
                             std::uint8_t) {}
    /**
     * @brief 把后台缓冲的当前画面一次性发布到可见页面。
     * 页面外与非控制台为空操作；页面内未修改过时为空操作。
     * 默认实现为空操作，供不支持控制台的宿主使用。
     * @throws IoFailure 发布所需的读回或写入失败；默认实现不抛出。
     */
    virtual void screen_flush() {}
};
/**
 * @brief 严格将 UTF-8 转为 Windows UTF-16，保留内嵌 NUL，空串返回空串。
 * @throws HostFailure 输入超过 INT_MAX 为 Resource/Capacity，编码或转换失败为 Internal/Encoding。
 */
std::wstring utf8_to_wide(std::string_view, ErrorSite);
/**
 * @brief 严格将 Windows UTF-16 转为 UTF-8，拒绝孤立代理项并保留内嵌 NUL。
 * @throws HostFailure 输入超过 INT_MAX 为 Resource/Capacity，编码或转换失败为 Internal/Encoding。
 */
std::string wide_to_utf8(std::wstring_view, ErrorSite);
/** @brief 页面发布缓冲的不透明存储；在平台实现内按控制台字符单元布局，不暴露 Win32 类型。 */
struct PagePublishBuffer;
/**
 * @brief 使用 Windows 宽路径读写文件，并按标准句柄类型严格桥接 Unicode 文本。
 *
 * 借用的首错记录须覆盖本对象寿命。入口路径拒绝 NUL 并解析为绝对路径；
 * 源码编码由 SourceManager 验证。控制台输出严格转 UTF-16，文件和管道按原字节写尽。
 * 标准流由宿主持有，本对象不关闭；输入缓冲保存尚未交出的当前块内容。
 * 控制台路径保存活动缓冲、可见页面缓冲、后台页面缓冲、光标、属性、输出代码页与
 * 输入模式；独立页面期间由 screen_end、析构与控制台中断处理恢复这些状态。
 * 文件相对路径按构造时工作目录解析；输入缓冲不持有受管对象，sink 增长可触发 GC。
 */
class WindowsHostIO final : public HostIO {
  public:
    /** @brief 绑定会话首错记录，不预读标准流。 */
    explicit WindowsHostIO(EmergencyFailure &failure);
    /** @brief 恢复仍未退出的独立页面、光标、属性、代码页与输入模式。 */
    ~WindowsHostIO() noexcept override;
    EntryBytes read_entry(std::string_view) override;
    EntryBytes read_import(std::string_view, std::string_view) override;
    LineStatus read_line(Utf8Sink &) override;
    void read_text(std::string_view, Utf8Sink &) override;
    void write_text(std::string_view, std::string_view) override;
    void write_stdout(std::string_view, bool append_lf) override;
    void write_stderr(std::string_view) override;
    /** @brief 使用固定字符数组直接写 Win32 句柄，不分配、不记录二次错误或重试报告。 */
    void write_emergency() noexcept override;
    KeyEvent read_key() override;
    KeyPoll poll_key() override;
    bool key_down(std::string_view) override;
    std::int64_t now_ms() override;
    void sleep_ms(std::int64_t) override;
    void screen_begin() override;
    void screen_end() noexcept override;
    void screen_clear() override;
    ScreenSize screen_size() override;
    void screen_draw(std::int64_t, std::int64_t, std::string_view, std::uint8_t,
                     std::uint8_t) override;
    /** @brief 读回后台页面缓冲并一次写入可见页面；未修改或页面外为空操作。 */
    void screen_flush() override;
    /**
     * @brief 控制台中断处理程序调用：恢复页面与输入模式，不分配、不抛异常。
     * 仅在已登记控制台处理的独立页面期间由宿主中断线程调用。
     */
    void console_interrupt() noexcept;

  private:
    /** @brief 返回当前应写入标准输出的缓冲句柄；独立页面活动时返回页面缓冲。 */
    std::uintptr_t active_output() noexcept;
    /** @brief 返回页面内的绘制目标：已建立后台缓冲时为后台缓冲，否则为可见缓冲。 */
    std::uintptr_t draw_target() noexcept;
    /** @brief 用保存的默认颜色清空指定控制台缓冲的可见区，并把光标移回左上。 */
    void clear_console(std::uintptr_t handle);
    /** @brief 按需查询并缓存标准输入类型，与 read_line 共用同一状态。 */
    void start_input();
    /** @brief 从管道缓冲消费一个完整 UTF-8 码点并映射按键文本。 */
    KeyEvent read_pipe_key(std::uintptr_t handle);
    /** @brief 先消费 UTF-16 缓冲，再临时切换原始模式读取一个控制台按键。 */
    KeyEvent read_console_key(std::uintptr_t handle);
    /** @brief 非阻塞读取一个已缓冲或控制台队列中的按键。 */
    KeyPoll poll_console_key(std::uintptr_t handle);
    /** @brief 非阻塞读取一个管道或文件字节并映射按键文本。 */
    KeyPoll poll_pipe_key(std::uintptr_t handle);
    /**
     * @brief 读取一条控制台输入记录并更新按键状态。
     * @param[in] handle 标准输入句柄。
     * 可返回按键按事件顺序追加到内部待交出缓冲，重复事件按次数展开。
     * @throws IoFailure 读取失败；输入结束时置位结束状态而不抛出。
     */
    void read_console_event(std::uintptr_t handle);
    /** @brief 把当前可用的控制台事件全部更新到按键状态，可返回按键进入缓冲。 */
    void drain_console_events(std::uintptr_t handle);
    /** @brief 清空按下状态与挂起重复；clear_buffer 决定是否丢弃待交出按键文本。 */
    void clear_key_state(bool clear_buffer) noexcept;
    /** @brief 按需查询并记住 QPC 频率。 */
    void start_clock();
    /** @brief 标记后台缓冲的全部行待发布。 */
    void mark_all_rows();
    /** @brief 返回后台缓冲的脏行标记；必要时按行数扩容。 */
    std::vector<std::uint8_t> &dirty_rows(std::size_t rows);
    /**
     * @brief 发布一个控制台按键，并按宿主重复计数缓存尚未返回的重复事件。
     * @param[in] text 本次返回的按键文本。
     * @param[in] repeat 宿主 KEY_EVENT 的重复计数，至少为 1。
     */
    KeyEvent key_with_repeat(std::string text, std::uint32_t repeat);
    /** @brief 恢复页面、光标、属性、输出代码页与输入模式；失败时停止且不抛异常。 */
    void restore_console() noexcept;
    EmergencyFailure &failure_;
    std::wstring working_directory_;
    std::string input_bytes_;
    std::wstring input_wide_;
    bool input_started_{};
    bool input_console_{};
    bool input_end_{};
    std::uintptr_t input_handle_{};
    std::uintptr_t original_output_{};     ///< 进入页面前的活动输出缓冲句柄。
    std::uintptr_t page_output_{};         ///< 可见页面缓冲句柄；0 表示未进入页面。
    std::uintptr_t page_back_{};           ///< 后台页面缓冲句柄；0 表示未建立后台缓冲。
    bool page_dirty_{};                    ///< 后台页面缓冲自上次发布后是否修改过。
    std::size_t page_cells_{};             ///< 发布缓冲当前的单元容量，用于复用分配。
    std::unique_ptr<PagePublishBuffer> page_publish_; ///< 发布用的读回缓冲。
    std::uint16_t original_attributes_{};  ///< 进入页面或首次清屏前保存的控制台属性。
    std::uint32_t original_output_cp_{};   ///< 进入页面前的控制台输出代码页。
    std::uint32_t original_cursor_size_{}; ///< 进入页面前的光标高度百分比。
    std::int16_t original_cursor_x_{};     ///< 进入页面前的光标列。
    std::int16_t original_cursor_y_{};     ///< 进入页面前的光标行。
    bool original_cursor_visible_{};
    bool attributes_saved_{};
    bool cursor_saved_{};
    bool code_page_saved_{};
    bool input_mode_saved_{};
    std::uint32_t saved_input_mode_{};
    std::string repeat_text_;         ///< 按住键产生、尚未返回的重复按键文本。
    std::uint16_t repeat_pending_{};  ///< 尚未返回的重复按键次数。
    std::array<std::string, 256> key_names_{}; ///< 按虚拟键码保存的当前键名；空串表示未按下。
    std::deque<std::string> key_buffer_;      ///< 已从平台取出、等待交出的按键文本。
    std::uint32_t key_high_surrogate_{};      ///< 等待低代理项的高代理项；0 表示没有。
    std::int64_t clock_frequency_{};          ///< QPC 频率；0 表示尚未查询。
    std::int64_t last_now_ms_{};              ///< 最近返回的单调毫秒，保证同一会话不回退。
    bool timer_period_{};                     ///< 页面期间是否已把计时精度提高到 1 ms。
    std::vector<std::uint8_t> page_dirty_rows_{}; ///< 后台缓冲每行是否待发布。
    bool page_dirty_all_{};                   ///< 下次发布是否必须写入全部行。
    std::uint32_t published_columns_{};       ///< 上次成功发布的可见区列数。
    std::uint32_t published_rows_{};          ///< 上次成功发布的可见区行数。
    std::int16_t published_visible_x_{};      ///< 上次发布时的可见页面列起点。
    std::int16_t published_visible_y_{};      ///< 上次发布时的可见页面行起点。
    std::int16_t published_back_x_{};         ///< 上次发布时的后台缓冲列起点。
    std::int16_t published_back_y_{};         ///< 上次发布时的后台缓冲行起点。
    bool control_handler_{}; ///< 是否已登记控制台中断处理。
};
} // namespace myb
