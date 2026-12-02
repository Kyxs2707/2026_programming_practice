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
 * @brief 返回入口文件之后的脚本参数副本；每次调用创建独立数组。
 * @throws Failure 宿主分配或受管对象创建失败。
 */
void builtin_args(NativeContext &, std::span<const Value>, RootedValue &);
/**
 * @brief 按行写出字符串数组，每个元素后追加一个 LF，创建或覆盖文件。
 * @throws Failure 元素不是 String 或文件操作失败。
 */
void builtin_write_lines(NativeContext &, std::span<const Value>, RootedValue &);
/** @brief 追加 UTF-8 文本，不存在时创建文件；不自动加换行。 */
void builtin_append_text(NativeContext &, std::span<const Value>, RootedValue &);
/** @brief 判断路径是否为常规文件，目录与缺失路径返回 false。 */
void builtin_file_exists(NativeContext &, std::span<const Value>, RootedValue &);
/** @brief 返回常规文件的字节数，超过 Int64 上限报容量错误。 */
void builtin_file_size(NativeContext &, std::span<const Value>, RootedValue &);
/** @} */
} // namespace myb
