#include "builtins/functions.hpp"
#include "runtime/display.hpp"
#include "runtime/text_builder.hpp"
#include <cstdint>
#include <limits>
#include <vector>

namespace myb {
namespace {
/**
 * @brief 显示单个参数并写入标准输出，成功时将 null 写入输出根。
 * @pre args 含一个由 VM 操作数区保活的值，result 已登记于 context.roots。
 * 文本缓冲增长可能触发 GC，参数根须覆盖显示及写入；宿主写入失败直接传播异常。
 */
void output(NativeContext &context, std::span<const Value> args, RootedValue &result, bool newline) {
    TextBuilder text(context.heap);
    display(args[0], text, {context.failure, context.span});
    try {
        context.io.write_stdout(text.bytes(), newline);
    } catch (const IoFailure &failure) {
        fail({context.failure, context.span}, FailureDomain::Runtime, failure.reason(),
             failure.what(), failure.os_code());
    }
    result.set(Value{NullValue{}});
}
/** @brief 检查并借用 VM 实参保护的 String 字节；借用持续至回调结束。 */
std::string_view string_argument(const Value &value, NativeContext &context) {
    const auto string = std::get_if<StringRef>(&value.data);
    if (!string)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type,
             "text I/O requires String arguments");
    return string->ptr->utf8;
}
/** @brief 将宿主 I/O 原因映射为当前 MYB 调用处的运行失败。 */
[[noreturn]] void runtime_io(NativeContext &context, const IoFailure &failure) {
    fail({context.failure, context.span}, FailureDomain::Runtime, failure.reason(),
         failure.what(), failure.os_code());
}
} // namespace
void builtin_print(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    output(context, args, result, true);
}
void builtin_write(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    output(context, args, result, false);
}
void builtin_read_line(NativeContext &context, std::span<const Value>, RootedValue &result) {
    TextBuilder text(context.heap);
    try {
        if (context.io.read_line(text) == LineStatus::End) {
            result.set(Value{NullValue{}});
            return;
        }
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    context.heap.make_string(std::move(text), result);
}
void builtin_read_text(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto path = string_argument(args[0], context);
    TextBuilder text(context.heap);
    try {
        context.io.read_text(path, text);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    context.heap.make_string(std::move(text), result);
}
void builtin_write_text(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto path = string_argument(args[0], context);
    const auto text = string_argument(args[1], context);
    try {
        context.io.write_text(path, text);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_write_lines(NativeContext &context, std::span<const Value> args,
                         RootedValue &result) {
    const auto path = string_argument(args[0], context);
    const auto array = std::get_if<ArrayRef>(&args[1].data);
    if (!array)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type,
             "write_lines requires an Array of String lines");
    // 先完成全部元素检查，再交给宿主创建或截断文件；视图借用 VM 保活的字符串对象。
    std::vector<std::string_view> lines;
    lines.reserve(array->ptr->elements.size());
    for (const auto &element : array->ptr->elements) {
        const auto text = std::get_if<StringRef>(&element.data);
        if (!text)
            fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type,
                 "write_lines requires an Array of String lines");
        lines.push_back(text->ptr->utf8);
    }
    try {
        context.io.write_text_lines(path, lines);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_append_text(NativeContext &context, std::span<const Value> args,
                         RootedValue &result) {
    const auto path = string_argument(args[0], context);
    const auto text = string_argument(args[1], context);
    try {
        context.io.append_text(path, text);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_file_exists(NativeContext &context, std::span<const Value> args,
                         RootedValue &result) {
    const auto path = string_argument(args[0], context);
    bool exists = false;
    try {
        exists = context.io.file_exists(path);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{exists});
}
void builtin_file_size(NativeContext &context, std::span<const Value> args,
                       RootedValue &result) {
    const auto path = string_argument(args[0], context);
    std::uint64_t size = 0;
    try {
        size = context.io.file_size(path);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    if (size > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        fail({context.failure, context.span}, FailureDomain::Resource, ReasonCode::Capacity,
             "file size exceeds Int64");
    result.set(Value{static_cast<std::int64_t>(size)});
}
} // namespace myb
