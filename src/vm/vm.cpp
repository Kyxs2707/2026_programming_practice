#include "vm/vm.hpp"
#include "runtime/value_ops.hpp"
#include "runtime/sequence_ops.hpp"
#include <algorithm>
#include <cassert>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>
#ifdef MYB_TEST_HOOKS
#include "test_hooks.hpp"
#endif
namespace myb {
#ifdef MYB_OPCODE_STATS
namespace {
constexpr std::size_t kOpcodeCount = static_cast<std::size_t>(Op::ITER_END) + 1;
constexpr std::array<const char *, kOpcodeCount> kOpcodeNames = {
    "CONST", "DUP", "SWAP", "DUP2", "ROT3", "ROT4", "DROP",
    "DECL_LOCAL", "DECL_GLOBAL", "LOAD_LOCAL", "LOAD_GLOBAL",
    "STORE_LOCAL", "STORE_GLOBAL", "CLEAR_LOCALS", "UNARY", "BINARY",
    "COMPARE", "CHECK_BOOL", "JUMP", "JUMP_FALSE", "JUMP_TRUE",
    "JUMP_IF_FALSE_COMPARE", "JUMP_IF_FALSE_COMPARE_LOCAL", "PRECALL", "CALL", "RETURN", "HALT",
    "BUILD_ARRAY",
    "CHECK_STRUCT", "CHECK_FIELD", "BUILD_STRUCT", "GET_FIELD", "GET_INDEX", "GET_INDEX_LOCAL",
    "GET_SLICE", "SET_FIELD", "SET_INDEX", "SET_INDEX_LOCAL", "SWAP_INDEX_LOCAL", "INC_LOCAL", "DEC_LOCAL",
    "ITER_BEGIN", "ITER_NEXT", "ITER_END"};
/** @brief 返回整次执行共用的操作码计数表；只由统计构建引用。 */
std::array<std::uint64_t, kOpcodeCount> &opcode_counts() {
    static std::array<std::uint64_t, kOpcodeCount> counts{};
    return counts;
}
/** @brief 把非零计数按操作码声明顺序写到 stderr，供 tools/opcode_stats.py 汇总。 */
void report_opcode_counts() {
    const auto &counts = opcode_counts();
    for (std::size_t index = 0; index < counts.size(); ++index) {
        if (counts[index] != 0)
            std::fprintf(stderr, "opcode %s %llu\n", kOpcodeNames[index],
                         static_cast<unsigned long long>(counts[index]));
    }
}
} // namespace
#endif
VM::VM(Heap &heap, RootRegistry &roots, HostIO &io, EmergencyFailure &first,
       const BuiltinRegistry &builtins, RuntimeServices &runtime,
       std::vector<CallTraceEntry> *trace) noexcept
    : heap_(heap), roots_(roots), io_(io), first_(first), builtins_(builtins), runtime_(runtime),
      globals_(roots), root_set_(roots, this, trace_values), trace_(trace) {}
void VM::trace_values(void *self, Marker &marker) {
    auto &vm = *static_cast<VM *>(self);
    for (const auto &record : vm.iterations_)
        marker.mark(record.source);
    for (const auto &frame : vm.frames_) {
        for (auto i = frame.base; i < frame.operand_base; ++i)
            if (vm.store_.state(i) == BindingState::Initialized)
                marker.mark(vm.store_.value(i));
        for (std::size_t i = 0; i < frame.sp; ++i)
            marker.mark(vm.store_.value(frame.operand_base + i));
    }
}
[[noreturn]] void VM::invalid() {
    fail({first_, {}}, FailureDomain::Internal, ReasonCode::Invariant, "invalid VM state");
}
void VM::push(Value value) {
    auto &frame = frames_.back();
    if (frame.sp >= frame.region_end - frame.operand_base)
        invalid();
    store_.value(frame.operand_base + frame.sp) = value;
    ++frame.sp;
}
const CallSite &VM::call_site(const CodeUnit &unit, std::uint32_t index) {
    if (index >= unit.calls.size())
        invalid();
    return unit.calls[index];
}
const LocalCompare &VM::local_compare(const CodeUnit &unit, std::uint32_t index) {
    if (index >= unit.local_compares.size())
        invalid();
    return unit.local_compares[index];
}
const SwapSite &VM::swap_site(const CodeUnit &unit, std::uint32_t index) {
    if (index >= unit.swap_sites.size())
        invalid();
    return unit.swap_sites[index];
}
const StructSchema &VM::construction_schema(const CodeUnit &unit, std::uint32_t id,
                                           ErrorSite site) const {
    if (id >= unit.constructions.size() || unit.constructions[id].type >= program_->names.size())
        fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid construction plan");
    return execution_index_.schema(unit.constructions[id].type, site);
}
std::size_t VM::field_slot(const StructSchema &schema, NameId name, ErrorSite site) const {
    return execution_index_.field_slot(schema, name, site);
}
[[noreturn]] void VM::name_read_error(NameId name, ErrorSite site) const {
    if (!program_ || name >= program_->names.size())
        fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid name reference");
    const auto &text = program_->names[name];
    switch (execution_index_.kind(name, site)) {
    case ResolvedNameKind::UserFunction:
        fail(site, FailureDomain::Runtime, ReasonCode::Name,
             "function name '" + text + "' is not a value; call it instead");
    case ResolvedNameKind::Builtin:
        fail(site, FailureDomain::Runtime, ReasonCode::Name,
             "builtin name '" + text + "' is not a value; call it instead");
    case ResolvedNameKind::Structure:
        fail(site, FailureDomain::Runtime, ReasonCode::Name,
             "structure name '" + text + "' is not a value; construct it instead");
    case ResolvedNameKind::BaseType:
        fail(site, FailureDomain::Runtime, ReasonCode::Name,
             "type name '" + text + "' is not a value");
    case ResolvedNameKind::Other:
        fail(site, FailureDomain::Runtime, ReasonCode::Name, "undeclared variable");
    }
    fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid resolved name kind");
}
[[noreturn]] void VM::name_write_error(NameId name, ErrorSite site) const {
    if (!program_ || name >= program_->names.size())
        fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid name reference");
    const auto &text = program_->names[name];
    if (execution_index_.kind(name, site) == ResolvedNameKind::Other)
        fail(site, FailureDomain::Runtime, ReasonCode::Name, "undeclared variable");
    fail(site, FailureDomain::Runtime, ReasonCode::Name,
         "cannot assign to protected name '" + text + "'");
}
void VM::precheck(const CallSite &call, ErrorSite site) const {
    const auto &target = execution_index_.call(call.target, site);
    if (target.kind == CallTargetKind::Missing)
        fail(site, FailureDomain::Runtime, ReasonCode::Name, "unknown call target");
    // 用户函数精确匹配实参数量；内置按描述接受的数量范围检查。
    const auto accepted = target.kind == CallTargetKind::User
        ? program_->functions[target.function_index].arity == call.arity
        : target.builtin->accepts(call.arity);
    if (!accepted)
        fail(site, FailureDomain::Runtime, ReasonCode::Type, "wrong number of arguments");
}
void VM::ensure_frames(std::size_t required, ErrorSite site) {
    const auto capacity = frames_.capacity(), limit = frames_.max_size();
    if (required <= capacity)
        return;
    if (required > limit)
        fail(site, FailureDomain::Resource, ReasonCode::Capacity, "VM frame capacity exceeded");
    const auto grown = capacity > limit - capacity / 2 ? limit : capacity + capacity / 2;
    try {
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::VmFrames);
#endif
        frames_.reserve(std::min(limit, std::max({required, grown, std::size_t{16}})));
    } catch (const std::bad_alloc &) {
        first_.record_first({FailureDomain::Resource, ReasonCode::Allocation, site.span});
        throw;
    }
}
VM::RefreshMode VM::prepare_call(std::uint32_t id, ErrorSite site) {
    const auto parent_index = frames_.size() - 1;
    // 内置分支不改变帧表与值区，借用父帧即可；用户分支在发布子帧前保存所需标量。
    const auto &parent = frames_[parent_index];
    const auto &call = call_site(program_->units[parent.unit_id], id);
    // PRECALL 已在实参求值前检查目标与数量；核验器保证 CALL 与它配对，这里只保留内部不变量。
    if (parent.sp < call.arity)
        invalid();
    const auto &resolved = execution_index_.call(call.target, site);
    if (resolved.kind == CallTargetKind::User) {
        const auto &function = program_->functions[resolved.function_index];
        if (function.unit >= program_->units.size())
            invalid();
        const auto &unit = program_->units[function.unit];
        if (unit.local_count < call.arity || unit.parameter_count != call.arity)
            invalid();
        // 子帧发布会使帧表增长并可能搬移当前元素，发布前先取出父帧标量。
        const auto parent_sp = parent.sp;
        const auto parent_operand_base = parent.operand_base;
        const auto parent_region_end = parent.region_end;
        const auto parent_call_ip = parent.executing_ip;
        const auto parent_unit = parent.unit_id;
        Frame child;
        child.unit_id = function.unit;
        child.function_id = resolved.function_index;
        child.base = parent_region_end;
        child.operand_base = checked_region_end(child.base, unit.local_count,
                                                std::numeric_limits<std::size_t>::max(), first_);
        child.region_end = checked_region_end(child.operand_base, unit.max_operand,
                                              std::numeric_limits<std::size_t>::max(), first_);
        child.caller_arg_base = parent_sp - call.arity;
        child.caller_call_ip = parent_call_ip;
        child.iteration_base = iterations_.size();
        // 准备期间只保存索引，父sp与实参根保持不变。
        store_.ensure(child.region_end, site);
        ensure_frames(frames_.size() + 1, site);
        store_.clear(child.base, child.region_end);
        for (std::size_t i = 0; i < call.arity; ++i) {
            store_.value(child.base + i) =
                store_.value(parent_operand_base + child.caller_arg_base + i);
            store_.state(child.base + i) = BindingState::Initialized;
        }
        frames_.push_back(child); // 容量准备成功后无分配发布，子参数根先接管。
        frames_[parent_index].sp = child.caller_arg_base;
        store_.clear(parent_operand_base + child.caller_arg_base,
                     parent_operand_base + parent_sp);
        return function.unit == parent_unit ? RefreshMode::FrameOnly : RefreshMode::Full;
    }
    if (resolved.kind != CallTargetKind::Builtin || !resolved.builtin)
        invalid();
    const auto &target = *resolved.builtin;
    if (!target.invoke)
        fail(site, FailureDomain::Internal, ReasonCode::Invariant,
             "builtin callback is not implemented");
    const auto parent_sp = parent.sp;
    const auto base = parent.operand_base + parent_sp - call.arity;
    RootedValue result(roots_);
    NativeContext context{heap_, roots_, io_, first_, *site.span, runtime_};
    // native期间禁止VM扩容，实参在回调及GC期间仍属于父帧有效栈。
    invoke_builtin(target, context, std::span<const Value>(&store_.value(base), call.arity), result);
    store_.clear(base, base + call.arity);
    frames_.back().sp = parent_sp - call.arity;
    push(result.get());
    return RefreshMode::None;
}
bool VM::return_to_caller(const Value &result) {
    if (frames_.size() < 2)
        invalid();
    const auto child = frames_.back();
    unwind_iterations(child.iteration_base);
    // 子帧区域在下一次 prepare_call 发布子帧前统一清理；当前帧弹出后不再参与根扫描。
    frames_.pop_back();
    const auto same_unit = frames_.back().unit_id == child.unit_id;
    frames_.back().sp = child.caller_arg_base;
    push(result);
    return same_unit;
}
void VM::capture_trace() noexcept {
    if (!trace_)
        return;
    try {
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::DiagnosticSnapshot);
#endif
        std::vector<CallTraceEntry> entries;
        entries.reserve(frames_.empty() ? 0 : frames_.size() - 1);
        for (auto index = frames_.size(); index > 1; --index) {
            const auto &frame = frames_[index - 1];
            if (!frame.function_id)
                continue;
            const auto &function = program_->functions.at(*frame.function_id);
            const auto &caller = frames_[index - 2];
            entries.push_back({program_->names.at(function.name),
                               program_->units.at(caller.unit_id).locations.at(frame.caller_call_ip)});
        }
        *trace_ = std::move(entries);
    } catch (...) {
        // 诊断分配失败只省略链，不替换已有首错。
    }
}
std::optional<SourceSpan> VM::current_location() const noexcept {
    if (!program_ || frames_.empty())
        return {};
    const auto &frame = frames_.back();
    if (frame.unit_id >= program_->units.size())
        return {};
    const auto &locations = program_->units[frame.unit_id].locations;
    if (frame.executing_ip >= locations.size())
        return {};
    return locations[frame.executing_ip];
}
void VM::execute(const CompiledProgram &program) {
    if (!frames_.empty() || program.top_unit >= program.units.size())
        invalid();
    program_ = &program;
#ifdef MYB_OPCODE_STATS
    opcode_counts().fill(0);
#endif
    if (trace_)
        trace_->clear();
    try {
        execution_index_.prepare(program, builtins_, first_);
        const auto &top = program.units[program.top_unit];
        Frame top_frame;
        top_frame.unit_id = program.top_unit;
        top_frame.operand_base = top.local_count;
        top_frame.region_end = checked_region_end(top.local_count, top.max_operand,
                                                  std::numeric_limits<std::size_t>::max(), first_);
        store_.ensure(std::max<std::size_t>(1, top_frame.region_end), {first_, {}});
        ensure_frames(1, {first_, {}});
        frames_.push_back(top_frame);
        Frame *frame = &frames_.back();
        const CodeUnit *unit = &program.units[frame->unit_id];
        const Instruction *code = unit->instructions.data();
        const Instruction *code_end = code + unit->instructions.size();
        const SourceSpan *locations = unit->locations.data();
        const Value *constants = unit->constants.data();
        Value *values = store_.data();
        BindingState *states = store_.state_data();
        // CALL/RETURN 改变活动帧或值区；之后按单元是否变化重新取得借用。
        const auto refresh_full = [&] {
            frame = &frames_.back();
            unit = &program.units[frame->unit_id];
            code = unit->instructions.data();
            code_end = code + unit->instructions.size();
            locations = unit->locations.data();
            constants = unit->constants.data();
            values = store_.data();
            states = store_.state_data();
        };
        const auto refresh_frame = [&] {
            frame = &frames_.back();
            values = store_.data();
            states = store_.state_data();
        };
        const auto make_site = [&] { return ErrorSite{first_, locations[frame->executing_ip]}; };
        const auto value = [&](std::size_t index) -> Value & { return values[index]; };
        const auto state = [&](std::size_t index) -> BindingState & { return states[index]; };
        const auto push_value = [&](Value item) {
            assert(frame->sp < frame->region_end - frame->operand_base);
            values[frame->operand_base + frame->sp] = item;
            ++frame->sp;
        };
        // 栈深、槽位与操作数容量已由核验器保证；Debug 构建用断言保留生成缺陷检查。
        const auto need = [&](std::size_t count) {
            assert(frame->sp >= count);
            (void)count;
        };
        const auto local = [&](std::uint32_t slot) {
            assert(slot < unit->local_count);
            return frame->base + slot;
        };
        // 融合指令与 INC_LOCAL 共用同一内部检查：编译器只在词法上已初始化的局部上生成，
        // 这里保留检查以防产物损坏；错误位置取当前指令，正常程序不会到达。
        const auto initialized_local = [&](std::uint32_t slot) {
            const auto index = local(slot);
            const auto binding = state(index);
            if (binding != BindingState::Initialized) {
                if (binding == BindingState::Dormant)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Name,
                         "undeclared variable");
                fail(make_site(), FailureDomain::Runtime, ReasonCode::Uninitialized,
                     "uninitialized variable");
            }
            return index;
        };
        // 操作数槽的绑定状态恒为 Dormant，出栈只需清除值。
        const auto clear_operands = [&](std::size_t begin, std::size_t finish) {
            for (auto i = begin; i < finish; ++i) {
                assert(states[i] == BindingState::Dormant);
                values[i] = Value{NullValue{}};
            }
        };
        const auto drop = [&] {
            assert(frame->sp > 0);
            --frame->sp;
            clear_operands(frame->operand_base + frame->sp, frame->operand_base + frame->sp + 1);
        };
        for (;;) {
            if (code + frame->next_ip >= code_end)
                invalid();
            frame->executing_ip = frame->next_ip++;
            const auto ins = code[frame->executing_ip];
#ifdef MYB_OPCODE_STATS
            ++opcode_counts()[static_cast<std::size_t>(ins.op)];
#endif
            const auto top_index = frame->operand_base + frame->sp;
            switch (ins.op) {
            case Op::CONST:
                push_value(constants[ins.a]);
                break;
            case Op::DUP:
                need(1);
                push_value(value(top_index - 1));
                break;
            case Op::SWAP: {
                need(2);
                std::swap(value(top_index - 2), value(top_index - 1));
                break;
            }
            case Op::DUP2: {
                need(2);
                // 先取值再依次压入，避免值区写入覆盖尚未复制的第二项。
                const auto first = value(top_index - 2);
                const auto second = value(top_index - 1);
                push_value(first);
                push_value(second);
                break;
            }
            case Op::ROT3: {
                need(3);
                // a,b,c → c,a,b：保留 a 的副本后整体上移。
                const auto a = value(top_index - 3);
                value(top_index - 3) = value(top_index - 1);
                value(top_index - 1) = value(top_index - 2);
                value(top_index - 2) = a;
                break;
            }
            case Op::ROT4: {
                need(4);
                // a,b,c,d → d,a,b,c：保留 d 的副本后整体上移。
                const auto d = value(top_index - 1);
                value(top_index - 1) = value(top_index - 2);
                value(top_index - 2) = value(top_index - 3);
                value(top_index - 3) = value(top_index - 4);
                value(top_index - 4) = d;
                break;
            }
            case Op::DROP:
                drop();
                break;
            case Op::DECL_LOCAL: {
                auto index = local(ins.a);
                if (state(index) != BindingState::Dormant)
                    invalid();
                state(index) = BindingState::Uninitialized;
                break;
            }
            case Op::DECL_GLOBAL:
                globals_.declare(ins.a, make_site());
                break;
            case Op::LOAD_LOCAL: {
                const auto index = local(ins.a);
                const auto binding = state(index);
                if (binding == BindingState::Initialized) {
                    push_value(value(index));
                    break;
                }
                if (binding == BindingState::Dormant)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Name,
                         "undeclared variable");
                fail(make_site(), FailureDomain::Runtime, ReasonCode::Uninitialized,
                     "uninitialized variable");
                break;
            }
            case Op::LOAD_GLOBAL:
                if (!globals_.contains(ins.a))
                    name_read_error(ins.a, make_site());
                push_value(globals_.load(ins.a, make_site()));
                break;
            case Op::STORE_LOCAL: {
                need(1);
                auto index = local(ins.a);
                if (state(index) == BindingState::Dormant)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Name,
                         "undeclared variable");
                value(index) = value(top_index - 1);
                state(index) = BindingState::Initialized;
                drop();
                break;
            }
            case Op::STORE_GLOBAL:
                need(1);
                if (!globals_.contains(ins.a))
                    name_write_error(ins.a, make_site());
                globals_.store(ins.a, value(top_index - 1), make_site());
                drop();
                break;
            case Op::CLEAR_LOCALS:
                if (ins.a > unit->local_count || ins.b > unit->local_count - ins.a)
                    invalid();
                store_.clear_states(frame->base + ins.a, frame->base + ins.a + ins.b);
                break;
            case Op::UNARY:
                need(1);
                value(top_index - 1) =
                    ValueOps::unary(static_cast<UnaryOp>(ins.a), value(top_index - 1),
                                    make_site());
                break;
            case Op::BINARY: {
                need(2);
                const auto &lhs = value(top_index - 2);
                const auto &rhs = value(top_index - 1);
                // 两个 Int64 的加减乘不分配受管结果，直接复用同一标量语义辅助。
                if (const auto a = std::get_if<std::int64_t>(&lhs.data)) {
                    if (const auto b = std::get_if<std::int64_t>(&rhs.data)) {
                        if (auto fast = binary_int64(static_cast<BinaryOp>(ins.a), *a, *b,
                                                     make_site)) {
                            value(top_index - 2) = *fast;
                            drop();
                            break;
                        }
                    }
                }
                // 运算可能分配受管结果，两个原操作数始终保留在有效操作数根中。
                RootedValue result(roots_);
                ValueOps(heap_, roots_)
                    .binary(static_cast<BinaryOp>(ins.a), value(top_index - 2),
                            value(top_index - 1), make_site(), result);
                // 结果经 RootedValue 写入左槽后才 drop 右槽；这段交接不增长 VM 存储或触发 GC。
                value(top_index - 2) = result.get();
                drop();
                break;
            }
            case Op::COMPARE: {
                need(2);
                const auto &lhs = value(top_index - 2);
                const auto &rhs = value(top_index - 1);
                if (const auto a = std::get_if<std::int64_t>(&lhs.data)) {
                    if (const auto b = std::get_if<std::int64_t>(&rhs.data)) {
                        if (auto fast = compare_int64(static_cast<CompareOp>(ins.a), *a, *b)) {
                            value(top_index - 2) = *fast;
                            drop();
                            break;
                        }
                    }
                }
                const auto result =
                    ValueOps::compare(static_cast<CompareOp>(ins.a), value(top_index - 2),
                                      value(top_index - 1), make_site());
                value(top_index - 2) = result;
                drop();
                break;
            }
            case Op::BUILD_ARRAY: {
                need(ins.a);
                RootedValue result(roots_);
                heap_.make_array(ins.a, result);
                auto &elements = std::get<ArrayRef>(result.get().data).ptr->elements;
                for (std::size_t i = top_index - ins.a; i < top_index; ++i)
                    elements.push_back(value(i));
                clear_operands(top_index - ins.a, top_index);
                frame->sp -= ins.a;
                push_value(result.get());
                break;
            }
            case Op::CHECK_STRUCT: {
                const auto &schema = construction_schema(*unit, ins.a, make_site());
                const auto &plan = execution_index_.construction(frame->unit_id, ins.a, make_site());
                if (plan.status != ConstructionStatus::Ready) {
                    if (plan.status == ConstructionStatus::FieldSetMismatch) {
                        std::string message;
                        switch (plan.mismatch) {
                        case FieldSetMismatch::Missing:
                            if (plan.mismatch_field >= schema.fields.size())
                                invalid();
                            message = "missing construction field '" +
                                      schema.fields[plan.mismatch_field].name + "'";
                            break;
                        case FieldSetMismatch::Unknown:
                        case FieldSetMismatch::Duplicate:
                            if (!program_ || plan.mismatch_field >= program_->names.size())
                                invalid();
                            message = plan.mismatch == FieldSetMismatch::Unknown
                                          ? "unknown construction field '"
                                          : "duplicate construction field '";
                            message += program_->names[plan.mismatch_field];
                            message += "'";
                            break;
                        case FieldSetMismatch::None:
                            break;
                        }
                        if (!message.empty())
                            fail(make_site(), FailureDomain::Runtime, ReasonCode::Type, message);
                    }
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Type,
                         "construction fields must match structure declaration exactly");
                }
                break;
            }
            case Op::CHECK_FIELD: {
                need(1);
                const auto &schema = construction_schema(*unit, ins.a, make_site());
                const auto &plan = execution_index_.construction(frame->unit_id, ins.a, make_site());
                if (plan.status != ConstructionStatus::Ready || ins.b >= plan.slots.size())
                    invalid();
#ifdef MYB_TEST_HOOKS
                TestHooks::record_execution_work(TestHooks::ExecutionWork::FieldCandidate);
#endif
                const auto slot = plan.slots[ins.b];
                value(top_index - 1) = ValueOps::check_field_value(
                    schema.fields[slot].type, schema.fields[slot].name,
                    value(top_index - 1), make_site());
                break;
            }
            case Op::BUILD_STRUCT: {
                const auto &schema = construction_schema(*unit, ins.a, make_site());
                const auto &plan = execution_index_.construction(frame->unit_id, ins.a, make_site());
                if (plan.status != ConstructionStatus::Ready)
                    invalid();
                need(plan.slots.size());
                RootedValue result(roots_);
                heap_.make_struct(schema, result);
                auto &fields = std::get<StructRef>(result.get().data).ptr->fields;
                for (std::size_t i = 0; i < plan.slots.size(); ++i) {
#ifdef MYB_TEST_HOOKS
                    TestHooks::record_execution_work(TestHooks::ExecutionWork::FieldWrite);
#endif
                    fields[plan.slots[i]] = value(top_index - plan.slots.size() + i);
                }
                clear_operands(top_index - plan.slots.size(), top_index);
                frame->sp -= plan.slots.size();
                push_value(result.get());
                break;
            }
            case Op::GET_FIELD: {
                need(1);
                const auto object = std::get_if<StructRef>(&value(top_index - 1).data);
                if (!object)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Type,
                         "field access requires structure");
                const auto slot = field_slot(*object->ptr->schema, ins.a, make_site());
                value(top_index - 1) = object->ptr->fields[slot];
                break;
            }
            case Op::GET_INDEX: {
                need(2);
                auto &receiver = value(top_index - 2);
                const auto &index = value(top_index - 1);
                // 数组与严格 Int64 的快路径：不建临时根；接收对象仍在有效操作数区。
                if (const auto array = std::get_if<ArrayRef>(&receiver.data)) {
                    if (const auto position = std::get_if<std::int64_t>(&index.data)) {
                        const auto length = static_cast<std::int64_t>(array->ptr->elements.size());
                        if (*position >= -length && *position < length) {
                            const auto offset = static_cast<std::size_t>(
                                *position < 0 ? *position + length : *position);
                            receiver = array->ptr->elements[offset];
                            drop();
                            break;
                        }
                    }
                }
                // String、类型错误与越界仍由通用路径给出同一消息和位置。
                RootedValue result(roots_);
                SequenceOps(heap_, roots_)
                    .get_index(receiver, index, make_site(), result);
                value(top_index - 2) = result.get();
                drop();
                break;
            }
            case Op::GET_INDEX_LOCAL: {
                const auto receiver_index = initialized_local(ins.a);
                const auto index_index = initialized_local(ins.b);
                auto &receiver = values[receiver_index];
                const auto &index = values[index_index];
                // 与 GET_INDEX 相同的数组快路径；两个来源槽已初始化，读取不会失败。
                if (const auto array = std::get_if<ArrayRef>(&receiver.data)) {
                    if (const auto position = std::get_if<std::int64_t>(&index.data)) {
                        const auto length = static_cast<std::int64_t>(array->ptr->elements.size());
                        if (*position >= -length && *position < length) {
                            const auto offset = static_cast<std::size_t>(
                                *position < 0 ? *position + length : *position);
                            push_value(array->ptr->elements[offset]);
                            break;
                        }
                    }
                }
                RootedValue result(roots_);
                SequenceOps(heap_, roots_)
                    .get_index(receiver, index, make_site(), result);
                push_value(result.get());
                break;
            }
            case Op::GET_SLICE: {
                if (ins.a > 3)
                    invalid();
                const std::size_t count = 1 + ((ins.a & 1) ? 1 : 0) + ((ins.a & 2) ? 1 : 0);
                need(count);
                auto next = top_index - count + 1;
                std::optional<Value> start, end;
                if (ins.a & 1)
                    start = value(next++);
                if (ins.a & 2)
                    end = value(next);
                RootedValue result(roots_);
                SequenceOps(heap_, roots_).get_slice(value(top_index - count), start,
                                                     end, make_site(), result);
                clear_operands(top_index - count, top_index);
                frame->sp -= count;
                push_value(result.get());
                break;
            }
            case Op::SET_FIELD: {
                need(2);
                const auto object = std::get_if<StructRef>(&value(top_index - 1).data);
                if (!object)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Type,
                         "field assignment requires structure");
                const auto slot = field_slot(*object->ptr->schema, ins.a, make_site());
                const auto checked = ValueOps::check_field_value(
                    object->ptr->schema->fields[slot].type,
                    object->ptr->schema->fields[slot].name, value(top_index - 2), make_site());
                object->ptr->fields[slot] = checked;
                clear_operands(top_index - 2, top_index);
                frame->sp -= 2;
                break;
            }
            case Op::SET_INDEX: {
                need(3);
                auto &receiver = value(top_index - 2);
                const auto &index = value(top_index - 1);
                // 数组与严格 Int64 的快路径：直接在元素位置写入，不登记临时根。
                if (const auto array = std::get_if<ArrayRef>(&receiver.data)) {
                    if (const auto position = std::get_if<std::int64_t>(&index.data)) {
                        const auto length = static_cast<std::int64_t>(array->ptr->elements.size());
                        if (*position >= -length && *position < length) {
                            const auto offset = static_cast<std::size_t>(
                                *position < 0 ? *position + length : *position);
                            array->ptr->elements[offset] = value(top_index - 3);
                            clear_operands(top_index - 3, top_index);
                            frame->sp -= 3;
                            break;
                        }
                    }
                }
                // String 接收对象、索引类型与越界仍由通用路径报告。
                SequenceOps(heap_, roots_).set_index(receiver, index, value(top_index - 3),
                                                     make_site());
                clear_operands(top_index - 3, top_index);
                frame->sp -= 3;
                break;
            }
            case Op::SET_INDEX_LOCAL: {
                need(1);
                const auto receiver_index = initialized_local(ins.a);
                const auto index_index = initialized_local(ins.b);
                auto &receiver = values[receiver_index];
                const auto &index = values[index_index];
                const auto &item = value(top_index - 1);
                // 与 SET_INDEX 相同的数组快路径；非数组与越界仍走通用路径。
                if (const auto array = std::get_if<ArrayRef>(&receiver.data)) {
                    if (const auto position = std::get_if<std::int64_t>(&index.data)) {
                        const auto length = static_cast<std::int64_t>(array->ptr->elements.size());
                        if (*position >= -length && *position < length) {
                            const auto offset = static_cast<std::size_t>(
                                *position < 0 ? *position + length : *position);
                            array->ptr->elements[offset] = item;
                            drop();
                            break;
                        }
                    }
                }
                SequenceOps(heap_, roots_).set_index(receiver, index, item, make_site());
                drop();
                break;
            }
            case Op::SWAP_INDEX_LOCAL: {
                const auto &site = swap_site(*unit, ins.a);
                const auto receiver_index = initialized_local(site.receiver);
                const auto index1_index = initialized_local(site.index1);
                const auto index2_index = initialized_local(site.index2);
                const auto temp_index = initialized_local(site.temp);
                const auto receiver = values[receiver_index];
                const auto index1 = values[index1_index];
                const auto index2 = values[index2_index];
                // 数组与严格 Int64 快路径：先完成两个下标的边界检查，再原地交换。
                if (const auto array = std::get_if<ArrayRef>(&receiver.data)) {
                    if (const auto first = std::get_if<std::int64_t>(&index1.data)) {
                        if (const auto second = std::get_if<std::int64_t>(&index2.data)) {
                            const auto length =
                                static_cast<std::int64_t>(array->ptr->elements.size());
                            if (*first >= -length && *first < length && *second >= -length &&
                                *second < length) {
                                const auto first_offset = static_cast<std::size_t>(
                                    *first < 0 ? *first + length : *first);
                                const auto second_offset = static_cast<std::size_t>(
                                    *second < 0 ? *second + length : *second);
                                std::swap(array->ptr->elements[first_offset],
                                          array->ptr->elements[second_offset]);
                                break;
                            }
                        }
                    }
                }
                // 慢路径按原语句顺序读取 a[j]、写 a[i]、写 a[j]，位置分别取对应语句。
                const auto temp = values[temp_index];
                RootedValue read(roots_);
                SequenceOps(heap_, roots_)
                    .get_index(receiver, index2, {first_, site.read_span}, read);
                SequenceOps(heap_, roots_)
                    .set_index(receiver, index1, read.get(), {first_, site.write_span});
                SequenceOps(heap_, roots_)
                    .set_index(receiver, index2, temp, {first_, site.final_span});
                break;
            }
            case Op::INC_LOCAL:
            case Op::DEC_LOCAL: {
                // 编译器只在词法上已初始化的局部发射；状态检查保留以防产物损坏。
                const auto index = initialized_local(ins.a);
                const auto previous = value(index);
                const auto operation =
                    ins.op == Op::INC_LOCAL ? BinaryOp::Add : BinaryOp::Subtract;
                // 整数局部复用无分配快分支；其他类型仍走通用二元运算给出同一错误。
                Value added;
                if (const auto number = std::get_if<std::int64_t>(&previous.data)) {
                    added = *binary_int64(operation, *number, std::int64_t{1}, make_site);
                } else {
                    added = ValueOps::binary(operation, previous, Value{std::int64_t{1}},
                                             make_site());
                }
                // 后缀先保留旧值；前缀在写回后交付新值。两者都不产生额外根。
                if (ins.b == 2)
                    push_value(previous);
                value(index) = added;
                state(index) = BindingState::Initialized;
                if (ins.b == 1)
                    push_value(added);
                break;
            }
            case Op::CHECK_BOOL:
                need(1);
                if (!std::holds_alternative<bool>(value(top_index - 1).data))
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Type, "expected Bool");
                break;
            case Op::JUMP:
                frame->next_ip = ins.a;
                break;
            case Op::JUMP_FALSE:
            case Op::JUMP_TRUE: {
                need(1);
                const auto boolean = std::get_if<bool>(&value(top_index - 1).data);
                if (!boolean)
                    fail(make_site(), FailureDomain::Runtime, ReasonCode::Type, "expected Bool");
                const bool truth = *boolean;
                drop();
                if (truth == (ins.op == Op::JUMP_TRUE))
                    frame->next_ip = ins.a;
                break;
            }
            case Op::JUMP_IF_FALSE_COMPARE: {
                need(2);
                const auto &lhs = value(top_index - 2);
                const auto &rhs = value(top_index - 1);
                const auto operation = static_cast<CompareOp>(ins.b);
                bool result = false, fast = false;
                if (const auto a = std::get_if<std::int64_t>(&lhs.data)) {
                    if (const auto b = std::get_if<std::int64_t>(&rhs.data)) {
                        if (const auto compared = compare_int64(operation, *a, *b)) {
                            result = std::get<bool>(compared->data);
                            fast = true;
                        }
                    }
                }
                if (!fast)
                    result = std::get<bool>(
                        ValueOps::compare(operation, lhs, rhs, make_site()).data);
                clear_operands(top_index - 2, top_index);
                frame->sp -= 2;
                if (!result)
                    frame->next_ip = ins.a;
                break;
            }
            case Op::JUMP_IF_FALSE_COMPARE_LOCAL: {
                const auto &site = local_compare(*unit, ins.b);
                const auto lhs_index = initialized_local(site.lhs);
                const auto rhs_index = initialized_local(site.rhs);
                const auto &lhs = values[lhs_index];
                const auto &rhs = values[rhs_index];
                // 槽位读取不会失败；整数快分支与通用比较给出同一结果和错误位置。
                bool result = false, fast = false;
                if (const auto a = std::get_if<std::int64_t>(&lhs.data)) {
                    if (const auto b = std::get_if<std::int64_t>(&rhs.data)) {
                        if (const auto compared = compare_int64(site.op, *a, *b)) {
                            result = std::get<bool>(compared->data);
                            fast = true;
                        }
                    }
                }
                if (!fast)
                    result = std::get<bool>(
                        ValueOps::compare(site.op, lhs, rhs, make_site()).data);
                if (!result)
                    frame->next_ip = ins.a;
                break;
            }
            case Op::PRECALL:
                precheck(call_site(*unit, ins.a), make_site());
                break;
            case Op::CALL: {
                const auto mode = prepare_call(ins.a, make_site());
                if (mode == RefreshMode::None)
                    break;
                if (mode == RefreshMode::Full)
                    refresh_full();
                else
                    refresh_frame();
                break;
            }
            case Op::RETURN: {
                need(1);
                const auto result = value(top_index - 1);
                const auto same_unit = return_to_caller(result);
                if (same_unit)
                    refresh_frame();
                else
                    refresh_full();
                break;
            }
            case Op::ITER_BEGIN:
                begin_iteration(ins.a);
                break;
            case Op::ITER_NEXT:
                if (!next_iteration(ins.a))
                    frame->next_ip = ins.b;
                break;
            case Op::ITER_END:
                if (iterations_.empty() || iterations_.back().frame_index != frames_.size() - 1 ||
                    iterations_.back().site != ins.a)
                    invalid();
                end_iteration(ins.a);
                break;
            case Op::HALT:
                if (frames_.size() != 1 || frame->sp)
                    invalid();
