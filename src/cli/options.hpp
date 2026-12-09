#pragma once
#include "diagnostic/failure.hpp"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
namespace myb {
/** @brief 一个命令的执行模式；Check 只编译和核验，Help/Version 只输出宿主文本。 */
enum class RunMode { Run, Check, Help, Version };
/** @brief 独占保存解析后的入口路径、模式与帧记录参数，不借用命令行参数。 */
struct Options {
    /** @brief 建立运行模式选项；帧记录关闭并使用默认尺寸。 */
    Options() = default;
    /**
     * @brief 建立仅含模式与入口路径的选项。
     * @param[in] run_mode 执行模式。
     * @param[in] entry_file 入口路径；移动进对象。
     */
    Options(RunMode run_mode, std::string entry_file)
        : mode(run_mode), file(std::move(entry_file)) {}
    RunMode mode{RunMode::Run};
    std::string file;
    std::string frames_file;          ///< 帧记录目标；空串表示不启用。
    std::string frame_times_file;     ///< 帧时间旁文件目标；空串表示不写时间。
    std::string input_script_file;    ///< 输入脚本目标；空串表示不启用定时输入。
    std::uint32_t frames_width{80};   ///< 虚拟屏幕列数；仅 frames_file 非空时生效。
    std::uint32_t frames_height{25};  ///< 虚拟屏幕行数；仅 frames_file 非空时生效。
};
/**
 * @brief 解析不含程序名的 UTF-8 参数，接受入口文件及其前置选项。
 *
 * 接受 --check、--frames <file>、--frames-size <WxH>、--frame-times <file>、
 * --input-script <file> 与 --，选项顺序不限。--help 和 --version 须单独使用；
 * -- 后的连字符路径按文件名处理。--frames 与 --check 不可同时使用；
 * --frames-size、--frame-times 与 --input-script 依赖 --frames。
 * @throws HostFailure 参数缺失、多余、为空或选项组合无效，分类为 Usage/Syntax。
 */
Options parse_options(std::span<const std::string_view>);
inline constexpr std::string_view version_text = "myb 0.9.0 (language 0.7)\n";
inline constexpr std::string_view help_text =
    "Usage: myb [--check] [--frames <file>] [--frames-size <WxH>] [--frame-times <file>] "
    "[--input-script <file>] [--] <file>\n"
    "       myb --help\n"
    "       myb --version\n"
    "Language: expressions, variables, control flow, functions, structs, arrays, modules, "
    "37 built-ins, and file/text I/O.\n";
} // namespace myb
