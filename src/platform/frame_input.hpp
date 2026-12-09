#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace myb {
/** @brief 输入脚本中的一个按键动作。 */
enum class FrameInputAction {
    Down, ///< 进入按住状态，并在事件时间交出一个可返回按键。
    Up,   ///< 只退出按住状态，不交出按键。
    Tap,  ///< 只交出一个可返回按键，不改变按住状态。
};
/** @brief 输入脚本中的一个按键事件，按虚拟毫秒排序。 */
struct FrameInputEvent {
    std::int64_t at{};                              ///< 虚拟毫秒，非负。
    FrameInputAction action{FrameInputAction::Tap}; ///< 动作。
    std::string key;                                ///< 规范化后的键名。
};
/** @brief 输入脚本解析失败的分类，用于生成稳定的用法错误文本。 */
enum class FrameInputErrorKind {
    Fields,    ///< 字段数量不是三个。
    Time,      ///< 时间不是非负十进制 Int64。
    TimeOrder, ///< 时间小于前一个事件。
    Key,       ///< 键名不是已知命名键或单个可打印码点。
    Action,    ///< 动作不是 down、up 或 tap。
};
/** @brief 输入脚本解析失败的位置与分类；行号从 1 开始。 */
struct FrameInputError {
    std::size_t line{};                    ///< 出错行号，1 基。
    FrameInputErrorKind kind{};            ///< 失败分类。
};
/**
 * @brief 解析 UTF-8 输入脚本，追加按时间不减排列的按键事件。
 *
 * 每行格式为 `时间 键名 动作`；字段以空格或制表符分隔，首尾空白忽略。
 * 以 `#` 开头的行与空行忽略。时间为非负十进制 Int64；动作只接受
 * down、up、tap；键名为已知命名键、规范化为小写的 ASCII 字母，或
 * 单个可打印 UTF-8 码点。同一行时刻的事件保持文件顺序。
 *
 * @param[in] text 已按 UTF-8 校验的脚本文本，借用至调用结束。
 * @param[out] events 成功时替换为解析结果；失败时清空。
 * @param[out] error 失败时写入首个错误的行号与分类。
 * @return 全部行解析成功时为 true；失败时为 false 且不保留部分结果。
 * @throws std::bad_alloc 事件存储分配失败。
 */
bool parse_frame_input(std::string_view text, std::vector<FrameInputEvent> &events,
                       FrameInputError &error);
/**
 * @brief 返回解析失败分类的固定说明，用于用法错误文本。
 * @param[in] kind 失败分类。
 * @return 具有静态存储期的说明，不含文件与行号。
 */
std::string_view frame_input_error_message(FrameInputErrorKind kind) noexcept;
} // namespace myb
