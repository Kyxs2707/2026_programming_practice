#pragma once
#include "bytecode/program.hpp"
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace myb {
/**
 * @brief 把 import 路径按基准目录解析为归一化路径，供内存宿主定位虚拟文件。
 *
 * 与 Windows 宿主语义一致：绝对路径忽略基准目录；相对路径拼接基准目录；
 * 折叠 "." 与 ".." 段并统一使用 '/' 分隔符，不做大小写或短名规范化。
 * @param[in] path import 路径字面量的解码文本。
 * @param[in] base_directory 导入方文件所在目录；空串按当前目录处理。
 * @return 归一化路径；结果为空时返回 "."。
 */
std::string resolve_import_path(std::string_view path, std::string_view base_directory);
/** @brief 独占保存一次会话的退出状态、原始输出字节与调用计数，供内部测试断言。 */
struct TestRun {
    int exit_code{};
    std::string stdout_bytes, stderr_bytes;
    std::optional<FailureHeader> failure;
    std::vector<std::string> call_names;
    std::size_t stdin_reads{}, native_calls{};
    std::size_t import_reads{};              ///< read_import 调用次数。
    std::vector<std::string> imported_paths; ///< read_import 依次解析出的路径文本。
};
/**
 * @brief 使用内存 HostIO 运行真实 Session 的内部测试辅助对象。
 *
 * 每次 compile、run、check 都替换内部会话，之前借用的程序及其视图随之失效。
 * add_import_file 登记的文件对随后创建的每个会话生效。
 */
class VmFixture {
  public:
    VmFixture();
    ~VmFixture();
    /** @brief 登记一个导入目标文件；路径先归一化，供 read_import 按解析结果查找。 */
    void add_import_file(std::string path, std::string source);
    /** @brief 创建新会话并编译源码，返回借用的已核验程序；失败直接传播异常。 */
    const CompiledProgram &compile(std::string_view);
    /** @brief 创建新会话执行源码，返回独立保存的结果和调用计数。 */
    TestRun run(std::string_view);
    /** @brief 创建新会话检查源码，记录输出与计数以验证检查模式没有执行副作用。 */
    TestRun check(std::string_view);

  private:
    struct State;
    TestRun execute(std::string_view, bool);
    std::unique_ptr<State> state_;
    std::vector<std::pair<std::string, std::string>> import_files_;
};
} // namespace myb
