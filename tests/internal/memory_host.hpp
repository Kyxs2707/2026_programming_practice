#pragma once
#include "platform/host_io.hpp"
#include <cstdint>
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
/**
 * @brief 供内部测试使用的内存宿主，按脚本返回按键并记录屏幕操作。
 *
 * 文件、入口与导入接口与正式宿主语义一致；read_line 默认立即结束。
 * 按键队列按加入顺序消费，耗尽后 read_key 返回 End；屏幕方法只记录调用，
 * 不产生真实终端效果。对象独占保存记录，不持有受管对象。
 */
class MemoryHostIO final : public HostIO {
  public:
    std::string source;                                   ///< 入口源码字节。
    std::string out, err, entry_path;                     ///< 标准输出、错误与入口路径。
    std::vector<std::pair<std::string, std::string>> files; ///< 导入目标文件。
    std::vector<std::string> imported_paths;              ///< 导入解析出的路径文本。
    std::size_t reads{}, calls{}, import_reads{};         ///< 读行、内置调用与导入次数。
    std::vector<KeyEvent> keys;                           ///< 脚本化按键队列。
    std::vector<MemoryScreenDraw> draws;                  ///< 屏幕绘制记录。
    std::size_t key_reads{}, screen_begins{}, screen_ends{}, screen_clears{};
    bool screen_active{};    ///< 是否处于独立页面。
    ScreenSize window{80, 25}; ///< 脚本看到的可见窗口尺寸。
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
        if (keys.empty())
            return {true, {}};
        auto key = std::move(keys.front());
        keys.erase(keys.begin());
        return key;
    }
    void screen_begin() override {
        if (screen_active)
            return;
        ++screen_begins;
        screen_active = true;
        screen_clear();
    }
    void screen_end() noexcept override {
        if (!screen_active)
            return;
        ++screen_ends;
        screen_active = false;
    }
    void screen_clear() override {
        ++screen_clears;
        draws.clear();
    }
    ScreenSize screen_size() override {
        return window;
    }
    void screen_draw(std::int64_t row, std::int64_t column, std::string_view text,
                     std::uint8_t foreground, std::uint8_t background) override {
        draws.push_back({row, column, std::string(text), foreground, background});
    }
};
} // namespace myb
