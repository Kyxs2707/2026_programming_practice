#include "builtins/functions.hpp"
#include "platform/console_layout.hpp"
#include "runtime/text_builder.hpp"
namespace myb {
namespace {
/** @brief 将宿主 I/O 原因映射为当前 MYB 调用处的运行失败。 */
[[noreturn]] void runtime_io(NativeContext &context, const IoFailure &failure) {
    fail({context.failure, context.span}, FailureDomain::Runtime, failure.reason(),
         failure.what(), failure.os_code());
}
/** @brief 检查并借用实参中的 Int64，类型不符报 [Type]。 */
std::int64_t integer_argument(const Value &value, NativeContext &context, const char *message) {
    if (const auto integer = std::get_if<std::int64_t>(&value.data))
        return *integer;
    fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type, message);
}
/** @brief 检查并借用实参中的 String 字节，类型不符报 [Type]。 */
std::string_view string_argument(const Value &value, NativeContext &context, const char *message) {
    if (const auto string = std::get_if<StringRef>(&value.data))
        return string->ptr->utf8;
    fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type, message);
}
/** @brief 检查文本是否含控制字符；含 U+0000–U+001F 或 U+007F 时报 [Range]。 */
void check_text(std::string_view text, NativeContext &context, const char *message) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto codepoint = console::decode(text, offset);
        if (!codepoint)
            return; // 字符串发布入口已保证 UTF-8 合法，此处只防御宿主内存损坏。
        if (codepoint->value <= 0x1f || codepoint->value == 0x7f)
            fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Range,
                 message);
        offset += codepoint->bytes;
    }
}
/** @brief 按 console_layout 的显示宽度规则累加文本列数；输入为合法 UTF-8。 */
std::int64_t display_columns(std::string_view text) {
    std::int64_t columns = 0;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto codepoint = console::decode(text, offset);
        if (!codepoint)
            break; // 字符串入口已保证 UTF-8 合法，非法残留不参与宽度计算。
        columns += console::display_width(codepoint->value);
        offset += codepoint->bytes;
    }
    return columns;
}
/** @brief 检查颜色实参落在 0–15，越界报 [Range]。 */
std::uint8_t color_argument(std::int64_t value, NativeContext &context) {
    if (value < 0 || value > 15)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Range,
             "screen color must be between 0 and 15");
    return static_cast<std::uint8_t>(value);
}
} // namespace
void builtin_read_key(NativeContext &context, std::span<const Value>, RootedValue &result) {
    KeyEvent key{};
    try {
        key = context.io.read_key();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    if (key.end) {
        result.set(Value{NullValue{}});
        return;
    }
    TextBuilder text(context.heap);
    text.append(std::span<const char>(key.text.data(), key.text.size()));
    context.heap.make_string(std::move(text), result);
}
void builtin_screen_begin(NativeContext &context, std::span<const Value>, RootedValue &result) {
    try {
        context.io.screen_begin();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_screen_end(NativeContext &context, std::span<const Value>, RootedValue &result) {
    context.io.screen_end();
    result.set(Value{NullValue{}});
}
void builtin_screen_clear(NativeContext &context, std::span<const Value>, RootedValue &result) {
    try {
        context.io.screen_clear();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_screen_size(NativeContext &context, std::span<const Value>, RootedValue &out) {
    ScreenSize size{};
    try {
        size = context.io.screen_size();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    context.heap.make_array(2, out);
    const auto array = std::get<ArrayRef>(out.get().data);
    array.ptr->elements.push_back(Value{static_cast<std::int64_t>(size.width)});
    array.ptr->elements.push_back(Value{static_cast<std::int64_t>(size.height)});
}
void builtin_screen_draw(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto row = integer_argument(args[0], context, "screen_draw requires Int64 row");
    const auto column = integer_argument(args[1], context, "screen_draw requires Int64 column");
    const auto text = string_argument(args[2], context, "screen_draw requires String text");
    const auto fg = color_argument(integer_argument(args[3], context,
                                                    "screen_draw requires Int64 foreground"),
                                   context);
    const auto bg = color_argument(integer_argument(args[4], context,
                                                    "screen_draw requires Int64 background"),
                                   context);
    check_text(text, context, "screen text contains control character");
    try {
        context.io.screen_draw(row, column, text, fg, bg);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_screen_flush(NativeContext &context, std::span<const Value>, RootedValue &result) {
    try {
        context.io.screen_flush();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_poll_key(NativeContext &context, std::span<const Value>, RootedValue &result) {
    KeyPoll poll{};
    try {
        poll = context.io.poll_key();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    // 没有可返回事件与输入结束都返回 null，脚本用同一个判断结束轮询。
    if (poll.status != KeyStatus::Key) {
        result.set(Value{NullValue{}});
        return;
    }
    TextBuilder text(context.heap);
    text.append(std::span<const char>(poll.text.data(), poll.text.size()));
    context.heap.make_string(std::move(text), result);
}
void builtin_key_down(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto key = string_argument(args[0], context, "key_down requires String key");
    bool down = false;
    try {
        down = context.io.key_down(key);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{down});
}
void builtin_now_ms(NativeContext &context, std::span<const Value>, RootedValue &result) {
    std::int64_t milliseconds = 0;
    try {
        milliseconds = context.io.now_ms();
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{milliseconds});
}
void builtin_sleep_ms(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto milliseconds =
        integer_argument(args[0], context, "sleep_ms requires Int64 milliseconds");
    if (milliseconds < 0)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Range,
             "sleep_ms requires non-negative milliseconds");
    try {
        context.io.sleep_ms(milliseconds);
    } catch (const IoFailure &failure) {
        runtime_io(context, failure);
    }
    result.set(Value{NullValue{}});
}
void builtin_text_width(NativeContext &context, std::span<const Value> args, RootedValue &result) {
    const auto text = string_argument(args[0], context, "text_width requires String text");
    check_text(text, context, "text_width text contains control character");
    result.set(Value{display_columns(text)});
}
} // namespace myb
