#include "builtins/functions.hpp"
#include "fixtures.hpp"
#include "runtime/text_builder.hpp"
#include "test_hooks.hpp"
#include "test_support.hpp"
#include <array>
#include <limits>
#include <string_view>
#include <stdexcept>

using namespace myb;

MYB_TEST(builtins) {
    VmFixture fixture;
    const auto parsed = fixture.run(
        "print(try_int(\"bad\"));print(try_float(\"-1e-9999\"));print(int(-2.9));");
    REQUIRE(parsed.exit_code == 0);
    REQUIRE(parsed.stdout_bytes == "null\n-0.0\n-2\n");
    const auto assertion = fixture.run("try_int(\"bad\");assert(false,\"stop\");");
    REQUIRE(assertion.exit_code == 1);
    REQUIRE(assertion.failure->domain == FailureDomain::Runtime);
    REQUIRE(assertion.failure->reason == ReasonCode::Assertion);
    REQUIRE(assertion.stderr_bytes.find("stop") != std::string::npos);
    const auto message = fixture.run("assert(true,write(\"M\"));");
    REQUIRE(message.stdout_bytes == "M");
    REQUIRE(message.failure->reason == ReasonCode::Type);
    const auto roundtrip = fixture.run(
        "let x=-0.0;print(str(float(str(x))));"
        "print(float(\"1.00000000000000011102230246251565404236316680908203125\"));");
    REQUIRE(roundtrip.exit_code == 0);
    REQUIRE(roundtrip.stdout_bytes == "-0.0\n1.0\n");
}

MYB_TEST(builtins_registry) {
    constexpr std::array<std::string_view, 37> names{
        "print", "write", "len", "append", "insert", "pop", "remove_at", "deep_copy",
        "read_line", "int", "float", "str", "try_int", "try_float", "assert", "read_text",
        "write_text", "split", "join", "trim", "split_lines", "range", "sqrt", "rand_int", "seed",
        "read_key", "screen_begin", "screen_end", "screen_clear", "screen_size", "screen_draw",
        "screen_flush", "poll_key", "key_down", "now_ms", "sleep_ms", "text_width"};
    constexpr std::array<unsigned, 37> arities{1,1,1,2,3,1,2,1,0,1,1,1,1,1,2,1,2,2,2,1,1,1,1,2,1,
                                               0,0,0,0,0,5,0,0,1,0,1,1};
    // 0 表示按精确数量匹配；只有 range 接受 1 至 3 个实参。
    constexpr std::array<unsigned, 37> maximums{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,3,0,0,0,
                                                0,0,0,0,0,0,0,0,0,0,0,0};
    const auto table = builtin_descriptors();
    REQUIRE(table.size() == names.size());
    for (std::size_t i = 0; i < names.size(); ++i) {
        REQUIRE(table[i].name == names[i]);
        REQUIRE(table[i].arity == arities[i]);
        REQUIRE(table[i].max_arity == maximums[i]);
        REQUIRE(table[i].accepts(arities[i]));
        if (table[i].arity > 0)
            REQUIRE(!table[i].accepts(table[i].arity - 1));
        if (table[i].max_arity > 0) {
            REQUIRE(table[i].accepts(table[i].max_arity));
            REQUIRE(!table[i].accepts(table[i].max_arity + 1));
        } else {
            REQUIRE(!table[i].accepts(table[i].arity + 1));
        }
        REQUIRE(table[i].invoke != nullptr);
        for (std::size_t j = 0; j < i; ++j)
            REQUIRE(table[j].name != table[i].name);
    }
}

