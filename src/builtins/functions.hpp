#pragma once
#include "builtins/registry.hpp"

namespace myb {
/**
 * @brief 按 NativeFn 协议执行固定内置，实参由调用者保活，成功时写入已登记的输出根。
 * 各回调借用 context 和 args 至返回；分配与文本增长可能触发 GC，
 * 中间结果由回调登记临时根，输出交接前调用者保持参数和输出根有效。
 * @throws Failure 参数检查、程序 I/O、资源或内部契约失败。
 * @throws std::bad_alloc 宿主工作区分配失败，由执行边界分类。
 * @{
 */
void builtin_print(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_write(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_len(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_append(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_insert(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_pop(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_remove_at(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_deep_copy(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_read_line(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_int(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_float(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_str(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_try_int(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_try_float(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_assert(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_read_text(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_write_text(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_split(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_join(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_trim(NativeContext &, std::span<const Value>, RootedValue &);
void builtin_split_lines(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 按 1、2 或 3 个 Int64 实参构造不可变 Range，端点左闭右开。
 * 1 个参数按 range(0, end, 1) 处理；2 个参数步长为 1；3 个参数显式给出步长。
 * @throws Failure 实参不是 Int64、步长为零或对象分配失败。
 */
void builtin_range(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 计算非负数值的平方根，Int64 先提升为 Float64。
 * @throws Failure 实参不是 Int64/Float64，或值为负（Runtime/Arithmetic）。
 */
void builtin_sqrt(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 返回闭区间 [low, high] 内的均匀伪随机 Int64，使用会话级序列状态。
 * @throws Failure 实参不是 Int64（Runtime/Type），或 low > high（Runtime/Range）。
 */
void builtin_rand_int(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 重置会话级伪随机序列状态，返回 null；相同种子产生相同序列。
 * @throws Failure 实参不是 Int64（Runtime/Type）。
 */
void builtin_seed(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 阻塞读取一个按键并返回文本，输入结束时返回 null。
 * @throws Failure 宿主控制台读取失败（Runtime/IO），或管道输入非法 UTF-8（Runtime/Encoding）。
 */
void builtin_read_key(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 进入独立页面并保存可恢复的终端状态，返回 null；非控制台为空操作。
 * @throws Failure 控制台模式、缓冲创建或切换失败（Runtime/IO）。
 */
void builtin_screen_begin(NativeContext &, std::span<const Value>, RootedValue &);
/** @brief 恢复进入页面前的终端状态，返回 null；未进入页面与重复调用为空操作。 */
void builtin_screen_end(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 用默认颜色清空可见区并把光标移回左上，返回 null；非控制台为空操作。
 * @throws Failure 控制台清屏或光标定位失败（Runtime/IO）。
 */
void builtin_screen_clear(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 返回当前可见窗口的 `[宽, 高]` 两个 Int64，至少为 1；非控制台返回 `[80, 25]`。
 * @throws Failure 尺寸查询失败（Runtime/IO）。
 */
void builtin_screen_size(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 在 0 基位置用 0–15 前景/背景色绘制一行文本，裁剪且不换行，返回 null。
 * @throws Failure 实参类型错误（Runtime/Type）、颜色或文本控制字符越界（Runtime/Range）、
 * 控制台绘制失败（Runtime/IO）；非控制台完成参数检查后为空操作。
 */
void builtin_screen_draw(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 把后台缓冲的当前画面一次性发布到可见页面，返回 null。
 * 页面外、非控制台与未修改过时为空操作。
 * @throws Failure 读回后台缓冲或写入可见页面失败（Runtime/IO）。
 */
void builtin_screen_flush(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 非阻塞读取一个按键并返回文本；没有事件或输入结束都返回 null。
 * @throws Failure 宿主控制台读取失败（Runtime/IO），或管道输入非法 UTF-8（Runtime/Encoding）。
 */
void builtin_poll_key(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 返回查询瞬间给定键名是否按住；未知键名返回 false，非控制台恒为 false。
 * @throws Failure 实参不是 String（Runtime/Type），或控制台事件读取失败（Runtime/IO）。
 */
void builtin_key_down(NativeContext &, std::span<const Value>, RootedValue &);
/** @brief 返回单调毫秒时钟 Int64；同一会话内不回退。 */
void builtin_now_ms(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 至少等待给定毫秒并返回 null；0 只让出执行机会。
 * @throws Failure 实参不是 Int64（Runtime/Type）、为负数（Runtime/Range）或等待失败（Runtime/IO）。
 */
void builtin_sleep_ms(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 按终端显示列宽返回文本宽度 Int64：CJK 等 2 列、组合符 0 列、其余 1 列。
 * @throws Failure 实参不是 String（Runtime/Type），或文本含 U+0000–U+001F/U+007F（Runtime/Range）。
 */
void builtin_text_width(NativeContext &, std::span<const Value>, RootedValue &);
/** @} */
} // namespace myb
