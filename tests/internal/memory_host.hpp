#pragma once
#include "platform/console_layout.hpp"
#include "platform/host_io.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace myb {
/** @brief 一次内存屏幕绘制记录，保存脚本实际调用的位置、文本与颜色。 */
struct MemoryScreenDraw {
    std::int64_t row;          ///< 0 基行号。
    std::int64_t column;       ///< 0 基起始列号。
    std::string text;          ///< 绘制文本。
    std::uint8_t foreground;   ///< 前景色。
    std::uint8_t background;   ///< 背景色。
};
/** @brief 脚本化按键事件的种类；FocusLost 清空全部按下状态。 */
enum class MemoryKeyKind {
    Key,       ///< 只产生一次可返回按键，不改变按下状态。
    Down,      ///< 按下，更新状态并产生可返回按键。
    Up,        ///< 抬起，只更新状态。
    FocusLost, ///< 窗口失焦，清空全部按下状态。
};
/** @brief 一个脚本化按键事件；text 为键名（字母小写），at 为生效的虚拟毫秒。 */
struct MemoryKeyEvent {
    MemoryKeyKind kind; ///< 事件种类。
    std::string text;   ///< 键名；FocusLost 时为空。
    std::int64_t at{};  ///< 虚拟时钟到达该毫秒后才处理。
};
/**
 * @brief 供内部测试使用的内存宿主，按脚本返回按键并记录屏幕操作。
 *
 * 文件、入口与导入接口与正式宿主语义一致；read_line 默认立即结束。
 * 按键队列按加入顺序消费，耗尽后 read_key 返回 End；屏幕方法只记录调用，
 * 不产生真实终端效果。独立页面内的绘制记入后台缓冲，screen_flush 才提交到
 * 可见画面；相对整帧发布，flush 只提交脏行。虚拟时钟初始为 0，sleep_ms 推进
 * 虚拟时间，因此逐帧测试不依赖真实等待。对象独占保存记录，不持有受管对象。
 */