// sqrt 提升 Int64、保留负零符号并拒绝负值；rand_int 与 seed 按固定种子复现并检查区间。
MYB_TEST(builtins_math_and_random) {
    VmFixture fixture;
    const auto roots = fixture.run("print(sqrt(4));print(sqrt(2));print(sqrt(9.0));"
                                   "print(sqrt(0));print(sqrt(-0.0));");
    REQUIRE(roots.exit_code == 0);
    REQUIRE(roots.stdout_bytes == "2.0\n1.4142135623730951\n3.0\n0.0\n-0.0\n");
    const auto negative = fixture.run("sqrt(-1);");
    REQUIRE(negative.exit_code == 1);
    REQUIRE(negative.failure->reason == ReasonCode::Arithmetic);
    const auto type_error = fixture.run("sqrt(\"4\");");
    REQUIRE(type_error.exit_code == 1);
    REQUIRE(type_error.failure->reason == ReasonCode::Type);

    // 相同种子必须得到相同序列；两次独立会话运行比较。
    const auto first = fixture.run("seed(42);print(rand_int(0,1000));print(rand_int(0,1000));");
    const auto second = fixture.run("seed(42);print(rand_int(0,1000));print(rand_int(0,1000));");
    REQUIRE(first.exit_code == 0 && first.stdout_bytes == second.stdout_bytes);

    const auto bounds = fixture.run(
        "seed(7);let ok=true;for(let i in range(500)){let v=rand_int(-3,3);"
        "if(v<-3||v>3){ok=false;}}print(ok);print(rand_int(5,5));");
    REQUIRE(bounds.exit_code == 0);
    REQUIRE(bounds.stdout_bytes == "true\n5\n");

    const auto mismatch = fixture.run("rand_int(2,1);");
    REQUIRE(mismatch.exit_code == 1);
    REQUIRE(mismatch.failure->reason == ReasonCode::Range);
    const auto argument = fixture.run("rand_int(1,2.5);");
    REQUIRE(argument.exit_code == 1);
    REQUIRE(argument.failure->reason == ReasonCode::Type);
    const auto seeding = fixture.run("seed(\"x\");");
    REQUIRE(seeding.exit_code == 1);
    REQUIRE(seeding.failure->reason == ReasonCode::Type);
}

// 区间显示、相等、长度、复制与三种实参数量在完整会话中验证；错误分类同时核对。
MYB_TEST(builtins_range) {
    VmFixture fixture;
    const auto plain = fixture.run(
        "print(range(3));print(range(1,4));print(range(0,10,3));print(range(5,0,-2));"
        "print(len(range(0,10,3)));print(len(range(10,0,-3)));print(len(range(3,3)));"
        "print(range(1,2,3)==range(1,2,3));print(range(0,3,2)==range(0,4,2));"
        "print(range(0,1)!=range(0,1,1));print(str(range(0,3)));");
    REQUIRE(plain.exit_code == 0);
    REQUIRE(plain.stdout_bytes ==
            "range(0, 3, 1)\nrange(1, 4, 1)\nrange(0, 10, 3)\nrange(5, 0, -2)\n"
            "4\n4\n0\ntrue\nfalse\nfalse\nrange(0, 3, 1)\n");
    const auto loops = fixture.run(
        "for(let i in range(0,3)){print(i);}"
        "for(let i in range(3,0,-2)){print(i);}"
        "for(let i in range(2,2)){print(i);}print(\"end\");");
    REQUIRE(loops.exit_code == 0);
    REQUIRE(loops.stdout_bytes == "0\n1\n2\n3\n1\nend\n");
    const auto copy = fixture.run("let r=range(0,4);let c=deep_copy(r);print(c);print(c==r);");
    REQUIRE(copy.exit_code == 0);
    REQUIRE(copy.stdout_bytes == "range(0, 4, 1)\ntrue\n");
    const auto zero = fixture.run("range(0,3,0);");
    REQUIRE(zero.exit_code == 1 && zero.failure->domain == FailureDomain::Runtime);
    REQUIRE(zero.failure->reason == ReasonCode::Range);
    const auto float_argument = fixture.run("range(1.5);");
    REQUIRE(float_argument.exit_code == 1);
    REQUIRE(float_argument.failure->domain == FailureDomain::Runtime);
    REQUIRE(float_argument.failure->reason == ReasonCode::Type);
    const auto type_arguments = fixture.run("range(true,2);range(0,\"1\");range(0,1,2.0);");
    REQUIRE(type_arguments.exit_code == 1);
    REQUIRE(type_arguments.failure->reason == ReasonCode::Type);
    for (const char *wrong_count : {"range();", "range(1,2,3,4);"}) {
        const auto wrong = fixture.run(wrong_count);
        REQUIRE(wrong.exit_code == 1);
        REQUIRE(wrong.failure->domain == FailureDomain::Runtime);
        REQUIRE(wrong.failure->reason == ReasonCode::Type);
    }
    const auto huge = fixture.run("len(range(-9223372036854775808,9223372036854775807,1));");
    REQUIRE(huge.exit_code == 1);
    REQUIRE(huge.failure->domain == FailureDomain::Runtime);
    REQUIRE(huge.failure->reason == ReasonCode::Range);
    const auto unsupported = fixture.run(
        "let r=range(0,3);r[0];");
    REQUIRE(unsupported.exit_code == 1 && unsupported.failure->reason == ReasonCode::Type);
    const auto unsupported_slice = fixture.run("let r=range(0,3);r[0:1];");
    REQUIRE(unsupported_slice.exit_code == 1);
    REQUIRE(unsupported_slice.failure->reason == ReasonCode::Type);
    const auto unsupported_order = fixture.run("range(0,1)<range(0,2);");
    REQUIRE(unsupported_order.exit_code == 1);
    REQUIRE(unsupported_order.failure->reason == ReasonCode::Type);
}

