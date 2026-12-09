#include "memory_host.hpp"
#include "platform/frame_host_io.hpp"
#include "platform/frame_input.hpp"
#include "test_support.hpp"
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace myb;

namespace {
/** @brief 断言一次解析以指定分类失败，并且不保留部分结果。 */
void require_parse_error(const char *source, FrameInputErrorKind kind, std::size_t line) {
    std::vector<FrameInputEvent> events{{0, FrameInputAction::Tap, "kept"}};
    FrameInputError error;
    REQUIRE(!parse_frame_input(source, events, error));
    REQUIRE(error.kind == kind);
    REQUIRE(error.line == line);
    REQUIRE(events.empty());
}
} // namespace

MYB_TEST(frame_input_parse) {
    std::vector<FrameInputEvent> events;
    FrameInputError error;
    const std::string source = "# 注释\r\n"
                               "\r\n"
                               "  0   W\tdown \r\n"
                               "100 space tap\n"
                               "200 北 up\n"
                               "200 # tap\n";
    REQUIRE(parse_frame_input(source, events, error));
    REQUIRE(events.size() == 4);
    REQUIRE(events[0].at == 0);
    REQUIRE(events[0].key == "w");
    REQUIRE(events[0].action == FrameInputAction::Down);
    REQUIRE(events[1].at == 100);
    REQUIRE(events[1].key == "space");
    REQUIRE(events[1].action == FrameInputAction::Tap);
    REQUIRE(events[2].at == 200);
    REQUIRE(events[2].key == "北");
    REQUIRE(events[2].action == FrameInputAction::Up);
    REQUIRE(events[3].key == "#");
    // 空文件与只有注释的文件得到空事件表，仍算合法输入脚本。
    REQUIRE(parse_frame_input("", events, error));
    REQUIRE(events.empty());
    REQUIRE(parse_frame_input("# only a comment\n", events, error));
    REQUIRE(events.empty());

    require_parse_error("0 w\n", FrameInputErrorKind::Fields, 1);
    require_parse_error("0 w down extra\n", FrameInputErrorKind::Fields, 1);
    require_parse_error("-1 w tap\n", FrameInputErrorKind::Time, 1);
    require_parse_error("+1 w tap\n", FrameInputErrorKind::Time, 1);
    require_parse_error("1.5 w tap\n", FrameInputErrorKind::Time, 1);
    require_parse_error("9223372036854775808 w tap\n", FrameInputErrorKind::Time, 1);
    require_parse_error("0 unknown tap\n", FrameInputErrorKind::Key, 1);
    require_parse_error("0 Enter tap\n", FrameInputErrorKind::Key, 1);
    require_parse_error("0 ab tap\n", FrameInputErrorKind::Key, 1);
    require_parse_error("0 \x01 tap\n", FrameInputErrorKind::Key, 1);
    require_parse_error("0 w press\n", FrameInputErrorKind::Action, 1);
    require_parse_error("5 w tap\n4 w tap\n", FrameInputErrorKind::TimeOrder, 2);
    // 错误行号按物理行计算，注释行也计入。
    require_parse_error("# comment\n\n0 w tap\n3 w tap\n2 w tap\n",
                        FrameInputErrorKind::TimeOrder, 5);
}

MYB_TEST(frame_input_schedule) {
    MemoryHostIO base;
    std::vector<FrameInputEvent> events{
        {0, FrameInputAction::Down, "w"},
        {100, FrameInputAction::Up, "w"},
        {150, FrameInputAction::Tap, "a"},
        {150, FrameInputAction::Down, "b"},
        {150, FrameInputAction::Up, "c"},
    };
    FrameHostIO io(base, {8, 3}, std::move(events));
    REQUIRE(io.input_script_enabled());
    REQUIRE(io.key_down("w"));
    REQUIRE(!io.key_down("a"));
    const auto key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == "w");
    REQUIRE(io.poll_key().status == KeyStatus::None);
    io.sleep_ms(100);
    REQUIRE(!io.key_down("w"));
    REQUIRE(io.poll_key().status == KeyStatus::None);
    io.sleep_ms(50);
    const auto tap = io.poll_key();
    REQUIRE(tap.status == KeyStatus::Key);
    REQUIRE(tap.text == "a");
    REQUIRE(io.key_down("b"));
    REQUIRE(!io.key_down("c"));
    const auto down = io.poll_key();
    REQUIRE(down.status == KeyStatus::Key);
    REQUIRE(down.text == "b");
    REQUIRE(io.poll_key().status == KeyStatus::None);
    // key_down 不消耗待交出按键：再次查询仍为按住，但没有额外按键可交出。
    REQUIRE(io.key_down("b"));
    REQUIRE(io.poll_key().status == KeyStatus::None);

    // 重复 down 只表示仍按住；一次 up 清除该键的全部按住记录。
    MemoryHostIO repeat_base;
    std::vector<FrameInputEvent> repeat{{0, FrameInputAction::Down, "k"},
                                        {0, FrameInputAction::Down, "k"},
                                        {10, FrameInputAction::Up, "k"}};
    FrameHostIO repeat_io(repeat_base, {8, 3}, std::move(repeat));
    REQUIRE(repeat_io.key_down("k"));
    repeat_io.sleep_ms(10);
    REQUIRE(!repeat_io.key_down("k"));
}