#ifdef MYB_OPCODE_STATS
                report_opcode_counts();
#endif
                clear();
                return;
            default:
                fail(make_site(), FailureDomain::Internal, ReasonCode::Invariant,
                     "operation is not implemented in this milestone");
            }
        }
    } catch (const Failure &failure) {
        auto header = failure.header();
        if (!header.span)
            header.span = current_location();
        first_.record_first(header);
        first_.complete_location(header.span);
        capture_trace();
        clear();
        if (header.domain == FailureDomain::Runtime)
            throw MybRuntimeFailure(header, failure.message());
        throw HostFailure(header, failure.message());
    } catch (const std::bad_alloc &) {
        const auto span = current_location();
        first_.record_first({FailureDomain::Resource, ReasonCode::Allocation, span});
        first_.complete_location(span);
        capture_trace();
        clear();
        throw;
    } catch (const std::length_error &) {
        const auto span = current_location();
        first_.record_first({FailureDomain::Resource, ReasonCode::Capacity, span});
        first_.complete_location(span);
        capture_trace();
        clear();
        throw;
    } catch (...) {
        const auto span = current_location();
        first_.record_first({FailureDomain::Internal, ReasonCode::Invariant, span});
        first_.complete_location(span);
        capture_trace();
        clear();
        throw;
    }
}
void VM::clear() noexcept {
    unwind_all();
}
void VM::unwind_all() noexcept {
    unwind_iterations(0);
    store_.clear(0, store_.size());
    frames_.clear();
    globals_.clear();
    execution_index_.clear();
    program_ = nullptr;
}
} // namespace myb
