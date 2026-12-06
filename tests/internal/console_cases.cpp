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
    REQUIRE(descriptors.size() == 32);
    for (const auto &[name, arity] : {std::pair<std::string_view, std::size_t>{"read_key", 0},
                                      {"screen_begin", 0}, {"screen_end", 0},
                                      {"screen_clear", 0}, {"screen_size", 0},
                                      {"screen_draw", 5}, {"screen_flush", 0}}) {
        const auto descriptor = std::find_if(
            descriptors.begin(), descriptors.end(),
            [&](const BuiltinDescriptor &entry) { return entry.name == name; });
        REQUIRE(descriptor != descriptors.end());
        REQUIRE(descriptor->arity == arity);
        REQUIRE(descriptor->max_arity == 0);
        REQUIRE(descriptor->invoke != nullptr);
    }
}