class MemoryHostIO final : public HostIO {
  public:
    /** @brief 一个屏幕字符单元；combination 文本并入前一单元，宽字符后一格为 continuation。 */
    struct Cell {
        std::string text{" "};        ///< 单元文本；续格为空。
        std::uint8_t foreground{7};   ///< 前景色。
        std::uint8_t background{};    ///< 背景色。
        std::uint8_t width{1};        ///< 显示宽度：1 或 2。
        bool continuation{};          ///< 是否宽字符的后一占位格。
    };
    std::string source;                                   ///< 入口源码字节。
    std::string out, err, entry_path;                     ///< 标准输出、错误与入口路径。
    std::vector<std::pair<std::string, std::string>> files; ///< 导入目标文件。
    std::vector<std::string> imported_paths;              ///< 导入解析出的路径文本。
    std::size_t reads{}, calls{}, import_reads{};         ///< 读行、内置调用与导入次数。
    std::vector<KeyEvent> keys;                           ///< 脚本化 read_key 队列。
    std::vector<MemoryScreenDraw> draws;                  ///< 屏幕绘制调用记录。
    std::vector<MemoryScreenDraw> visible_draws;          ///< 可见画面上的绘制记录。
    std::vector<MemoryScreenDraw> staged_draws;           ///< 后台缓冲上的绘制记录。
    std::size_t key_reads{}, screen_begins{}, screen_ends{}, screen_clears{};
    std::size_t screen_flushes{}, screen_publishes{}; ///< 发布调用与实际提交次数。
    bool screen_active{};    ///< 是否处于独立页面。
    bool screen_dirty{};     ///< 后台缓冲自上次发布后是否修改过。
    bool flush_failure{};    ///< 为 true 时 screen_flush 抛出注入的 [IO] 故障。
    ScreenSize window{80, 25}; ///< 脚本看到的可见窗口尺寸。
    std::deque<MemoryKeyEvent> key_events; ///< 脚本化平台按键事件。
    std::deque<std::string> poll_ready;    ///< 已取出、等待 poll_key/read_key 交出的按键。
    std::vector<std::string> down_keys;    ///< 当前按住的键名。
    bool poll_eof{};                       ///< 为 true 时 poll_key 报告输入结束。
    std::int64_t clock{};                  ///< 虚拟单调毫秒时钟。
    std::vector<std::int64_t> sleeps;      ///< 每次 sleep_ms 请求的毫秒数。
    std::vector<Cell> visible_cells;       ///< 可见画面单元。
    std::vector<Cell> staged_cells;        ///< 后台画面单元。
    std::vector<bool> dirty_rows;          ///< 后台每行是否待发布。
    std::vector<std::vector<std::size_t>> published_row_history; ///< 每次发布写出的行号。
    std::vector<std::vector<std::string>> frame_rows; ///< 每次成功发布后的可见画面快照。
    std::size_t published_cells{};         ///< 累计发布的字符单元数。
    EntryBytes read_entry(std::string_view path) override {
        entry_path = std::string(path);
        return {std::string(path), source};
    }
    EntryBytes read_import(std::string_view path, std::string_view base_directory) override;
    LineStatus read_line(Utf8Sink &) override {
        ++reads;
        return LineStatus::End;
    }
    void read_text(std::string_view, Utf8Sink &) override {
        throw std::logic_error("unexpected read_text");
    }
    void write_text(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected write_text");
    }
    void write_stdout(std::string_view text, bool newline) override {
        out += text;
        if (newline)
            out += '\n';
    }
    void write_stderr(std::string_view text) override {
        err += text;
    }
    KeyEvent read_key() override {
        ++key_reads;
        if (poll_ready.empty() && !key_events.empty())
            drain_events();
        if (!poll_ready.empty()) {
            auto text = std::move(poll_ready.front());
            poll_ready.pop_front();
            return {false, std::move(text)};
        }
        if (keys.empty())
            return {true, {}};
        auto key = std::move(keys.front());
        keys.erase(keys.begin());
        return key;
    }
    KeyPoll poll_key() override {
        if (poll_ready.empty())
            drain_events();
        if (!poll_ready.empty()) {
            auto text = std::move(poll_ready.front());
            poll_ready.pop_front();
            return {KeyStatus::Key, std::move(text)};
        }
        if (poll_eof)
            return {KeyStatus::End, {}};
        return {KeyStatus::None, {}};
    }
    bool key_down(std::string_view key) override {
        drain_events();
        return std::find(down_keys.begin(), down_keys.end(), key) != down_keys.end();
    }
    std::int64_t now_ms() override {
        return clock;
    }
    void sleep_ms(std::int64_t milliseconds) override {
        sleeps.push_back(milliseconds);
        if (milliseconds > 0)
            clock += milliseconds;
    }
    void screen_begin() override {
        if (screen_active)
            return;
        ++screen_begins;
        screen_active = true;
        visible_draws.clear();
        visible_cells.assign(cell_count(), Cell{});
        screen_clear(); // 进入页面时清屏一次，同时把后台缓冲标为待发布。
    }
    void screen_end() noexcept override {
        if (!screen_active)
            return;
        ++screen_ends;
        screen_active = false;
        // 未发布的画面直接丢弃，可见画面保持最后一次发布的内容。
        staged_draws.clear();
        staged_cells.clear();
        dirty_rows.clear();
        screen_dirty = false;
        down_keys.clear(); // 页面退出清空按下状态，与正式宿主一致。
    }
    void screen_clear() override {
        ++screen_clears;
        draws.clear();
        staged_draws.clear();
        if (screen_active) {
            staged_cells.assign(cell_count(), Cell{});
            dirty_rows.assign(window.height, true);
            screen_dirty = true;
        } else {
            visible_draws.clear();
            visible_cells.assign(cell_count(), Cell{});
        }
    }
    ScreenSize screen_size() override {
        return window;
    }
    void screen_draw(std::int64_t row, std::int64_t column, std::string_view text,
                     std::uint8_t foreground, std::uint8_t background) override {
        draws.push_back({row, column, std::string(text), foreground, background});
        auto &target = screen_active ? staged_cells : visible_cells;
        const auto count = apply_draw(target, row, column, text, foreground, background);
        if (screen_active) {
            staged_draws.push_back(draws.back());
            if (count) {
                screen_dirty = true;
                if (row >= 0 && static_cast<std::uint64_t>(row) < dirty_rows.size())
                    dirty_rows[static_cast<std::size_t>(row)] = true;
            }
        } else {
            visible_draws.push_back(draws.back());
        }
    }
    void screen_flush() override {
        ++screen_flushes;
        if (!screen_active || !screen_dirty)
            return;
        if (flush_failure)
            throw IoFailure(ReasonCode::IO, "injected publish failure");
        std::vector<std::size_t> published;
        for (std::size_t row = 0; row < dirty_rows.size(); ++row) {
            if (!dirty_rows[row])
                continue;
            published.push_back(row);
            const auto begin = row * window.width;
            const auto end = begin + window.width;
            if (end <= staged_cells.size() && end <= visible_cells.size())
                std::copy(staged_cells.begin() + static_cast<std::ptrdiff_t>(begin),
                          staged_cells.begin() + static_cast<std::ptrdiff_t>(end),
                          visible_cells.begin() + static_cast<std::ptrdiff_t>(begin));
        }
        published_row_history.push_back(published);
        published_cells += published.size() * window.width;
        visible_draws = staged_draws;
        dirty_rows.assign(window.height, false);
        screen_dirty = false;
        ++screen_publishes;
        frame_rows.push_back(visible_rows());
    }
    /** @brief 把可见画面的一行渲染为文本；末列与末行之外的单元同样参与拼接。 */
    std::string visible_row(std::size_t row) const {
        return render_row(visible_cells, row);
    }
    /** @brief 把可见画面按行渲染为文本数组。 */
    std::vector<std::string> visible_rows() const {
        std::vector<std::string> rows;
        rows.reserve(window.height);
        for (std::uint32_t row = 0; row < window.height; ++row)
            rows.push_back(visible_row(row));
        return rows;
    }

