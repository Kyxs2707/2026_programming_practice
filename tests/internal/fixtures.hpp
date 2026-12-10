#pragma once
#include "bytecode/program.hpp"
#include "memory_host.hpp"
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace myb {
/**
 * @brief 把 import 路径按基准目录解析为归一化路径，供内存宿主定位虚拟文件。
 *
 * 与 Windows 宿主语义一致：绝对路径忽略基准目录；相对路径拼接基准目录；
 * 折叠 "." 与 ".." 段并统一使用 '/' 分隔符，不做大小写或短名规范化。
 * @param[in] path import 路径字面量的解码文本。
 * @param[in] base_directory 导入方文件所在目录；空串按当前目录处理。
 * @return 归一化路径；结果为空时返回 "."。
 */
std::string resolve_import_path(std::string_view path, std::string_view base_directory);
/** @brief 独占保存一次会话的退出状态、原始输出字节与调用计数，供内部测试断言。 */
struct TestRun {
    int exit_code{};
    std::string stdout_bytes, stderr_bytes;
    std::optional<FailureHeader> failure;
    std::vector<std::string> call_names;
    std::size_t stdin_reads{}, native_calls{};
    std::size_t import_reads{};              ///< read_import 调用次数。
    std::vector<std::string> imported_paths; ///< read_import 依次解析出的路径文本。
    std::vector<MemoryScreenDraw> screen_draws; ///< 屏幕绘制记录，顺序同脚本调用。
    std::vector<MemoryScreenDraw> visible_draws; ///< 可见画面上的绘制记录。
    std::vector<MemoryScreenDraw> staged_draws;  ///< 后台缓冲上的绘制记录。
    std::size_t key_reads{}, screen_begins{}, screen_ends{}, screen_clears{};
    std::size_t screen_flushes{}, screen_publishes{}; ///< 发布调用与实际提交次数。
    bool screen_active{};       ///< 会话结束时是否仍处于独立页面。
    bool screen_dirty{};        ///< 会话结束时后台缓冲是否仍未发布。
    ScreenSize screen_size{};   ///< 脚本看到的可见窗口尺寸。
    std::int64_t clock{};       ///< 会话结束时的虚拟毫秒时钟。
    std::vector<std::int64_t> sleeps; ///< 每次 sleep_ms 请求的毫秒数。
    std::vector<std::vector<std::size_t>> published_rows; ///< 每次发布写出的行号。
    std::size_t published_cells{}; ///< 累计发布的字符单元数。
    std::vector<std::vector<std::string>> frames; ///< 每次成功发布后的可见画面。
    std::vector<std::string> visible_rows; ///< 会话结束时可见画面的逐行文本。
};
/**
 * @brief 使用内存 HostIO 运行真实 Session 的内部测试辅助对象。
 *
 * 每次 compile、run、check 都替换内部会话，之前借用的程序及其视图随之失效。
 * add_import_file 登记的文件对随后创建的每个会话生效。
 */
class VmFixture {
  public:
    VmFixture();
    ~VmFixture();
    /** @brief 登记一个导入目标文件；路径先归一化，供 read_import 按解析结果查找。 */
    void add_import_file(std::string path, std::string source);
    /** @brief 追加一个脚本化按键；队列耗尽后 read_key 返回 End。 */
    void push_key(std::string text);
    /** @brief 按 UTF-8 码点把一段文本拆成逐个按键加入队列。 */
    void push_keys(std::string_view text);
    /** @brief 追加一次脚本化按下事件；poll_key 返回该键并更新 key_down 状态。 */
    void push_key_down(std::string text);
    /** @brief 追加一次脚本化抬起事件；只更新 key_down 状态。 */
    void push_key_up(std::string text);
    /** @brief 在虚拟时钟到达 at_ms 时追加一次按下事件。 */
    void push_key_down_at(std::string text, std::int64_t at_ms);
    /** @brief 在虚拟时钟到达 at_ms 时追加一次抬起事件。 */
    void push_key_up_at(std::string text, std::int64_t at_ms);
    /** @brief 在虚拟时钟到达 at_ms 时追加失焦事件。 */
    void push_focus_lost_at(std::int64_t at_ms);
    /** @brief 追加一个只产生可返回按键、不改变按下状态的脚本化事件。 */
    void push_key_event(std::string text);
    /** @brief 追加失焦事件；处理时清空全部按下状态。 */
    void push_focus_lost();
    /** @brief 设置会话开始时的虚拟毫秒时钟；sleep_ms 在其上推进。 */
    void set_clock(std::int64_t milliseconds);
    /** @brief 让 poll_key 在脚本化事件耗尽后报告输入结束。 */
    void set_poll_eof() { poll_eof_ = true; }
    /** @brief 设置脚本看到的可见窗口尺寸；每次新会话沿用该尺寸。 */
    void set_screen_size(std::uint32_t width, std::uint32_t height);
    /** @brief 让此后会话的 screen_flush 抛出注入的 [IO] 故障，用于检查发布失败映射。 */
    void fail_screen_flush() { flush_failure_ = true; }
    /** @brief 创建新会话并编译源码，返回借用的已核验程序；失败直接传播异常。 */
    const CompiledProgram &compile(std::string_view);
    /** @brief 创建新会话执行源码，返回独立保存的结果和调用计数。 */
    TestRun run(std::string_view);
    /** @brief 创建新会话检查源码，记录输出与计数以验证检查模式没有执行副作用。 */
    TestRun check(std::string_view);

  private:
    struct State;
    TestRun execute(std::string_view, bool);
    std::unique_ptr<State> state_;
    std::vector<std::pair<std::string, std::string>> import_files_;
    std::vector<KeyEvent> keys_;
    std::vector<MemoryKeyEvent> key_events_;
    ScreenSize window_{80, 25};
    std::int64_t clock_{};
    bool poll_eof_{};
    bool flush_failure_{}; ///< 为 true 时后续会话的 screen_flush 抛出 [IO] 故障。
};
} // namespace myb
