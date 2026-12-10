#include "builtins/registry.hpp"
#include "cli/options.hpp"
#include "cli/session.hpp"
#include "platform/frame_host_io.hpp"
#include "platform/frame_input.hpp"
#include "platform/host_io.hpp"
#include <cstdio>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
/** @brief 把 UTF-8 字节追加到字符串，供读取输入脚本时复用。 */
class StringSink final : public myb::Utf8Sink {
  public:
    void append(std::span<const char> bytes) override {
        text.append(bytes.data(), bytes.size());
    }
    std::string text;
};
/** @brief 为帧文件写入失败输出固定宿主消息；不覆盖已经存在的首错。 */
void report_frame_write_failure(myb::HostIO &io) noexcept {
    try {
        io.write_stderr("myb: frame record error: cannot write frame file\n");
    } catch (...) {
    }
}
/** @brief 为帧时间文件写入失败输出固定宿主消息；不覆盖已经存在的首错。 */
void report_frame_time_write_failure(myb::HostIO &io) noexcept {
    try {
        io.write_stderr("myb: frame record error: cannot write frame time file\n");
    } catch (...) {
    }
}
/** @brief 输出一条用法错误；写出失败不改变已经确定的退出状态。 */
void report_usage_error(myb::HostIO &io, std::string_view message) noexcept {
    try {
        std::string line = "myb: usage error: ";
        line.append(message);
        line.push_back('\n');
        io.write_stderr(line);
    } catch (...) {
    }
}
} // namespace

/** @brief 从 Windows 宽字符参数建立 UTF-8 命令会话，并处理会话建立前的失败。 */
int wmain(int argc, wchar_t **argv) {
    myb::EmergencyFailure first;
    std::optional<myb::WindowsHostIO> base;
    std::optional<myb::FrameHostIO> frames;
    bool parsing = false;
    try {
        base.emplace(first);
        parsing = true;
        std::vector<std::string> owned;
        owned.reserve(static_cast<std::size_t>(argc > 0 ? argc - 1 : 0));
        for (int i = 1; i < argc; ++i)
            owned.push_back(myb::wide_to_utf8(argv[i], {first, {}}));
        // 等 owned 完成增长后再建立视图，保证 parse_options 借用的字符存储稳定。
        std::vector<std::string_view> args;
        args.reserve(owned.size());
        for (const auto &arg : owned)
            args.push_back(arg);
        auto options = myb::parse_options(args);
        parsing = false;
        myb::HostIO *io = &*base;
        // 输入脚本是宿主测试接口：先完整读取并按 UTF-8 校验，再一次性解析，
        // 任一错误都在执行 MYB 程序前按用法错误退出。
        std::vector<myb::FrameInputEvent> input_events;
        bool input_script = false;
        if (!options.input_script_file.empty()) {
            StringSink source;
            try {
                base->read_text(options.input_script_file, source);
            } catch (const myb::IoFailure &) {
                report_usage_error(*base,
                                   "cannot read input script " + options.input_script_file);
                return 2;
            } catch (const myb::Failure &failure) {
                report_usage_error(*base, failure.message());
                return 2;
            }
            myb::FrameInputError error;
            if (!myb::parse_frame_input(source.text, input_events, error)) {
                std::string message = "input script " + options.input_script_file + ":" +
                                      std::to_string(error.line) + ": " +
                                      std::string(myb::frame_input_error_message(error.kind));
                report_usage_error(*base, message);
                return 2;
            }
            input_script = true;
        }
        if (!options.frames_file.empty()) {
            const auto size = myb::ScreenSize{options.frames_width, options.frames_height};
            if (input_script)
                frames.emplace(*base, size, std::move(input_events));
            else
                frames.emplace(*base, size);
            io = &*frames;
        }
        myb::BuiltinRegistry builtins;
        myb::Session session(first, *io, builtins);
        int code = session.run(options);
        if (frames) {
            try {
                frames->write_frames(options.frames_file);
            } catch (...) {
                // 程序已经成功时，帧文件写不出属于宿主输出失败；程序已有首错时保留它。
                if (code == 0) {
                    report_frame_write_failure(*io);
                    return 3;
                }
                return code;
            }
            if (!options.frame_times_file.empty()) {
                try {
                    frames->write_frame_times(options.frame_times_file);
                } catch (...) {
                    if (code == 0) {
                        report_frame_time_write_failure(*io);
                        return 3;
                    }
                }
            }
        }
        return code;
    } catch (const std::bad_alloc &) {
        first.record_first({myb::FailureDomain::Resource, myb::ReasonCode::Allocation});
    } catch (const myb::Failure &failure) {
        if (parsing) {
            // 参数转换和命令行语法失败都归用法错误，此时尚无源码位置。
            try {
                if (base) {
                    std::string line = "myb: usage error: ";
                    line.append(failure.message());
                    line.push_back('\n');
                    base->write_stderr(line);
                } else {
                    std::fputs("myb: usage error: expected myb [--check] [--frames <file>] "
                               "[--frames-size <WxH>] [--frame-times <file>] "
                               "[--input-script <file>] [--] <file>; use --help\n",
                               stderr);
                }
            } catch (...) {
            }
            return 2;
        }
        first.record_first(failure.header());
    } catch (...) {
        first.record_first({myb::FailureDomain::Internal, myb::ReasonCode::Invariant});
    }
    try {
        if (base)
            base->write_stderr("myb: host failure before session startup\n");
        else {
            // 平台对象尚未建立时仅输出固定 ASCII，避免再次分配会话服务。
            std::fputs("myb: host failure before session startup\n", stderr);
            std::fflush(stderr);
        }
    } catch (...) {
    }
    return myb::exit_code(first.header());
}