  private:
    /** @brief 返回一屏单元数。 */
    std::size_t cell_count() const {
        return static_cast<std::size_t>(window.width) * window.height;
    }
    /** @brief 处理到当前虚拟时钟为止的脚本化按键事件，把可返回文本移入 poll_ready。 */
    void drain_events() {
        while (!key_events.empty() && key_events.front().at <= clock) {
            auto event = std::move(key_events.front());
            key_events.pop_front();
            switch (event.kind) {
            case MemoryKeyKind::Key:
                poll_ready.push_back(std::move(event.text));
                break;
            case MemoryKeyKind::Down:
                if (!event.text.empty()) {
                    down_keys.push_back(event.text);
                    poll_ready.push_back(event.text);
                }
                break;
            case MemoryKeyKind::Up:
                down_keys.erase(std::remove(down_keys.begin(), down_keys.end(), event.text),
                                down_keys.end());
                break;
            case MemoryKeyKind::FocusLost:
                down_keys.clear();
                break;
            }
        }
    }
    /** @brief 按安全区裁剪并写入一个画面；返回写入的字符单元数。 */
    std::size_t apply_draw(std::vector<Cell> &target, std::int64_t row, std::int64_t column,
                           std::string_view text, std::uint8_t foreground,
                           std::uint8_t background) {
        if (target.size() != cell_count())
            target.assign(cell_count(), Cell{});
        const auto cells = console::clip_line(window, row, column, text);
        for (const auto &cell : cells) {
            const auto index = static_cast<std::size_t>(row) * window.width + cell.column;
            if (index >= target.size())
                continue;
            auto &unit = target[index];
            unit.text = cell.text;
            unit.width = static_cast<std::uint8_t>(cell.width);
            unit.foreground = foreground;
            unit.background = background;
            unit.continuation = false;
            if (cell.width == 2 && index + 1 < target.size()) {
                auto &next = target[index + 1];
                next.text.clear();
                next.width = 1;
                next.foreground = foreground;
                next.background = background;
                next.continuation = true;
            }
        }
        return cells.size();
    }
    /** @brief 拼接一个画面行；宽字符续格跳过，空白单元保留空格。 */
    std::string render_row(const std::vector<Cell> &cells, std::size_t row) const {
        std::string text;
        const auto begin = row * window.width;
        const auto end = begin + window.width;
        if (end > cells.size())
            return text;
        for (auto index = begin; index < end; ++index) {
            if (!cells[index].continuation)
                text += cells[index].text;
        }
        return text;
    }
};
} // namespace myb