MYB_TEST(builtins_text_gc) {
    struct Reset {
        ~Reset() { TestHooks::force_gc(false); TestHooks::clear_fault(); }
    } reset;
    TestHooks::force_gc(true);
    VmFixture fixture;
    // 使用独立程序使每个允许分配点回收时，片段和最终返回值都仍有效。
    const auto simple = fixture.run(
        "let a=split(\"a,,b,\",\",\");print(join(a,\"::\"));"
        "print(split_lines(\"a\\r\\n\\r\\nb\\r\"));print(trim(\" \\t北邮 \\t\"));");
    REQUIRE(simple.exit_code == 0);
    REQUIRE(simple.stdout_bytes == "a::::b::\n[\"a\", \"\", \"b\\r\"]\n北邮\n");
}

namespace {
class UnusedIO final : public HostIO {
  public:
    EntryBytes read_entry(std::string_view) override { throw std::logic_error("unused I/O"); }
    EntryBytes read_import(std::string_view, std::string_view) override {
        throw std::logic_error("unused I/O");
    }
    LineStatus read_line(Utf8Sink &) override { throw std::logic_error("unused I/O"); }
    void read_text(std::string_view, Utf8Sink &) override { throw std::logic_error("unused I/O"); }
    void write_text(std::string_view, std::string_view) override { throw std::logic_error("unused I/O"); }
    void write_stdout(std::string_view, bool) override { throw std::logic_error("unused I/O"); }
    void write_stderr(std::string_view) override { throw std::logic_error("unused I/O"); }
};
void make_text(Heap &heap, std::string_view text, RootedValue &out) {
    TextBuilder builder(heap);
    builder.append({text.data(), text.size()});
    heap.make_string(std::move(builder), out);
}
}

MYB_TEST(builtins_text_failures) {
    struct Reset {
        ~Reset() { TestHooks::force_gc(false); TestHooks::clear_fault(); }
    } reset;
    for (auto point : {FaultPoint::HeapObject, FaultPoint::Payload, FaultPoint::MarkWorklist}) {
        EmergencyFailure first;
        RootRegistry roots;
        Heap heap(roots, first);
        UnusedIO io;
        RuntimeServices runtime;
        NativeContext context{heap, roots, io, first, {0, 0, 1}, runtime};
        RootedValue source(roots), separator(roots), out(roots, Value{std::int64_t{42}});
        make_text(heap, "a,b,c", source);
        make_text(heap, ",", separator);
        const Value args[]{source.get(), separator.get()};
        const auto original = TestHooks::heap_counts(heap).live;
        TestHooks::force_gc(point == FaultPoint::MarkWorklist);
        TestHooks::fail_next(point);
        bool failed = false;
        try {
            builtin_split(context, args, out);
        } catch (const Failure &failure) {
            failed = failure.header().domain == FailureDomain::Resource &&
                     failure.header().reason == ReasonCode::Allocation;
        }
        TestHooks::clear_fault();
        TestHooks::force_gc(false);
        REQUIRE(failed);
        REQUIRE(first.header().domain == FailureDomain::Resource);
        REQUIRE(std::get<std::int64_t>(out.get().data) == 42);
        heap.collect();
        REQUIRE(TestHooks::heap_counts(heap).live == original);
        REQUIRE(std::get<StringRef>(source.get().data).ptr->utf8 == "a,b,c");
    }
}
