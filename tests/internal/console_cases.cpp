#include "builtins/functions.hpp"
#include "builtins/registry.hpp"
#include "fixtures.hpp"
#include "platform/console_layout.hpp"
#include "platform/host_io.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace myb;

namespace {
/** @brief 收集宿主文本接口交出的原始字节，不涉及受管对象。 */
struct StringSink final : Utf8Sink {
    std::string bytes;
    void append(std::span<const char> input) override {
        bytes.append(input.data(), input.size());
    }
};
/** @brief 独占管道输入并临时替换标准输入句柄，析构恢复原句柄。 */
struct PipeInput {
    HANDLE reader{}, writer{}, previous{GetStdHandle(STD_INPUT_HANDLE)};
    explicit PipeInput(std::string_view bytes) {
        REQUIRE(CreatePipe(&reader, &writer, nullptr, 65536));
        DWORD written{};
        REQUIRE(WriteFile(writer, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr));
        REQUIRE(written == bytes.size());
        REQUIRE(CloseHandle(writer));
        writer = nullptr;
        REQUIRE(SetStdHandle(STD_INPUT_HANDLE, reader));
    }
    ~PipeInput() noexcept {
        SetStdHandle(STD_INPUT_HANDLE, previous);
        if (writer)
            CloseHandle(writer);
        if (reader)
            CloseHandle(reader);
    }
};
/** @brief 只实现纯虚接口的宿主，用于检查 HostIO 的控制台默认实现。 */
class DefaultHost final : public HostIO {
  public:
    EntryBytes read_entry(std::string_view path) override { return {std::string(path), {}}; }
    EntryBytes read_import(std::string_view path, std::string_view) override {
        return {std::string(path), {}};
    }
    LineStatus read_line(Utf8Sink &) override { return LineStatus::End; }
    void read_text(std::string_view, Utf8Sink &) override {}
    void write_text(std::string_view, std::string_view) override {}
    void write_stdout(std::string_view, bool) override {}
    void write_stderr(std::string_view) override {}
};
/** @brief 独占保持可写端打开的管道输入，用于验证 poll_key 的立即返回与后续到达。 */
struct OpenPipeInput {
    HANDLE reader{}, writer{}, previous{GetStdHandle(STD_INPUT_HANDLE)};
    OpenPipeInput() {
        REQUIRE(CreatePipe(&reader, &writer, nullptr, 65536));
        REQUIRE(SetStdHandle(STD_INPUT_HANDLE, reader));
    }
    void write(std::string_view bytes) {
        DWORD written{};
        REQUIRE(WriteFile(writer, bytes.data(), static_cast<DWORD>(bytes.size()), &written,
                          nullptr));
        REQUIRE(written == bytes.size());
    }
    void close_writer() {
        if (writer) {
            REQUIRE(CloseHandle(writer));
            writer = nullptr;
        }
    }
    ~OpenPipeInput() noexcept {
        SetStdHandle(STD_INPUT_HANDLE, previous);
        if (writer)
            CloseHandle(writer);
        if (reader)
            CloseHandle(reader);
    }
};
/** @brief 去掉行尾空格，便于比较内存屏幕的可见文本。 */
std::string trim_right(std::string text) {
    while (!text.empty() && text.back() == ' ')
        text.pop_back();
    return text;
}
/** @brief 检查一次 read_key 结果不是输入结束且文本等于期待值。 */
void require_key(WindowsHostIO &io, std::string_view expected) {
    const auto key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == expected);
}
} // namespace

MYB_TEST(console_defaults) {
    DefaultHost host;
    const auto key = host.read_key();
    REQUIRE(key.end);
    REQUIRE(key.text.empty());
    REQUIRE(host.poll_key().status == KeyStatus::End);
    REQUIRE(!host.key_down("d"));
    REQUIRE(host.now_ms() >= 0);
    host.sleep_ms(0);
    const auto size = host.screen_size();
    REQUIRE(size.width == 80);
    REQUIRE(size.height == 25);
    // 默认屏幕方法必须为空操作，调用不改变状态、不抛异常。
    host.screen_begin();
    host.screen_clear();
    host.screen_draw(0, 0, "文本", 0, 15);
    host.screen_flush();
    host.screen_end();
    host.screen_end();

    // 内存宿主默认没有脚本化按键，窗口尺寸固定为 80×25。
    MemoryHostIO memory;
    REQUIRE(memory.read_key().end);
    REQUIRE(memory.screen_size().width == 80);
    REQUIRE(memory.screen_size().height == 25);
    REQUIRE(memory.screen_begins == 0);
    REQUIRE(memory.screen_ends == 0);

    VmFixture fixture;
    const auto run = fixture.run("let key = read_key();print(key);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "null\n");
    REQUIRE(run.key_reads == 1);
}

MYB_TEST(console_flush_defaults) {
    // 默认宿主与未进入页面的正式宿主都为空操作，不改变终端状态。
    DefaultHost host;
    host.screen_flush();
    EmergencyFailure first;
    WindowsHostIO windows(first);
    windows.screen_flush();
    REQUIRE(!first.is_set());

    // 页面外的 screen_flush 只计数调用，不提交任何画面。
    MemoryHostIO memory;
    memory.screen_flush();
    REQUIRE(memory.screen_flushes == 1);
    REQUIRE(memory.screen_publishes == 0);

    VmFixture fixture;
    auto run = fixture.run("screen_flush();print(\"after\");");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "after\n");
    REQUIRE(run.screen_flushes == 1);
    REQUIRE(run.screen_publishes == 0);
    REQUIRE(run.visible_draws.empty());
    REQUIRE(run.staged_draws.empty());
}

