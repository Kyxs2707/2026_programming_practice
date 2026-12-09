#include "cli/options.hpp"
#include "platform/frame_contract.hpp"
namespace myb {
namespace {
[[noreturn]] void usage() {
    throw HostFailure({FailureDomain::Usage, ReasonCode::Syntax},
                      "expected myb [--check] [--frames <file>] [--frames-size <WxH>] [--] "
                      "<file>; use --help");
}
/** @brief 解析一个十进制无符号维度，拒绝空串、非数字、前导值和超出上限。 */
bool parse_dimension(std::string_view text, std::uint32_t limit, std::uint32_t &value) {
    if (text.empty())
        return false;
    std::uint64_t result = 0;
    for (const char character : text) {
        if (character < '0' || character > '9')
            return false;
        result = result * 10 + static_cast<unsigned>(character - '0');
        if (result > limit)
            return false;
    }
    if (result == 0)
        return false;
    value = static_cast<std::uint32_t>(result);
    return true;
}
/** @brief 解析 WxH；要求小写 x、两侧为十进制正整数且总量在帧记录范围内。 */
bool parse_frame_size(std::string_view text, std::uint32_t &width, std::uint32_t &height) {
    const auto separator = text.find('x');
    if (separator == std::string_view::npos || separator == 0 || separator + 1 >= text.size())
        return false;
    if (text.find('x', separator + 1) != std::string_view::npos)
        return false;
    return parse_dimension(text.substr(0, separator), max_frame_columns, width) &&
           parse_dimension(text.substr(separator + 1), max_frame_rows, height) &&
           valid_frame_size(width, height);
}
} // namespace
Options parse_options(std::span<const std::string_view> args) {
    if (args.size() == 1 && args[0] == "--help")
        return {RunMode::Help, {}};
    if (args.size() == 1 && args[0] == "--version")
        return {RunMode::Version, {}};
    Options out;
    bool check = false;
    bool frames = false;
    bool frames_size = false;
    std::size_t at = 0;
    while (at < args.size() && args[at] != "--" && args[at].starts_with('-')) {
        const auto option = args[at];
        if (option == "--check") {
            if (check)
                usage();
            check = true;
            ++at;
        } else if (option == "--frames") {
            if (frames || at + 1 >= args.size())
                usage();
            const auto path = args[at + 1];
            if (path.empty())
                usage();
            out.frames_file = path;
            frames = true;
            at += 2;
        } else if (option == "--frames-size") {
            if (frames_size || at + 1 >= args.size())
                usage();
            if (!parse_frame_size(args[at + 1], out.frames_width, out.frames_height))
                usage();
            frames_size = true;
            at += 2;
        } else {
            usage();
        }
    }
    if (at < args.size() && args[at] == "--")
        ++at;
    if (at + 1 != args.size() || args[at].empty())
        usage();
    out.file = args[at];
    if (check)
        out.mode = RunMode::Check;
    if (frames && check)
        usage();
    if (frames_size && !frames)
        usage();
    return out;
}
} // namespace myb
