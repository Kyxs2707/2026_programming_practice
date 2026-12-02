#pragma once
#include "diagnostic/failure.hpp"
#include "platform/host_io.hpp"
#include "source/source.hpp"
#include <cstddef>
#include <memory>
#include <string_view>
namespace myb {
class AstProgram;
/** @brief 从入口文件出发、加载过程中 import 边的最大嵌套层数。 */
inline constexpr std::size_t kMaxImportDepth = 256;
/**
 * @brief 读取入口文件及其传递导入闭包，并按 B1 合并为单个程序树。
 *
 * 借用 failure、sources 和 io，三者须覆盖加载器寿命；sources 保存全部文件的源码
 * 记录，合并树中的位置仍引用各自文件的 SourceId，因此诊断前不得销毁。
 * 加载器不执行任何语句：先读取、解析整个导入闭包并去重、检测环与深度，全部成功后
 * 才按首次导入处内联展开顶层项，并一次性交付合并树；失败不交付部分结果。
 * 同一绝对路径只登记、解析与合并一次；重复导入为取得目标绝对路径仍会重新读取文件
 * 字节，但不再解析或展开。
 */
class Importer {
  public:
    /**
     * @brief 绑定会话首错、源码记录与宿主 I/O。
     * @pre 三个借用对象均须覆盖 load 调用以及合并树的诊断使用期。
     */
    Importer(EmergencyFailure &failure, SourceManager &sources, HostIO &io);
    ~Importer() noexcept;
    Importer(const Importer &) = delete;
    Importer &operator=(const Importer &) = delete;
    Importer(Importer &&) = delete;
    Importer &operator=(Importer &&) = delete;
    /**
     * @brief 读取并合并入口文件与整个导入闭包。
     * @param[in] entry_path 命令行入口路径；相对路径按启动工作目录解析。
     * @return 不含 ImportDecl 的单棵程序树。span 取入口程序范围；height 取各已加载
     * 文件程序高度的最大值，保持“1 + 最深子树高度”的不变量；顶层项按源码顺序排列，
     * 首次遇到的 import 就地展开为目标文件的顶层项，重复 import 被丢弃。
     * @throws Failure 入口读取沿用 EntryIO 语义（退出码 2）；导入读取失败为
     * Frontend/IO，位置取 import 路径字面量；导入文件的编码、语法与结构错误使用
     * 该文件自身位置；导入环为 Structure/Declaration（退出码 1）；导入深度超限为
     * Resource/Capacity（退出码 3）。异常时不交付部分树，也不执行任何语句。
     * @throws std::bad_alloc 宿主容器或节点分配失败。
     */
    std::unique_ptr<AstProgram> load(std::string_view entry_path);

  private:
    EmergencyFailure &failure_;
    SourceManager &sources_;
    HostIO &io_;
};
} // namespace myb