MYB_TEST(console_flush_staging) {
    // 页面内绘制只进入后台缓冲：未发布时可见画面保持为空。
    VmFixture fixture;
    fixture.set_screen_size(10, 5);
    auto run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_active);
    REQUIRE(run.screen_publishes == 0);
    REQUIRE(run.visible_draws.empty());
    REQUIRE(run.staged_draws.size() == 1);
    REQUIRE(run.staged_draws[0].text == "A");
    REQUIRE(run.screen_dirty);

    // 发布后可见画面更新，后台缓冲不再标记为待发布。
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_flushes == 1);
    REQUIRE(run.screen_publishes == 1);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text == "A");
    REQUIRE(!run.screen_dirty);

    // 重复发布为空操作；发布后再绘制只改后台，可见画面保持上一帧。
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
                      "screen_flush();screen_draw(1, 0, \"B\", 3, 4);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_flushes == 2);
    REQUIRE(run.screen_publishes == 1);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text == "A");
    REQUIRE(run.staged_draws.size() == 2);

    // 再绘制后发布一次，可见画面一次更新为完整画面。
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
                      "screen_draw(1, 0, \"B\", 3, 4);screen_flush();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_publishes == 2);
    REQUIRE(run.visible_draws.size() == 2);
    REQUIRE(run.visible_draws[1].text == "B");
    REQUIRE(!run.screen_dirty);

    // 清屏后未发布时可见画面仍是上一帧；发布后显示清屏结果。
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
                      "screen_clear();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text == "A");
    REQUIRE(run.staged_draws.empty());
    REQUIRE(run.screen_dirty);
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
                      "screen_clear();screen_flush();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_publishes == 2);
    REQUIRE(run.visible_draws.empty());
    REQUIRE(!run.screen_dirty);

    // screen_end 丢弃未发布的画面，可见画面停留在最后一次发布的内容。
    run = fixture.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
                      "screen_draw(1, 0, \"B\", 3, 4);screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(!run.screen_active);
    REQUIRE(run.screen_publishes == 1);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text == "A");
    REQUIRE(run.staged_draws.empty());
    REQUIRE(!run.screen_dirty);

    // 页面外绘制直接可见，不建立后台缓冲。
    run = fixture.run("screen_draw(0, 0, \"outside\", 5, 6);screen_flush();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text == "outside");
    REQUIRE(run.staged_draws.empty());
    REQUIRE(run.screen_publishes == 0);

    // 发布失败按 [IO] 报告，且不提交画面；会话仍退出页面。
    VmFixture failing;
    failing.set_screen_size(10, 5);
    failing.fail_screen_flush();
    run = failing.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();");
    REQUIRE(run.exit_code == 1);
    REQUIRE(run.failure.has_value());
    REQUIRE(run.failure->reason == ReasonCode::IO);
    REQUIRE(run.screen_publishes == 0);
    REQUIRE(run.visible_draws.empty());
    REQUIRE(run.screen_ends == 1);
    REQUIRE(!run.screen_active);
}

