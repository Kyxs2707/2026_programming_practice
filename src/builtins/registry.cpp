#include "builtins/registry.hpp"
#include "builtins/functions.hpp"
#ifdef MYB_TEST_HOOKS
#include "test_hooks.hpp"
#endif
namespace myb {
namespace {
constexpr BuiltinDescriptor descriptors[] = {
    {"print", 1, builtin_print}, {"write", 1, builtin_write}, {"len", 1, builtin_len},
    {"append", 2, builtin_append}, {"insert", 3, builtin_insert}, {"pop", 1, builtin_pop},
    {"remove_at", 2, builtin_remove_at}, {"deep_copy", 1, builtin_deep_copy},
    {"read_line", 0, builtin_read_line}, {"int", 1, builtin_int}, {"float", 1, builtin_float},
    {"str", 1, builtin_str}, {"try_int", 1, builtin_try_int},
    {"try_float", 1, builtin_try_float}, {"assert", 2, builtin_assert},
    {"read_text", 1, builtin_read_text}, {"write_text", 2, builtin_write_text},
    {"split", 2, builtin_split}, {"join", 2, builtin_join}, {"trim", 1, builtin_trim},
    {"split_lines", 1, builtin_split_lines}, {"range", 1, builtin_range, 3},
    {"sqrt", 1, builtin_sqrt}, {"rand_int", 2, builtin_rand_int}, {"seed", 1, builtin_seed},
    {"read_key", 0, builtin_read_key}, {"screen_begin", 0, builtin_screen_begin},
    {"screen_end", 0, builtin_screen_end}, {"screen_clear", 0, builtin_screen_clear},
    {"screen_size", 0, builtin_screen_size}, {"screen_draw", 5, builtin_screen_draw},
    {"screen_flush", 0, builtin_screen_flush}, {"poll_key", 0, builtin_poll_key},
    {"key_down", 1, builtin_key_down}, {"now_ms", 0, builtin_now_ms},
    {"sleep_ms", 1, builtin_sleep_ms}, {"text_width", 1, builtin_text_width}};
}
std::span<const BuiltinDescriptor> builtin_descriptors() noexcept {
    return descriptors;
}
void invoke_builtin(const BuiltinDescriptor &descriptor, NativeContext &context,
                    std::span<const Value> args, RootedValue &out) {
    const ErrorSite site{context.failure, context.span};
    if (!descriptor.accepts(args.size()) || !descriptor.invoke ||
        !out.belongs_to(context.roots))
        fail(site, FailureDomain::Internal, ReasonCode::Invariant, "invalid builtin call protocol");
#ifndef NDEBUG
    out.begin_output();
#endif
    descriptor.invoke(context, args, out);
#ifndef NDEBUG
    if (!out.was_written())
        fail(site, FailureDomain::Internal, ReasonCode::Invariant,
             "builtin callback did not write its result");
#endif
}
const BuiltinDescriptor *BuiltinRegistry::find(std::string_view name) const noexcept {
    for (const auto &descriptor : table_) {
#ifdef MYB_TEST_HOOKS
        TestHooks::record_execution_work(TestHooks::ExecutionWork::CallCandidate);
#endif
        if (descriptor.name == name)
            return &descriptor;
    }
    return nullptr;
}
const BuiltinDescriptor &BuiltinRegistry::precheck(std::string_view name, std::uint32_t count,
                                                   ErrorSite site) const {
    auto descriptor = find(name);
    if (!descriptor)
        fail(site, FailureDomain::Runtime, ReasonCode::Name, "unknown call target");
    if (!descriptor->accepts(count))
        fail(site, FailureDomain::Runtime, ReasonCode::Type, "wrong number of arguments");
    return *descriptor;
}
} // namespace myb
