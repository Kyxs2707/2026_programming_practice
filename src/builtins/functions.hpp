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
/** @} */
} // namespace myb
