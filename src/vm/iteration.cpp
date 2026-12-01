#include "vm/vm.hpp"
#include "runtime/text_builder.hpp"
#include "source/utf8.hpp"
#include <algorithm>
#include <limits>

namespace myb {
namespace {
/**
 * @brief 判断值是否仍是不可变区间的元素，按左闭右开与步长符号比较。
 * @pre range.step 非零；创建入口保证该条件。比较本身不溢出。
 */
bool range_contains(const RangeObject &range, std::int64_t value) noexcept {
    return range.step > 0 ? value < range.end : value > range.end;
}
/**
 * @brief 前进一个步长并判断新值是否仍在区间内，避免有符号中间结果溢出。
 * @param[in,out] current 当前值；新值通过检查时写回，否则保持不变。
 * @return 新值仍是区间元素时返回 true；加法结果超出 Int64 或越过端点时为 false。
 * 加法的数学结果超出 Int64 必然越过端点到区间外，因此按正常结束处理。
 */
bool advance_range(const RangeObject &range, std::int64_t &current) noexcept {
    std::int64_t next = 0;
    if (__builtin_add_overflow(current, range.step, &next))
        return false;
    if (!range_contains(range, next))
        return false;
    current = next;
    return true;
}
} // namespace
void VM::ensure_iterations(std::size_t required, ErrorSite site) {
    const auto capacity = iterations_.capacity(), limit = iterations_.max_size();
    if (required <= capacity)
        return;
    if (required > limit)
        fail(site, FailureDomain::Resource, ReasonCode::Capacity,
             "iteration record capacity exceeded");
    const auto grown = capacity > limit - capacity / 2 ? limit : capacity + capacity / 2;
    try {
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::IterationRecords);
#endif
        iterations_.reserve(std::min(limit, std::max({required, grown, std::size_t{16}})));
    } catch (const std::bad_alloc &) {
        first_.record_first({FailureDomain::Resource, ReasonCode::Allocation, site.span});
        throw;
    }
}
void VM::begin_iteration(IterationSiteId id) {
    auto &frame = frames_.back();
    const auto &unit = program_->units[frame.unit_id];
    const ErrorSite site{first_, unit.locations[frame.executing_ip]};
    if (!frame.sp || id >= unit.iterations.size())
        invalid();
    const auto top = frame.operand_base + frame.sp - 1;
    const auto source = store_.value(top);
    const auto array = std::get_if<ArrayRef>(&source.data);
    const auto range = std::get_if<RangeRef>(&source.data);
    if (!array && !range && !std::holds_alternative<StringRef>(source.data))
        fail(site, FailureDomain::Runtime, ReasonCode::Type,
             "iteration source must be Array, String or Range");
    if (array && array->ptr->active_iteration_count == std::numeric_limits<std::size_t>::max())
        fail(site, FailureDomain::Resource, ReasonCode::Capacity,
             "active array iteration count exceeded");
    if (iterations_.size() == iterations_.max_size())
        fail(site, FailureDomain::Resource, ReasonCode::Capacity,
             "iteration record capacity exceeded");
    ensure_iterations(iterations_.size() + 1, site);
    // 区间不登记数组计数，也不在提交时展开元素；首值仍由来源对象计算。
    std::int64_t current = 0;
    bool done = false;
    if (range) {
        current = range->ptr->start;
        done = !range_contains(*range->ptr, current);
    }
    // 来源仍由原操作数保护；容量就绪后发布记录、接管计数并消费来源，期间无分配。
    iterations_.push_back(
        {frames_.size() - 1, id, source, 0, array != nullptr, current, done});
    if (array)
        ++array->ptr->active_iteration_count;
    store_.clear(top, top + 1);
    --frame.sp;
}
bool VM::next_iteration(IterationSiteId id) {
    auto &frame = frames_.back();
    const auto &unit = program_->units[frame.unit_id];
    const ErrorSite site{first_, unit.locations[frame.executing_ip]};
    if (iterations_.empty() || iterations_.back().frame_index != frames_.size() - 1 ||
        iterations_.back().site != id || id >= unit.iterations.size())
        invalid();
    auto &record = iterations_.back();
    const auto slot = unit.iterations[id].slot;
    if (slot >= unit.local_count || store_.state(frame.base + slot) != BindingState::Dormant)
        invalid();
    RootedValue result(roots_);
    std::size_t next;
    if (const auto array = std::get_if<ArrayRef>(&record.source.data)) {
        if (record.cursor >= array->ptr->elements.size())
            return false;
        result.set(array->ptr->elements[record.cursor]);
        next = record.cursor + 1;
    } else if (const auto string = std::get_if<StringRef>(&record.source.data)) {
        const auto &text = string->ptr->utf8;
        if (record.cursor == text.size())
            return false;
        const auto decoded = utf8::decode_one(text, record.cursor);
        if (!decoded)
            fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid String payload");
        next = record.cursor + decoded->width;
        TextBuilder builder(heap_);
        builder.append({text.data() + record.cursor, decoded->width});
        // 分配期间来源仍属于记录根；结果发布到本轮局部之前由独立输出根保护。
        heap_.make_string(std::move(builder), result);
    } else if (const auto range = std::get_if<RangeRef>(&record.source.data)) {
        if (record.done)
            return false;
        // 区间每轮现算，不建表；本轮值先写结果根，再推进到下一轮候选值。
        result.set(Value{record.current});
        record.done = !advance_range(*range->ptr, record.current);
        next = record.cursor;
    } else {
        invalid();
    }
    store_.value(frame.base + slot) = result.get();
    store_.state(frame.base + slot) = BindingState::Initialized;
    record.cursor = next;
    return true;
}
void VM::end_iteration(IterationSiteId id) noexcept {
    if (iterations_.empty() || frames_.empty() ||
        iterations_.back().frame_index != frames_.size() - 1 || iterations_.back().site != id) {
        first_.record_first({FailureDomain::Internal, ReasonCode::Invariant, {}});
        return;
    }
    unwind_iterations(iterations_.size() - 1);
}
void VM::unwind_iterations(std::size_t base) noexcept {
    while (iterations_.size() > base) {
        const auto &record = iterations_.back();
        if (record.registered) {
            auto array = std::get_if<ArrayRef>(&record.source.data);
            if (array && array->ptr->active_iteration_count)
                --array->ptr->active_iteration_count;
            else
                first_.record_first({FailureDomain::Internal, ReasonCode::Invariant, {}});
        }
        iterations_.pop_back();
    }
}
} // namespace myb
