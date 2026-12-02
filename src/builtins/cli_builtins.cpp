#include "builtins/functions.hpp"
#include "runtime/text_builder.hpp"
#include <span>
#include <string>

namespace myb {
void builtin_args(NativeContext &context, std::span<const Value>, RootedValue &out) {
    RootedValue result(context.roots);
    // 先按参数数量预留数组容量；逐项创建字符串期间数组与当前字符串分别保活。
    context.heap.make_array(context.arguments.size(), result);
    const auto array = std::get<ArrayRef>(result.get().data);
    for (const auto &argument : context.arguments) {
        TextBuilder text(context.heap);
        text.append(std::span<const char>(argument.data(), argument.size()));
        RootedValue part(context.roots);
        context.heap.make_string(std::move(text), part);
        array.ptr->elements.push_back(part.get());
    }
    out.set(result.get());
}
} // namespace myb
