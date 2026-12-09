#include "memory_host.hpp"
#include "platform/frame_host_io.hpp"
#include "platform/frame_screen.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace myb;

namespace {
/** @brief 统计字符串中的换行数，用于校验帧记录行数。 */
std::size_t line_count(const std::string &text) {
    return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}
} // namespace

MYB_TEST(frame_screen_render) {
    FrameScreen screen({12, 4});
    screen.begin();
    screen.draw(1, 2, "北邮AB");
    screen.draw(2, 0, "A  ");
    // 未发布时可见画面仍是空白；发布后才更新。
    REQUIRE(screen.visible_rows()[1].empty());
    REQUIRE(screen.flush());
    const auto rows = screen.visible_rows();
    REQUIRE(rows.size() == 4);
    REQUIRE(rows[0].empty());
    REQUIRE(rows[1] == "  北邮AB");
    REQUIRE(rows[2] == "A");
    REQUIRE(rows[3].empty());
    // 组合符并入前一单元，宽度不增加；行尾空格去掉，行首保留。
    FrameScreen combining({12, 3});
    combining.begin();
    combining.draw(0, 0, "e\xCC\x81X");
    combining.draw(1, 0, "  B");
    REQUIRE(combining.flush());
    const auto combining_rows = combining.visible_rows();
    REQUIRE(combining_rows[0] == "e\xCC\x81X");
    REQUIRE(combining_rows[1] == "  B");
    REQUIRE(combining_rows[2].empty());
    // 宽字符不拆分；放不下的宽字符整体不绘制。
    FrameScreen clipped({10, 3});
    clipped.begin();
    clipped.draw(1, 7, "A北");
    clipped.draw(1, 8, "北");
    REQUIRE(clipped.flush());
    const auto clipped_rows = clipped.visible_rows();
    REQUIRE(clipped_rows[1] == "       A");
    // 最后一列、最后一行不绘制。
    clipped.draw(2, 0, "NO");
    clipped.draw(1, 9, "Z");
    REQUIRE(!clipped.flush());
    REQUIRE(clipped.visible_rows()[2].empty());
    REQUIRE(clipped.visible_rows()[1] == "       A");
    // 帧头、固定行数与行尾换行。
    const auto frame = screen.render_frame(7);
    REQUIRE(frame.starts_with("frame 7 12x4\n"));
    REQUIRE(line_count(frame) == 5);
    REQUIRE(frame.ends_with('\n'));
}

MYB_TEST(frame_screen_publish) {
    FrameScreen screen({8, 3});
    REQUIRE(!screen.flush());
    screen.begin();
    REQUIRE(screen.active());
    REQUIRE(screen.flush()); // begin 后的空白后台可发布为全空帧。
    REQUIRE(!screen.flush());
    screen.draw(0, 0, "A");
    REQUIRE(screen.flush());
    REQUIRE(screen.visible_rows()[0] == "A");
    screen.draw(0, 0, "B");
    screen.end();
    REQUIRE(!screen.active());
    REQUIRE(!screen.flush());
    REQUIRE(screen.visible_rows()[0] == "A");
    screen.begin();
    REQUIRE(screen.flush());
    REQUIRE(screen.visible_rows()[0].empty());
}

MYB_TEST(frame_clock) {
    MemoryHostIO base;
    FrameHostIO io(base, {8, 3});
    REQUIRE(io.now_ms() == 0);
    io.sleep_ms(33);
    REQUIRE(io.now_ms() == 33);
    io.sleep_ms(0);
    REQUIRE(io.now_ms() == 33);
    io.sleep_ms(-5);
    REQUIRE(io.now_ms() == 33);
    const auto limit = std::numeric_limits<std::int64_t>::max();
    io.sleep_ms(limit);
    REQUIRE(io.now_ms() == limit);
    io.sleep_ms(1);
    REQUIRE(io.now_ms() == limit);
}

MYB_TEST(frame_host_delegation) {
    MemoryHostIO base;
    base.source = "print(1);";
    base.keys.push_back({false, "a"});
    FrameHostIO io(base, {12, 4});
    const auto entry = io.read_entry("entry.myb");
    REQUIRE(entry.path_utf8 == "entry.myb");
    REQUIRE(entry.bytes == "print(1);");
    io.write_stdout("x", true);
    REQUIRE(base.out == "x\n");
    io.write_stderr("e");
    REQUIRE(base.err == "e");
    const auto size = io.screen_size();
    REQUIRE(size.width == 12);
    REQUIRE(size.height == 4);
    io.screen_begin();
    REQUIRE(base.screen_begins == 0);
    io.screen_clear();
    io.screen_draw(0, 0, "A", 15, 0);
    io.screen_flush();
    REQUIRE(io.frame_count() == 1);
    REQUIRE(base.screen_flushes == 0);
    io.screen_end();
    const auto key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == "a");
    REQUIRE(io.frames_text().starts_with("myb-frames 1\n"));
}

MYB_TEST(frame_capacity) {
    MemoryHostIO base;
    FrameHostIO io(base, {8, 3}, 20);
    io.screen_begin();
    io.screen_draw(0, 0, "A", 15, 0);
    bool threw = false;
    try {
        io.screen_flush();
    } catch (const std::length_error &) {
        threw = true;
    }
    REQUIRE(threw);
    REQUIRE(io.frame_count() == 0);
    REQUIRE(io.frames_text() == "myb-frames 1\n");
    // 尺寸本身也受帧记录范围约束。
    bool size_threw = false;
    try {
        FrameScreen invalid({0, 1});
        (void)invalid;
    } catch (const std::length_error &) {
        size_threw = true;
    }
    REQUIRE(size_threw);
    size_threw = false;
    try {
        FrameScreen invalid({1000, 101});
        (void)invalid;
    } catch (const std::length_error &) {
        size_threw = true;
    }
    REQUIRE(size_threw);
}
