#include "builtins/functions.hpp"
#include <limits>

namespace myb {
namespace {
ArrayRef array_value(Value value, ErrorSite site) {
    if (const auto array = std::get_if<ArrayRef>(&value.data))
        return *array;
    fail(site, FailureDomain::Runtime, ReasonCode::Type, "array operation requires Array");
}
/**
 * @brief 转换负索引，读取仅接受现有元素，插入额外接受末尾非负位置。
 * @pre length 可表示为 Int64；空数组仅允许插入位置零。
 */
std::size_t array_position(Value value, std::size_t length, bool insertion, ErrorSite site) {
    const auto integer = std::get_if<std::int64_t>(&value.data);
    if (!integer)
        fail(site, FailureDomain::Runtime, ReasonCode::Type, "array index must be Int64");
    const auto n = static_cast<std::int64_t>(length);
    if (*integer < -n || *integer > n || (!insertion && *integer == n))
        fail(site, FailureDomain::Runtime, ReasonCode::Range, "array index out of range");
    return static_cast<std::size_t>(*integer < 0 ? *integer + n : *integer);
}
void check_mutation(ArrayRef array, ErrorSite site) {
    if (array.ptr->active_iteration_count)
        fail(site, FailureDomain::Runtime, ReasonCode::IterationMutation,
             "cannot change array length during iteration");
}
/**
 * @brief 完成容量检查和受保护扩容后插入值，成功才发布长度变化。
 * @pre 数组和值在调用期间有效；位置已检查且活动遍历计数为零。
 * 扩容可能触发 GC，临时根同时保护数组和值；扩容后重新获取元素位置。
 */
void insert_value(NativeContext &context, ArrayRef array, std::size_t index, Value value,
                  RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    RootedValue receiver(context.roots, Value{array}), item(context.roots, value);
    if (array.ptr->elements.size() ==
        static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()))
        fail(site, FailureDomain::Resource, ReasonCode::Capacity, "array length exceeds Int64");
    context.heap.reserve_array(array, array.ptr->elements.size() + 1);
    auto &elements = array.ptr->elements;
    elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(index), item.get());
    out.set(Value{NullValue{}});
}
/**
 * @brief 计算不可变区间的元素个数，用无符号差值避免中间减法溢出。
 * @pre range.step 非零；端点由创建入口保证为 Int64。
 * @return 已检查不超过 Int64 上限的元素个数。
 * @throws Failure 元素个数超过 Int64 上限时报告范围错误。
 */
std::size_t range_length(const RangeObject &range, ErrorSite site) {
    std::uint64_t count = 0;
    if (range.step > 0) {
        if (range.start < range.end) {
            const auto span = static_cast<std::uint64_t>(range.end) -
                              static_cast<std::uint64_t>(range.start);
            const auto step = static_cast<std::uint64_t>(range.step);
            count = span / step + (span % step ? 1 : 0);
        }
    } else if (range.start > range.end) {
        const auto span = static_cast<std::uint64_t>(range.start) -
                          static_cast<std::uint64_t>(range.end);
        // 对最小步长取反会溢出有符号范围，用无符号取负得到 2^63。
        const auto step = std::uint64_t{0} - static_cast<std::uint64_t>(range.step);
        count = span / step + (span % step ? 1 : 0);
    }
    if (count > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
        fail(site, FailureDomain::Runtime, ReasonCode::Range, "range length exceeds Int64");
    return static_cast<std::size_t>(count);
}
} // namespace
void builtin_len(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    std::size_t length;
    if (const auto array = std::get_if<ArrayRef>(&args[0].data))
        length = array->ptr->elements.size();
    else if (const auto string = std::get_if<StringRef>(&args[0].data))
        length = string->ptr->codepoint_count;
    else if (const auto range = std::get_if<RangeRef>(&args[0].data))
        length = range_length(*range->ptr, {context.failure, context.span});
    else
        fail({context.failure, context.span}, FailureDomain::Runtime, ReasonCode::Type,
             "len requires Array, String or Range");
    out.set(Value{static_cast<std::int64_t>(length)});
}
void builtin_append(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    const auto array = array_value(args[0], site);
    check_mutation(array, site);
    auto &elements = array.ptr->elements;
    // 容量足够时不扩容、不触发 GC，两个实参仍由调用者操作数根保活，可直接复制元素。
    if (elements.size() < elements.capacity()) {
        if (elements.size() ==
            static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()))
            fail(site, FailureDomain::Resource, ReasonCode::Capacity, "array length exceeds Int64");
        elements.push_back(args[1]);
        out.set(Value{NullValue{}});
        return;
    }
    insert_value(context, array, elements.size(), args[1], out);
}
void builtin_insert(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    const auto array = array_value(args[0], site);
    const auto index = array_position(args[1], array.ptr->elements.size(), true, site);
    check_mutation(array, site);
    insert_value(context, array, index, args[2], out);
}
void builtin_pop(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    const auto array = array_value(args[0], site);
    if (array.ptr->elements.empty())
        fail(site, FailureDomain::Runtime, ReasonCode::Range, "pop requires nonempty Array");
    check_mutation(array, site);
    // 结果根先接管移出对象，再撤销原数组槽位的可达边。
    out.set(array.ptr->elements.back());
    array.ptr->elements.pop_back();
}
void builtin_remove_at(NativeContext &context, std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    const auto array = array_value(args[0], site);
    const auto index = array_position(args[1], array.ptr->elements.size(), false, site);
    check_mutation(array, site);
    out.set(array.ptr->elements[index]);
    array.ptr->elements.erase(array.ptr->elements.begin() + static_cast<std::ptrdiff_t>(index));
}
} // namespace myb