MYB_TEST(console_keys) {
    VmFixture fixture;
    fixture.push_keys("wa");
    auto run = fixture.run("print(read_key());print(read_key());print(read_key());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "w\na\nnull\n");
    REQUIRE(run.key_reads == 3);

    VmFixture named;
    for (const char *name : {"up", "enter", "space", "esc", "f1", "unknown"})
        named.push_key(name);
    run = named.run("print(read_key());print(read_key());print(read_key());"
                    "print(read_key());print(read_key());print(read_key());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "up\nenter\nspace\nesc\nf1\nunknown\n");

    // 键值必须是 String，可与普通字符串比较。
    VmFixture compared;
    compared.push_key("up");
    run = compared.run("print(read_key() == \"up\");");
    REQUIRE(run.stdout_bytes == "true\n");
}

MYB_TEST(console_layout) {
    using namespace myb::console;
    REQUIRE(display_width('A') == 1);
    REQUIRE(display_width(0x4e2d) == 2); // 中
    REQUIRE(display_width(0x3042) == 2); // あ
    REQUIRE(display_width(0xac00) == 2); // 가
    REQUIRE(display_width(0xff21) == 2); // Ａ
    REQUIRE(display_width(0x0301) == 0); // 组合锐音符
    REQUIRE(display_width(0x1f600) == 1); // emoji 按未知码点计一列

    const auto area = safe_area({80, 25});
    REQUIRE(area.columns == 79);
    REQUIRE(area.rows == 24);
    const auto single = safe_area({1, 1});
    REQUIRE(single.columns == 0);
    REQUIRE(single.rows == 0);

    const auto cells = clip_line({5, 3}, 0, 0, "ab中");
    REQUIRE(cells.size() == 3);
    REQUIRE(cells[0].column == 0);
    REQUIRE(cells[2].column == 2);
    REQUIRE(cells[2].width == 2);

    // 安全区去掉最后一列：起始于第 3 列的宽字符整体丢弃。
    REQUIRE(clip_line({5, 3}, 0, 3, "中").empty());
    REQUIRE(clip_line({5, 3}, 0, 3, "a").size() == 1);
    // 最后一行不绘制。
    REQUIRE(clip_line({5, 3}, 2, 0, "a").empty());
    REQUIRE(clip_line({5, 3}, -1, 0, "a").empty());
    // 负列整格丢弃，不从左边拆分宽字符。
    const auto left = clip_line({5, 3}, 0, -1, "ab");
    REQUIRE(left.size() == 1);
    REQUIRE(left[0].column == 0);
    REQUIRE(left[0].text == "b");
    REQUIRE(clip_line({5, 3}, 0, -1, "中").empty());
    // 组合符并入前一个字符单元，不单独占列。
    const auto combined = clip_line({5, 3}, 0, 0, "e\xcc\x81");
    REQUIRE(combined.size() == 1);
    REQUIRE(combined[0].text == "e\xcc\x81");
    REQUIRE(combined[0].column == 0);
}

MYB_TEST(console_screen) {
    VmFixture fixture;
    fixture.set_screen_size(4, 3);
    auto run = fixture.run("print(screen_size());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "[4, 3]\n");

    VmFixture drawing;
    drawing.set_screen_size(10, 5);
    run = drawing.run(
        "screen_begin();"
        "screen_draw(1, 2, \"中a\", 15, 0);"
        "screen_draw(-1, -3, \"x\", 1, 2);"
        "screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_begins == 1);
    REQUIRE(run.screen_ends == 1);
    REQUIRE(!run.screen_active);
    REQUIRE(run.screen_clears == 1); // 进入页面时清屏一次
    REQUIRE(run.screen_draws.size() == 2);
    REQUIRE(run.screen_draws[0].row == 1);
    REQUIRE(run.screen_draws[0].column == 2);
    REQUIRE(run.screen_draws[0].text == "中a");
    REQUIRE(run.screen_draws[0].foreground == 15);
    REQUIRE(run.screen_draws[0].background == 0);
    REQUIRE(run.screen_draws[1].row == -1);
    REQUIRE(run.screen_draws[1].column == -3);
    // 页面内绘制进入后台缓冲；未发布就退出页面时可见画面保持为空。
    REQUIRE(run.visible_draws.empty());
    REQUIRE(run.screen_publishes == 0);

    // 发布后同样的绘制出现在可见画面上。
    VmFixture published;
    published.set_screen_size(10, 5);
    run = published.run(
        "screen_begin();"
        "screen_draw(1, 2, \"中a\", 15, 0);"
        "screen_draw(-1, -3, \"x\", 1, 2);"
        "screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_publishes == 1);
    REQUIRE(run.visible_draws.size() == 2);
    REQUIRE(run.visible_draws[0].text == "中a");
    REQUIRE(run.visible_draws[1].text == "x");

    VmFixture cleared;
    run = cleared.run("screen_begin();screen_draw(0, 0, \"old\", 0, 0);"
                      "screen_clear();screen_draw(0, 0, \"\", 7, 7);screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_clears == 2);
    REQUIRE(run.screen_draws.size() == 1);
    REQUIRE(run.screen_draws[0].text.empty());
    REQUIRE(run.screen_draws[0].foreground == 7);
    REQUIRE(run.screen_draws[0].background == 7);
    REQUIRE(run.visible_draws.size() == 1);
    REQUIRE(run.visible_draws[0].text.empty());

    // 颜色端点 0、7、15 都合法，并按前景/背景分列保存。
    VmFixture colors;
    run = colors.run("screen_begin();"
                     "screen_draw(0, 1, \"a\", 0, 15);"
                     "screen_draw(0, 2, \"b\", 7, 7);"
                     "screen_draw(0, 3, \"c\", 15, 0);"
                     "screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_draws.size() == 3);
    REQUIRE(run.visible_draws.size() == 3);
    REQUIRE(run.visible_draws[0].foreground == 0);
    REQUIRE(run.visible_draws[0].background == 15);
    REQUIRE(run.visible_draws[1].foreground == 7);
    REQUIRE(run.visible_draws[1].background == 7);
    REQUIRE(run.visible_draws[2].foreground == 15);
    REQUIRE(run.visible_draws[2].background == 0);
}

MYB_TEST(console_screen_errors) {
    VmFixture fixture;
    for (const auto &script : {
             "screen_draw(0, 0, \"x\", 16, 0);",
             "screen_draw(0, 0, \"x\", 0, -1);",
             "screen_draw(0, 0, \"a\\nb\", 0, 0);",
             "screen_draw(0, 0, \"a\\u{7f}b\", 0, 0);",
         }) {
        const auto run = fixture.run(script);
        REQUIRE(run.exit_code == 1);
        REQUIRE(run.failure.has_value());
        REQUIRE(run.failure->reason == ReasonCode::Range);
    }
    for (const auto &script : {
             "screen_draw(\"0\", 0, \"x\", 0, 0);",
             "screen_draw(0, 0, 1, 0, 0);",
             "screen_draw(0, 0, \"x\", \"7\", 0);",
             "screen_draw(0, 0, \"x\", 0);",
         }) {
        const auto run = fixture.run(script);
        REQUIRE(run.exit_code == 1);
        REQUIRE(run.failure.has_value());
        REQUIRE(run.failure->reason == ReasonCode::Type);
    }
}

MYB_TEST(console_restore) {
    VmFixture fixture;
    auto run = fixture.run("screen_begin();screen_begin();screen_end();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_begins == 1);
    REQUIRE(run.screen_ends == 1);
    REQUIRE(!run.screen_active);
    REQUIRE(run.screen_clears == 1);
    REQUIRE(run.screen_publishes == 0);
    REQUIRE(!run.screen_dirty);

    VmFixture lone_end;
    run = lone_end.run("screen_end();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_begins == 0);
    REQUIRE(run.screen_ends == 0);
    REQUIRE(!run.screen_active);

    // 会话在页面内出错时先退出页面再报告诊断；后台缓冲随页面一起丢弃。
    VmFixture failing;
    run = failing.run("screen_begin();screen_draw(0, 0, \"A\", 1, 2);"
                      "assert(false, \"环境错误\");");
    REQUIRE(run.exit_code == 1);
    REQUIRE(run.screen_begins == 1);
    REQUIRE(run.screen_ends == 1);
    REQUIRE(!run.screen_active);
    REQUIRE(!run.screen_dirty);
    REQUIRE(run.visible_draws.empty());
    REQUIRE(run.staged_draws.empty());
}

MYB_TEST(console_input_mix) {
    {
        PipeInput pipe("menu\nwasd");
        EmergencyFailure first;
        WindowsHostIO io(first);
        StringSink menu;
        REQUIRE(io.read_line(menu) == LineStatus::Line);
        REQUIRE(menu.bytes == "menu");
        // 菜单读完后直接改用单键读取，提前输入的按键不丢。
        require_key(io, "w");
        require_key(io, "a");
        require_key(io, "s");
        require_key(io, "d");
        REQUIRE(io.read_key().end);
    }
    {
        // CR 与 LF 分别映射为 enter，连续读取不合并。
        PipeInput pipe("\r\n");
        EmergencyFailure first;
        WindowsHostIO io(first);
        require_key(io, "enter");
        require_key(io, "enter");
        REQUIRE(io.read_key().end);
    }
    {
        // 按键读取后仍可用 read_line 读取剩余行。
        PipeInput pipe("ab\ncd\n");
        EmergencyFailure first;
        WindowsHostIO io(first);
        require_key(io, "a");
        require_key(io, "b");
        require_key(io, "enter");
        StringSink line;
        REQUIRE(io.read_line(line) == LineStatus::Line);
        REQUIRE(line.bytes == "cd");
    }
    {
        // 非 ASCII 码点按 UTF-8 文本返回，不拆字节；ASCII 字母统一小写。
        PipeInput pipe("中😀wA");
        EmergencyFailure first;
        WindowsHostIO io(first);
        require_key(io, "中");
        require_key(io, "😀");
        require_key(io, "w");
        require_key(io, "a");
        REQUIRE(io.read_key().end);
    }
    {
        // 空输入返回输入结束，不报错。
        PipeInput pipe("");
        EmergencyFailure first;
        WindowsHostIO io(first);
        const auto key = io.read_key();
        REQUIRE(key.end);
        REQUIRE(key.text.empty());
    }
    {
        // 非法 UTF-8 与截断序列都报告编码失败。
        for (const auto &bytes : {std::string("\xff"), std::string("\xe4\xb8")}) {
            PipeInput pipe(bytes);
            EmergencyFailure first;
            WindowsHostIO io(first);
            bool failed = false;
            try {
                io.read_key();
            } catch (const IoFailure &failure) {
                REQUIRE(failure.reason() == ReasonCode::Encoding);
                failed = true;
            }
            REQUIRE(failed);
            REQUIRE(!first.is_set());
        }
    }
}

MYB_TEST(console_builtin_table) {
    const auto descriptors = builtin_descriptors();
    REQUIRE(descriptors.size() == 37);
    for (const auto &[name, arity] : {std::pair<std::string_view, std::size_t>{"read_key", 0},
                                      {"screen_begin", 0}, {"screen_end", 0},
                                      {"screen_clear", 0}, {"screen_size", 0},
                                      {"screen_draw", 5}, {"screen_flush", 0},
                                      {"poll_key", 0}, {"key_down", 1}, {"now_ms", 0},
                                      {"sleep_ms", 1}, {"text_width", 1}}) {
        const auto descriptor = std::find_if(
            descriptors.begin(), descriptors.end(),
            [&](const BuiltinDescriptor &entry) { return entry.name == name; });
        REQUIRE(descriptor != descriptors.end());
        REQUIRE(descriptor->arity == arity);
        REQUIRE(descriptor->max_arity == 0);
        REQUIRE(descriptor->invoke != nullptr);
    }
}

MYB_TEST(console_clock) {
    VmFixture fixture;
    fixture.set_clock(1000);
    auto run = fixture.run(
        "print(now_ms());sleep_ms(33);print(now_ms());sleep_ms(0);print(now_ms());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "1000\n1033\n1033\n");
    REQUIRE(run.clock == 1033);
    REQUIRE(run.sleeps.size() == 2);
    REQUIRE(run.sleeps[0] == 33);
    REQUIRE(run.sleeps[1] == 0);

    // 虚拟时钟在没有任何等待时也保持非递减。
    run = fixture.run("let a=now_ms();let b=now_ms();print(b>=a);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "true\n");

    // 超长等待在测试宿主中推进虚拟时间，不依赖真实等待。
    fixture.set_clock(0);
    run = fixture.run("sleep_ms(9223372036854775807);print(now_ms());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.clock == 9223372036854775807LL);

    run = fixture.run("sleep_ms(-1);");
    REQUIRE(run.exit_code == 1);
    REQUIRE(run.failure.has_value());
    REQUIRE(run.failure->reason == ReasonCode::Range);
    for (const char *script : {"sleep_ms(1.5);", "sleep_ms(\"1\");", "now_ms(1);", "sleep_ms();"}) {
        run = fixture.run(script);
        REQUIRE(run.exit_code == 1);
        REQUIRE(run.failure.has_value());
        REQUIRE(run.failure->reason == ReasonCode::Type);
    }

    // 正式宿主不依赖页面也提供单调时钟；sleep_ms(0) 只让出执行机会。
    EmergencyFailure first;
    WindowsHostIO io(first);
    const auto before = io.now_ms();
    const auto after = io.now_ms();
    REQUIRE(after >= before);
    io.sleep_ms(0);
    REQUIRE(!first.is_set());
}

MYB_TEST(console_key_state) {
    // 按下事件同时产生可返回按键并更新 key_down。
    VmFixture fixture;
    fixture.push_key_down("d");
    auto run = fixture.run("print(poll_key());print(key_down(\"d\"));");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "d\ntrue\n");

    // 抬起事件不作为返回值，只清除状态。
    VmFixture released;
    released.push_key_down("d");
    released.push_key_up("d");
    run = released.run("print(poll_key());print(poll_key());print(key_down(\"d\"));");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "d\nnull\nfalse\n");

    // 失焦清空全部按下状态；处理发生在 key_down 查询之前。
    VmFixture focused;
    focused.push_key_down("d");
    focused.push_focus_lost();
    run = focused.run("print(key_down(\"d\"));");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "false\n");

    // 多键同时按下：状态与事件顺序互不覆盖。
    VmFixture multiple;
    multiple.push_key_down("w");
    multiple.push_key_down("d");
    run = multiple.run(
        "print(key_down(\"w\"));print(key_down(\"d\"));print(poll_key());print(poll_key());");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "true\ntrue\nw\nd\n");

    // 未知键名返回 false；非 Down 事件不改变按下状态。
    VmFixture unknown;
    unknown.push_key_event("x");
    run = unknown.run("print(key_down(\"x\"));print(poll_key());print(key_down(\"x\"));");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "false\nx\nfalse\n");

    for (const char *script : {"key_down(1);", "key_down();", "key_down(\"a\", \"b\");",
                               "poll_key(1);"}) {
        run = fixture.run(script);
        REQUIRE(run.exit_code == 1);
        REQUIRE(run.failure.has_value());
        REQUIRE(run.failure->reason == ReasonCode::Type);
    }
}

MYB_TEST(console_key_poll) {
    // 控制台之外的管道：没有数据时立即返回 None，数据到达后可读，EOF 返回 End。
    {
        OpenPipeInput pipe;
        EmergencyFailure first;
        WindowsHostIO io(first);
        REQUIRE(io.poll_key().status == KeyStatus::None);
        pipe.write("w");
        const auto key = io.poll_key();
        REQUIRE(key.status == KeyStatus::Key);
        REQUIRE(key.text == "w");
        pipe.close_writer();
        REQUIRE(io.poll_key().status == KeyStatus::End);
        REQUIRE(io.poll_key().status == KeyStatus::End);
        REQUIRE(!first.is_set());
    }
    {
        // 预先写入的管道数据与 read_key 一样按码点返回；之后 EOF。
        PipeInput pipe("w中");
        EmergencyFailure first;
        WindowsHostIO io(first);
        auto key = io.poll_key();
        REQUIRE(key.status == KeyStatus::Key);
        REQUIRE(key.text == "w");
        key = io.poll_key();
        REQUIRE(key.status == KeyStatus::Key);
        REQUIRE(key.text == "中");
        REQUIRE(io.poll_key().status == KeyStatus::End);
    }
    {
        // 与 read_line 共用缓冲：先读行，再非阻塞读取同一管道中的剩余按键。
        PipeInput pipe("菜单\nwd");
        EmergencyFailure first;
        WindowsHostIO io(first);
        StringSink menu;
        REQUIRE(io.read_line(menu) == LineStatus::Line);
        REQUIRE(menu.bytes == "菜单");
        auto key = io.poll_key();
        REQUIRE(key.status == KeyStatus::Key);
        REQUIRE(key.text == "w");
        key = io.poll_key();
        REQUIRE(key.status == KeyStatus::Key);
        REQUIRE(key.text == "d");
        REQUIRE(io.poll_key().status == KeyStatus::End);
    }
    {
        // 管道输入非法 UTF-8 与截断序列都报告编码失败，不伪装成 EOF。
        for (const auto &bytes : {std::string("\xff"), std::string("\xe4\xb8")}) {
            PipeInput pipe(bytes);
            EmergencyFailure first;
            WindowsHostIO io(first);
            bool failed = false;
            try {
                while (io.poll_key().status == KeyStatus::Key) {
                }
            } catch (const IoFailure &failure) {
                REQUIRE(failure.reason() == ReasonCode::Encoding);
                failed = true;
            }
            REQUIRE(failed);
            REQUIRE(!first.is_set());
        }
    }
    {
        // 管道路径没有按下状态，key_down 恒为 false。
        OpenPipeInput pipe;
        EmergencyFailure first;
        WindowsHostIO io(first);
        REQUIRE(!io.key_down("w"));
    }
    {
        // read_key 仍为阻塞接口；poll 取出的事件与 read 共享同一缓冲。
        OpenPipeInput pipe;
        EmergencyFailure first;
        WindowsHostIO io(first);
        pipe.write("a");
        REQUIRE(io.poll_key().text == "a");
        pipe.write("b");
        require_key(io, "b");
    }
}

MYB_TEST(console_text_width) {
    VmFixture fixture;
    auto run = fixture.run(
        "print(text_width(\"\"));print(text_width(\"abc\"));print(text_width(\"中文\"));"
        "print(text_width(\"あ\"));print(text_width(\"가\"));print(text_width(\"Ａ\"));"
        "print(text_width(\"e\\u{301}\"));print(text_width(\"😀\"));");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "0\n3\n4\n2\n2\n2\n1\n1\n");

    for (const auto &[script, expected] :
         {std::pair<const char *, ReasonCode>{"text_width(\"a\\nb\");", ReasonCode::Range},
          {"text_width(\"a\\u{7f}b\");", ReasonCode::Range},
          {"text_width(1);", ReasonCode::Type},
          {"text_width();", ReasonCode::Type},
          {"text_width(\"a\", \"b\");", ReasonCode::Type}}) {
        run = fixture.run(script);
        REQUIRE(run.exit_code == 1);
        REQUIRE(run.failure.has_value());
        REQUIRE(run.failure->reason == expected);
    }
}

MYB_TEST(console_dirty_publish) {
    VmFixture fixture;
    fixture.set_screen_size(10, 5);
    auto run = fixture.run(
        "screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
        "screen_draw(2, 0, \"B\", 3, 4);screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.published_rows.size() == 2);
    // 进入页面时全标脏，首帧发布全部行；之后只改一行时只发布该行。
    REQUIRE(run.published_rows[0] == std::vector<std::size_t>{0, 1, 2, 3, 4});
    REQUIRE(run.published_rows[1] == std::vector<std::size_t>{2});
    REQUIRE(run.published_cells == 50 + 10);
    REQUIRE(trim_right(run.visible_rows[0]).starts_with("A"));
    REQUIRE(trim_right(run.visible_rows[2]).starts_with("B"));

    // 增量绘制与一次整帧绘制得到相同的可见画面。
    VmFixture incremental;
    incremental.set_screen_size(10, 5);
    const auto split = incremental.run(
        "screen_begin();screen_draw(0, 0, \"top\", 7, 0);"
        "screen_draw(3, 0, \"old\", 2, 0);screen_flush();"
        "screen_draw(3, 0, \"new\", 2, 0);screen_flush();screen_end();");
    VmFixture whole;
    whole.set_screen_size(10, 5);
    const auto full = whole.run(
        "screen_begin();screen_draw(0, 0, \"top\", 7, 0);"
        "screen_draw(3, 0, \"new\", 2, 0);screen_flush();screen_end();");
    REQUIRE(split.exit_code == 0 && full.exit_code == 0);
    REQUIRE(split.visible_rows == full.visible_rows);

    // screen_clear 把全部行重新标脏。
    VmFixture cleared;
    cleared.set_screen_size(10, 5);
    run = cleared.run(
        "screen_begin();screen_draw(0, 0, \"A\", 1, 0);screen_flush();"
        "screen_clear();screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.published_rows.size() == 2);
    REQUIRE(run.published_rows[1] == std::vector<std::size_t>{0, 1, 2, 3, 4});
    REQUIRE(trim_right(run.visible_rows[0]).empty());

    // 空文本与安全区外的绘制不改变画面，也不产生新的发布。
    VmFixture unchanged;
    unchanged.set_screen_size(10, 5);
    run = unchanged.run(
        "screen_begin();screen_flush();screen_draw(1, 0, \"\", 1, 0);"
        "screen_flush();screen_draw(4, 0, \"x\", 1, 0);screen_draw(0, 9, \"x\", 1, 0);"
        "screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_flushes == 3);
    REQUIRE(run.screen_publishes == 1);
    REQUIRE(run.published_rows.size() == 1);

    // 发布失败按 [IO] 报告，脏状态保留；会话退出页面后可见画面不被部分提交。
    VmFixture failing;
    failing.set_screen_size(10, 5);
    failing.fail_screen_flush();
    run = failing.run(
        "screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();");
    REQUIRE(run.exit_code == 1);
    REQUIRE(run.failure.has_value());
    REQUIRE(run.failure->reason == ReasonCode::IO);
    REQUIRE(run.screen_ends == 1);
    REQUIRE(!run.screen_active);
    REQUIRE(run.published_rows.empty());
    REQUIRE(trim_right(run.visible_rows[0]).empty());

    // 平台层失败保留脏标记，同一次页面内重试成功后只提交一次完整画面。
    MemoryHostIO retry;
    retry.screen_begin();
    retry.screen_draw(0, 0, "A", 1, 2);
    retry.flush_failure = true;
    bool failed = false;
    try {
        retry.screen_flush();
    } catch (const IoFailure &failure) {
        REQUIRE(failure.reason() == ReasonCode::IO);
        failed = true;
    }
    REQUIRE(failed);
    REQUIRE(retry.screen_dirty);
    REQUIRE(retry.visible_row(0).starts_with(" "));
    retry.flush_failure = false;
    retry.screen_flush();
    REQUIRE(!retry.screen_dirty);
    REQUIRE(retry.visible_row(0).starts_with("A"));
    retry.screen_end();
}

MYB_TEST(console_frame_pacing) {
    VmFixture fixture;
    fixture.set_clock(0);
    // 固定截止时间：每帧按 next += 33 推进，等待量不累积漂移。
    auto run = fixture.run(
        "let next=now_ms()+33;let n=0;"
        "for(let i in range(5)){let now=now_ms();"
        "if(now<next){sleep_ms(next-now);n+=1;}next+=33;}"
        "print(now_ms());print(n);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "165\n5\n");
    REQUIRE(run.sleeps == std::vector<std::int64_t>(5, 33));

    // 迟到帧不追帧：只等当前截止时间之后的剩余时间，已过去的帧不补睡。
    fixture.set_clock(0);
    run = fixture.run(
        "let next=33;sleep_ms(100);let n=0;"
        "for(let i in range(5)){let now=now_ms();"
        "if(now<next){sleep_ms(next-now);n+=1;}next+=33;}"
        "print(now_ms());print(n);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "165\n2\n");
    REQUIRE(run.sleeps == std::vector<std::int64_t>{100, 32, 33});

    // 静态场景不重绘：后续 flush 在没有修改时为空操作。
    VmFixture idle;
    idle.set_screen_size(10, 5);
    run = idle.run(
        "screen_begin();screen_draw(0, 0, \"A\", 1, 2);screen_flush();"
        "sleep_ms(100);screen_flush();screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.screen_flushes == 3);
    REQUIRE(run.screen_publishes == 1);
}

MYB_TEST(console_animation) {
    // 位置按墙钟毫秒插值：每帧 sleep_ms 推进虚拟时间，迟到帧直接取最新位置。
    VmFixture fixture;
    fixture.set_screen_size(20, 6);
    auto run = fixture.run(
        "screen_begin();let start=now_ms();let duration=180;let from=0;let to=10;"
        "let running=true;while(running){let now=now_ms();let t=now-start;"
        "if(t>duration){t=duration;}let column=(to-from)*t//duration;"
        "screen_clear();screen_draw(0, 0, \"A\", 1, 2);"
        "screen_draw(1, column, \"@\", 3, 4);screen_flush();"
        "if(t>=duration){running=false;}else{sleep_ms(30);}}screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.frames.size() == 7);
    const std::vector<std::size_t> columns{0, 1, 3, 5, 6, 8, 10};
    for (std::size_t index = 0; index < columns.size(); ++index) {
        REQUIRE(trim_right(run.frames[index][1]) == std::string(columns[index], ' ') + "@");
        REQUIRE(trim_right(run.frames[index][0]) == "A");
    }

    // 迟到帧不延长动画：第一次绘制就按当前墙钟取最新位置。
    VmFixture late;
    late.set_screen_size(20, 6);
    run = late.run(
        "screen_begin();let start=now_ms();sleep_ms(100);"
        "let t=now_ms()-start;if(t>180){t=180;}let column=10*t//180;"
        "screen_clear();screen_draw(1, column, \"@\", 3, 4);screen_flush();"
        "sleep_ms(100);t=now_ms()-start;if(t>180){t=180;}column=10*t//180;"
        "screen_clear();screen_draw(1, column, \"@\", 3, 4);screen_flush();screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.frames.size() == 2);
    REQUIRE(trim_right(run.frames[0][1]) == "     @");
    REQUIRE(trim_right(run.frames[1][1]) == "          @");

    // 动画期间的输入进入长度为 1 的队列，动画结束后处理，不丢失。
    VmFixture queued;
    queued.set_screen_size(20, 6);
    queued.push_key_down_at("d", 60);
    run = queued.run(
        "screen_begin();let start=now_ms();let queued=null;"
        "while(now_ms()-start<180){let key=poll_key();"
        "while(key!=null){if(queued==null){queued=key;}key=poll_key();}"
        "let t=now_ms()-start;let column=10*t//180;screen_clear();"
        "screen_draw(1, column, \"@\", 3, 4);screen_flush();sleep_ms(30);}"
        "if(queued!=null){screen_clear();screen_draw(1, 10, \"@\", 3, 4);"
        "screen_draw(2, 0, queued, 5, 0);screen_flush();}screen_end();print(queued);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "d\n");
    REQUIRE(trim_right(run.visible_rows[2]).starts_with("d"));
}

MYB_TEST(console_typewriter) {
    VmFixture fixture;
    fixture.set_screen_size(20, 6);
    auto run = fixture.run(
        "screen_begin();let story=\"中文abc\";let start=now_ms();let running=true;"
        "while(running){let elapsed=now_ms()-start;let shown=elapsed//40;"
        "if(shown>len(story)){shown=len(story);}"
        "screen_clear();screen_draw(0, 0, story[0:shown], 1, 0);screen_flush();"
        "if(shown>=len(story)){running=false;}else{sleep_ms(40);}}screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.frames.size() == 6);
    const std::vector<std::string> expected{"", "中", "中文", "中文a", "中文ab", "中文abc"};
    for (std::size_t index = 0; index < run.frames.size(); ++index)
        REQUIRE(trim_right(run.frames[index][0]) == expected[index]);
}

MYB_TEST(console_cooldown) {
    VmFixture fixture;
    fixture.set_screen_size(20, 6);
    auto run = fixture.run(
        "screen_begin();let start=now_ms();let duration=300;let running=true;"
        "while(running){let elapsed=now_ms()-start;"
        "if(elapsed>duration){elapsed=duration;}let width=10;"
        "let filled=width*elapsed//duration;let bar=\"\";"
        "for(let i in range(width)){if(i<filled){bar+=\"#\";}else{bar+=\".\";}}"
        "screen_clear();screen_draw(0, 0, bar, 10, 0);"
        "screen_draw(1, 0, str(elapsed), 7, 0);screen_flush();"
        "if(elapsed>=duration){running=false;}else{sleep_ms(50);}}screen_end();");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.frames.size() == 7);
    const std::vector<std::string> bars{"..........", "#.........", "###.......",
                                        "#####.....", "######....", "########..",
                                        "##########"};
    for (std::size_t index = 0; index < bars.size(); ++index)
        REQUIRE(trim_right(run.frames[index][0]) == bars[index]);
    REQUIRE(trim_right(run.frames[6][1]) == "300");
}

MYB_TEST(console_hold_move) {
    // 按住每 120 ms 移动一格，松开立即停止；松开后重新计时。
    VmFixture fixture;
    fixture.set_screen_size(20, 6);
    fixture.push_key_down_at("d", 0);
    fixture.push_key_up_at("d", 300);
    auto run = fixture.run(
        "screen_begin();let x=0;let next_move=120;"
        "while(now_ms()<500){"
        "if(key_down(\"d\")){let now=now_ms();"
        "if(now>=next_move){x+=1;next_move+=120;}}else{next_move=now_ms()+120;}"
        "screen_clear();screen_draw(1, x*2, \"@\", 1, 0);screen_flush();sleep_ms(30);}"
        "screen_end();print(x);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "2\n");
    REQUIRE(trim_right(run.visible_rows[1]) == "    @");

    // 失焦清空按下状态，按住移动终止。
    VmFixture blurred;
    blurred.set_screen_size(20, 6);
    blurred.push_key_down_at("d", 0);
    blurred.push_focus_lost_at(100);
    run = blurred.run(
        "screen_begin();let x=0;let next_move=120;"
        "while(now_ms()<500){if(key_down(\"d\")){let now=now_ms();"
        "if(now>=next_move){x+=1;next_move+=120;}}"
        "screen_draw(1, x*2, \"@\", 1, 0);screen_flush();sleep_ms(30);}"
        "screen_end();print(x);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "0\n");
}

MYB_TEST(console_pipe_clock) {
    // 管道按键与虚拟时钟在同一会话中工作，CI 不等待真实时间。
    VmFixture fixture;
    fixture.set_clock(500);
    fixture.push_key_event("x");
    const auto run = fixture.run(
        "let key=poll_key();let a=now_ms();sleep_ms(25);let b=now_ms();"
        "print(key);print(a);print(b);");
    REQUIRE(run.exit_code == 0);
    REQUIRE(run.stdout_bytes == "x\n500\n525\n");
}
