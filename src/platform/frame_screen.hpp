#pragma once
#include "platform/host_io.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace myb {
/**
 * @brief 无头字符单元屏幕，维护可见与后台画面并按控制台安全区规则绘制。
 *
 * 尺寸在构造时固定；单元只保存文本与宽字符占位，不保存颜色。
 * begin 之后绘制只改后台，flush 才提交到可见画面；end 丢弃未发布内容。
 * 对象不访问真实控制台，可供帧记录宿主和内部测试复用。
 */
class FrameScreen final {
  public:
    /**
     * @brief 建立指定尺寸的空白屏幕。
     * @param[in] size 可见区列数与行数，须落在 frame_contract 的范围内。
     * @throws std::length_error 尺寸为 0、超过单项上限或总单元数超过上限。
     * @throws std::bad_alloc 单元容器分配失败。
     */
    explicit FrameScreen(ScreenSize size);
    /** @brief 进入页面并清空可见与后台画面；已激活时为空操作。 */
    void begin();
    /** @brief 退出页面并丢弃后台画面；未激活时为空操作。 */
    void end() noexcept;
    /** @brief 返回是否处于页面。 */
    bool active() const noexcept { return active_; }
    /** @brief 返回构造时的可见区尺寸。 */
    ScreenSize size() const noexcept { return size_; }
    /** @brief 用空白填充后台并标记待发布；页面外为空操作。 */
    void clear();
    /**
     * @brief 按 console_layout 的裁剪规则把一行文本写入后台。
     * @param[in] row 0 基行号。
     * @param[in] column 0 基起始列号，可为负。
     * @param[in] text 合法 UTF-8 单行文本。
     *
     * 颜色由调用方校验，本模型不保存颜色；页面外为空操作。
     * @throws std::bad_alloc 单元文本分配失败。
     */
    void draw(std::int64_t row, std::int64_t column, std::string_view text);
    /**
     * @brief 提交后台画面到可见画面。
     * @return 后台自上次发布后是否有修改并已提交。
     */
    bool flush();
    /** @brief 把可见画面渲染为按行排列的文本；每行去掉行尾 U+0020。 */
    std::vector<std::string> visible_rows() const;
    /**
     * @brief 把当前可见画面渲染为完整帧记录。
     * @param[in] number 1 基帧序号。
     * @return UTF-8 帧头、固定 H 行内容与换行，不含文件头。
     */
    std::string render_frame(std::uint64_t number) const;

  private:
    /** @brief 一个视图单元；宽字符的右半格为 continuation。 */
    struct Cell {
        std::string text{" "};   ///< 单元文本；空白单元为一个空格。
        std::uint8_t width{1};   ///< 显示宽度：1 或 2。
        bool continuation{};     ///< 是否为宽字符的右半格。
    };
    /** @brief 返回一屏单元数。 */
    std::size_t cell_count() const noexcept;
    /** @brief 渲染指定可见行并去掉行尾 U+0020。 */
    std::string render_row(std::uint32_t row) const;
    ScreenSize size_;
    std::vector<Cell> visible_;
    std::vector<Cell> staged_;
    bool active_{};
    bool dirty_{};
};
} // namespace myb