MYB_TEST(frame_input_clock) {
    MemoryHostIO base;
    std::vector<FrameInputEvent> events{
        {120, FrameInputAction::Tap, "enter"},
        {300, FrameInputAction::Down, "esc"},
    };
    FrameHostIO io(base, {8, 3}, std::move(events));
    REQUIRE(io.now_ms() == 0);
    // poll_key 不推进虚拟时间，也不投递未来事件。
    REQUIRE(io.poll_key().status == KeyStatus::None);
    REQUIRE(io.now_ms() == 0);
    auto key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == "enter");
    REQUIRE(io.now_ms() == 120);
    // poll_key 不推进：下一个事件在 300 ms，仍未到期。
    REQUIRE(io.poll_key().status == KeyStatus::None);
    REQUIRE(io.now_ms() == 120);
    key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == "esc");
    REQUIRE(io.now_ms() == 300);
    REQUIRE(io.read_key().end);
    REQUIRE(io.now_ms() == 300);

    // 只有 up 事件时，read_key 推进时间但不交出按键，最终返回输入结束。
    MemoryHostIO up_base;
    std::vector<FrameInputEvent> only_up{{80, FrameInputAction::Up, "w"}};
    FrameHostIO up_io(up_base, {8, 3}, std::move(only_up));
    REQUIRE(up_io.read_key().end);
    REQUIRE(up_io.now_ms() == 80);

    // 事件晚于程序结束时间时不生效；脚本时间不推进时只有 0 ms 事件生效。
    MemoryHostIO late_base;
    std::vector<FrameInputEvent> late{{500, FrameInputAction::Down, "w"}};
    FrameHostIO late_io(late_base, {8, 3}, std::move(late));
    REQUIRE(!late_io.key_down("w"));
    REQUIRE(late_io.now_ms() == 0);
    REQUIRE(late_io.poll_key().status == KeyStatus::None);
}

MYB_TEST(frame_times_record) {
    MemoryHostIO base;
    FrameHostIO io(base, {8, 3});
    REQUIRE(io.frame_times_text() == "myb-frame-times 1\n");
    io.screen_begin();
    io.screen_flush();
    REQUIRE(io.frame_count() == 1);
    REQUIRE(io.frame_times_text() == "myb-frame-times 1\nframe 1 0\n");
    io.sleep_ms(33);
    io.screen_draw(0, 0, "A", 15, 0);
    io.screen_flush();
    REQUIRE(io.frame_count() == 2);
    REQUIRE(io.frame_times_text().ends_with("frame 2 33\n"));
    // 未修改后台缓冲的发布不产生帧，也不产生时间记录。
    io.screen_flush();
    REQUIRE(io.frame_count() == 2);
    REQUIRE(io.frame_times_text().ends_with("frame 2 33\n"));
    // 同一毫秒可以有多帧。
    io.screen_draw(0, 0, "B", 15, 0);
    io.screen_flush();
    REQUIRE(io.frame_count() == 3);
    REQUIRE(io.frame_times_text().ends_with("frame 3 33\n"));
    REQUIRE(io.frames_text().starts_with("myb-frames 1\nframe 1 8x3\n"));
    io.screen_end();
}

MYB_TEST(frame_input_defaults) {
    MemoryHostIO base;
    base.keys.push_back({false, "a"});
    FrameHostIO io(base, {8, 3});
    REQUIRE(!io.input_script_enabled());
    const auto key = io.read_key();
    REQUIRE(!key.end);
    REQUIRE(key.text == "a");
    base.poll_eof = true;
    REQUIRE(io.poll_key().status == KeyStatus::End);
    base.key_events.push_back({MemoryKeyKind::Down, "q", 0});
    REQUIRE(io.key_down("q"));
    io.sleep_ms(12);
    REQUIRE(io.now_ms() == 12);

    // 启用空输入脚本后按键接口不再转交；事件表耗尽时返回 null。
    MemoryHostIO empty_base;
    empty_base.keys.push_back({false, "z"});
    FrameHostIO empty_io(empty_base, {8, 3}, std::vector<FrameInputEvent>{});
    REQUIRE(empty_io.input_script_enabled());
    REQUIRE(empty_io.read_key().end);
    REQUIRE(empty_io.poll_key().status == KeyStatus::None);
    REQUIRE(!empty_io.key_down("z"));
}
