#include "builtins/functions.hpp"
#include "runtime/display.hpp"
#include "runtime/decimal_codec.hpp"
#include "runtime/graph_copy.hpp"
#include "runtime/text_builder.hpp"
#include "runtime/value_ops.hpp"
#include <stdexcept>
#include <cmath>

namespace myb {
namespace {
/** @brief 将受控解析错误映射为转换错误，try 入口仅把这两类结果转为 null。 */
template <class T>
void parsed_result(NativeContext &context, const NumericParseResult<T> &parsed, bool optional,
                   RootedValue &out, std::string_view builtin, std::string_view target) {
    if (parsed.value) {
        out.set(Value{*parsed.value});
        return;
    }
    if (optional) {
        out.set(Value{NullValue{}});
        return;
    }
    std::string message(builtin);
    if (parsed.error == NumericParseError::Range) {
        message += " String is outside ";
        message += target;
        message += " range";
    } else {
        message += " cannot parse String as ";
        message += target;
    }
    fail({context.failure, context.span}, FailureDomain::Runtime,
         parsed.error == NumericParseError::Range ? ReasonCode::Range : ReasonCode::Type, message);
}
[[noreturn]] void conversion_type_error(NativeContext &context, Value value,
                                        std::string_view builtin, std::string_view expected) {
    std::string message(builtin);
    message += " expects ";
    message += expected;
    message += ", got ";
    message += value_kind_name(value);
    fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type, message);
}
} // namespace

void builtin_int(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    if (std::holds_alternative<std::int64_t>(args[0].data)) {
        out.set(args[0]);
        return;
    }
    if (const auto number = std::get_if<double>(&args[0].data)) {
        const double truncated = std::trunc(*number);
        // 上界 2^63 必须排除；Int64 最大值转成 double 已经舍入至该上界。
        if (!std::isfinite(truncated) || truncated < -0x1p63 || truncated >= 0x1p63)
            fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Range,
                 "Float64 is outside Int64 range");
        out.set(Value{static_cast<std::int64_t>(truncated)});
        return;
    }
    if (const auto text = std::get_if<StringRef>(&args[0].data)) {
        parsed_result(context, DecimalCodec::parse_int(text->ptr->utf8), false, out, "int()",
                      "Int64");
        return;
    }
    conversion_type_error(context, args[0], "int()", "Int64, Float64 or String");
}

void builtin_float(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    if (std::holds_alternative<double>(args[0].data)) {
        out.set(args[0]);
        return;
    }
    if (const auto number = std::get_if<std::int64_t>(&args[0].data)) {
        out.set(Value{static_cast<double>(*number)});
        return;
    }
    if (const auto text = std::get_if<StringRef>(&args[0].data)) {
        parsed_result(context,
                      DecimalCodec::parse_float(text->ptr->utf8, ParseMode::Conversion), false, out,
                      "float()", "Float64");
        return;
    }
    conversion_type_error(context, args[0], "float()", "Float64, Int64 or String");
}

void builtin_try_int(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    if (const auto text = std::get_if<StringRef>(&args[0].data)) {
        parsed_result(context, DecimalCodec::parse_int(text->ptr->utf8), true, out, "try_int()",
                      "Int64");
        return;
    }
    conversion_type_error(context, args[0], "try_int()", "String");
}

void builtin_try_float(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    if (const auto text = std::get_if<StringRef>(&args[0].data)) {
        parsed_result(context,
                      DecimalCodec::parse_float(text->ptr->utf8, ParseMode::Conversion), true, out,
                      "try_float()", "Float64");
        return;
    }
    conversion_type_error(context, args[0], "try_float()", "String");
}

void builtin_assert(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const auto condition = std::get_if<bool>(&args[0].data);
    const auto message = std::get_if<StringRef>(&args[1].data);
    if (!condition || !message)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type,
             "assert expects Bool and String");
    if (!*condition)
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Assertion,
             message->ptr->utf8);
    out.set(Value{NullValue{}});
}

void builtin_deep_copy(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    try {
        deep_copy(context.heap, context.roots, args[0], out);
    } catch (const std::bad_alloc &) {
        fail({context.failure, context.span}, FailureDomain::Resource, ReasonCode::Allocation,
             "deep copy workspace allocation failed");
    } catch (const std::length_error &) {
        fail({context.failure, context.span}, FailureDomain::Resource, ReasonCode::Capacity,
             "deep copy workspace capacity exceeded");
    }
}
void builtin_str(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    TextBuilder text(context.heap);
    display(args[0], text, {context.failure, context.span});
    context.heap.make_string(std::move(text), out);
}
void builtin_range(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    if (args.empty() || args.size() > 3)
        fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid range argument count");
    // 数量和类型都在构造对象前检查，失败时输出根保留原值。
    for (const auto &argument : args) {
        if (std::holds_alternative<std::int64_t>(argument.data))
            continue;
        std::string message = "range expects Int64 arguments, got ";
        message += value_kind_name(argument);
        fail(site, FailureDomain::Runtime, ReasonCode::Type, message);
    }
    const auto start = args.size() == 1 ? std::int64_t{0} : std::get<std::int64_t>(args[0].data);
    const auto end = std::get<std::int64_t>(args[args.size() == 1 ? 0 : 1].data);
    const auto step = args.size() == 3 ? std::get<std::int64_t>(args[2].data) : std::int64_t{1};
    if (step == 0)
        fail(site, FailureDomain::Runtime, ReasonCode::Range, "range step must not be zero");
    context.heap.make_range(start, end, step, out);
}
void builtin_sqrt(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    double value = 0.0;
    if (const auto number = std::get_if<double>(&args[0].data)) {
        value = *number;
    } else if (const auto integer = std::get_if<std::int64_t>(&args[0].data)) {
        value = static_cast<double>(*integer);
    } else {
        conversion_type_error(context, args[0], "sqrt()", "Int64 or Float64");
    }
    // 负零不小于零，保留 sqrt(-0.0) 的符号；负值没有实数结果。
    if (value < 0.0)
        fail(site, FailureDomain::Runtime, ReasonCode::Arithmetic,
             "sqrt is undefined for negative values");
    out.set(Value{std::sqrt(value)});
}
void builtin_rand_int(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    const auto low = std::get_if<std::int64_t>(&args[0].data);
    const auto high = std::get_if<std::int64_t>(&args[1].data);
    if (!low || !high)
        fail(site, FailureDomain::Runtime, ReasonCode::Type, "rand_int() expects Int64 arguments");
    if (*low > *high)
        fail(site, FailureDomain::Runtime, ReasonCode::Range, "rand_int() requires low <= high");
    out.set(Value{context.runtime.rand_int(*low, *high)});
}
void builtin_seed(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const auto value = std::get_if<std::int64_t>(&args[0].data);
    if (!value)
        conversion_type_error(context, args[0], "seed()", "Int64");
    context.runtime.seed(static_cast<std::uint64_t>(*value));
    out.set(Value{NullValue{}});
}
} // namespace myb
