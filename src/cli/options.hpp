#pragma once
#include "diagnostic/failure.hpp"
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace myb {
/** @brief 一个命令的执行模式；Check 只编译和核验，Help/Version 只输出宿主文本。 */
enum class RunMode { Run, Check, Help, Version };
/** @brief 独占保存解析后的入口路径、脚本参数与模式，不借用命令行参数。 */
struct Options {
    RunMode mode{RunMode::Run};
    std::string file;
    /** 入口文件之后的脚本参数，按命令行顺序原样保存；可为空字符串。 */
    std::vector<std::string> arguments;
    Options() = default;
    /** @brief 按模式、入口路径与脚本参数构造；脚本参数可省略。 */
    Options(RunMode mode, std::string file, std::vector<std::string> arguments = {})
        : mode(mode), file(std::move(file)), arguments(std::move(arguments)) {}
};
/**
 * @brief 解析不含程序名的 UTF-8 参数，接受一个入口文件、前置 --check/-- 及其后的脚本参数。
 *
 * --help 和 --version 须单独使用；入口文件后的参数不再按选项解析。
 * @throws HostFailure 参数缺失、入口为空或选项组合无效，分类为 Usage/Syntax。
 */
Options parse_options(std::span<const std::string_view>);
inline constexpr std::string_view version_text = "myb 0.5.0 (language 0.6)\n";
inline constexpr std::string_view help_text =
    "Usage: myb [--check] [--] <file> [args...]\n"
    "       myb --help\n"
    "       myb --version\n"
    "Language: expressions, variables, control flow, functions, structs, arrays, modules, "
    "27 built-ins, and file/text I/O.\n";
} // namespace myb
