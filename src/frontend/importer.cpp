#include "frontend/importer.hpp"
#include "ast/nodes.hpp"
#include "frontend/driver.hpp"
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
namespace myb {
namespace {
/**
 * @brief 返回路径中的目录部分；没有分隔符时按当前目录处理。
 * @param[in] path 已解析的绝对路径或测试替身给出的名称。
 * @return 目录文本；根目录与盘符形式保留其自身前缀。
 */
std::string parent_directory(std::string_view path) {
    const auto separator = path.find_last_of("/\\");
    if (separator == std::string_view::npos)
        return ".";
    if (separator == 0)
        return std::string(path.substr(0, 1));
    return std::string(path.substr(0, separator));
}
/**
 * @brief 一次加载的全部状态，寿命止于 merge 交付合并树。
 *
 * 文件表按读取顺序增长；去重表以 read_entry/read_import 返回的绝对 UTF-8 路径为键，
 * 只按字面比较，不做大小写或短名规范化。加载中的文件也在表中，用于识别导入环。
 */
class LoadSession {
  public:
    LoadSession(EmergencyFailure &failure, SourceManager &sources, HostIO &io)
        : failure_(failure), sources_(sources), io_(io) {}
    /**
     * @brief 加载入口与闭包后合并为单棵树。
     * @param[in] entry_path 入口路径，入口读取失败按既有 EntryIO 语义向上传播。
     */
    std::unique_ptr<AstProgram> run(std::string_view entry_path) {
        auto entry = io_.read_entry(entry_path);
        const auto root = begin_file(std::move(entry.path_utf8), std::move(entry.bytes), 0);
        load_closure(root);
        return merge(root);
    }

  private:
    /** @brief 一个已登记源文件及其加载状态。 */
    struct File {
        std::string path;     ///< 绝对 UTF-8 路径，作为文件身份键。
        std::size_t depth{};  ///< 从入口文件出发经过的 import 边数。
        SourceId source{};    ///< 本文件的源码记录编号。
        bool loaded{};        ///< false 表示仍在 DFS 加载栈上，用于环检测。
        std::unique_ptr<AstProgram> program; ///< 本文件解析结果，合并后仅剩空节点。
        std::vector<std::unique_ptr<TopItem>> items; ///< 合并阶段取出的顶层项。
    };
    /**
     * @brief 登记并解析一个已读取的文件，返回其在文件表中的下标。
     * @param[in] path 已解析的绝对 UTF-8 路径，调用方保证尚未登记。
     * @param[in] bytes 未经换行转换的源码字节。
     * @param[in] depth 从入口文件出发经过的 import 边数。
     * @throws FrontendFailure 源码非法 UTF-8 或存在语法错误，位置属于该文件。
     * @throws HostFailure 解析深度、AST 高度或容量等受控宿主故障。
     */
    std::size_t begin_file(std::string path, std::string bytes, std::size_t depth) {
        const std::size_t index = files_.size();
        index_by_path_.emplace(path, index);
        File record;
        record.path = std::move(path);
        record.depth = depth;
        files_.push_back(std::move(record));
        File &file = files_.back();
        file.source = sources_.add(file.path, std::move(bytes));
        Driver driver(sources_, file.source);
        file.program = driver.parse();
        return index;
    }
    /**
     * @brief 解析指定文件的全部 import 项，并递归加载尚未登记的目标文件。
     * @param[in] index 已解析文件在文件表中的下标。
     */
    void load_closure(std::size_t index) {
        // AstProgram 由 unique_ptr 持有，地址不随文件表增长改变；路径和深度先复制，
        // 因为递归加载会追加文件并使指向 File 成员的引用失效。
        const AstProgram *program = files_[index].program.get();
        const std::string owner_path = files_[index].path;
        const std::size_t owner_depth = files_[index].depth;
        for (const auto &item : program->items()) {
            const auto *import = dynamic_cast<const ImportDecl *>(&item);
            if (!import)
                continue;
            targets_.emplace(import, load_target(*import, owner_path, owner_depth));
        }
        // 闭包完成后才标记已加载；仍为加载中的文件再次出现即构成导入环。
        files_[index].loaded = true;
    }
    /**
     * @brief 读取并登记一个 import 目标，或返回其已有文件下标。
     * @param[in] import 触发本次读取的 import 声明，其路径字面量位置用于诊断。
     * @param[in] owner_path 导入方文件的绝对路径。
     * @param[in] owner_depth 导入方文件从入口出发的深度。
     * @return 目标文件在文件表中的下标。
     * @throws Failure 读取失败、环、深度超限或目标文件自身编码/语法错误。
     */
    std::size_t load_target(const ImportDecl &import, std::string_view owner_path,
                            std::size_t owner_depth) {
        EntryBytes loaded;
        try {
            loaded = io_.read_import(import.path(), parent_directory(owner_path));
        } catch (const IoFailure &failure) {
            // 导入读取失败归前端 I/O，不记录入口故障；位置取路径字面量。
            std::string message(failure.what());
            message += ": ";
            message += import.path();
            fail({failure_, import.path_span()}, FailureDomain::Frontend, ReasonCode::IO, message,
                 failure.os_code());
        }
        if (const auto found = index_by_path_.find(loaded.path_utf8);
            found != index_by_path_.end()) {
            // 已加载文件直接复用；仍在加载栈上的同一文件说明这条边闭合了环。
            if (!files_[found->second].loaded)
                cyclic(import, loaded.path_utf8);
            return found->second;
        }
        // 深度只约束新文件的加载链长度；复用已登记文件不增加实际加载链。
        if (owner_depth + 1 > kMaxImportDepth)
            too_deep(import);
        const auto index =
            begin_file(std::move(loaded.path_utf8), std::move(loaded.bytes), owner_depth + 1);
        load_closure(index);
        return index;
    }
    /** @brief 报告导入环；位置取闭合环的 import 路径字面量。 */
    [[noreturn]] void cyclic(const ImportDecl &import, const std::string &target_path) {
        fail({failure_, import.path_span()}, FailureDomain::Structure, ReasonCode::Declaration,
             "cyclic import: " + target_path);
    }
    /** @brief 报告导入深度超限；位置取触发超限的 import 路径字面量。 */
    [[noreturn]] void too_deep(const ImportDecl &import) {
        fail({failure_, import.path_span()}, FailureDomain::Resource, ReasonCode::Capacity,
             "import depth exceeds " + std::to_string(kMaxImportDepth));
    }
    /**
     * @brief 按 B1 把各文件顶层项展开为单个序列并构造合并程序。
     *
     * 入口顶层项保持源码顺序；首次遇到 import 时递归展开目标文件的顶层项，
     * 已展开过的目标直接跳过 import 项。每个文件最多展开一次，因此重复导入与
     * 菱形依赖的顶层代码在合并结果中都只出现一次。高度取各文件程序高度最大值。
     */
    std::unique_ptr<AstProgram> merge(std::size_t root) {
        const SourceSpan span = files_[root].program->span();
        // 每棵来源树都是“1 + 自身最深子树”，取最大值仍是合并项的最大高度加一；
        // 工厂已保证各来源高度不超过 kMaxAstHeight，再转回节点高度字段。
        std::uint32_t max_height = 0;
        for (auto &file : files_) {
            max_height = std::max(max_height, static_cast<std::uint32_t>(file.program->height()));
            file.items = file.program->release_items();
        }
        std::vector<std::unique_ptr<TopItem>> merged;
        std::vector<bool> emitted(files_.size(), false);
        emit(root, merged, emitted);
        return std::make_unique<AstProgram>(span, static_cast<std::uint16_t>(max_height),
                                            std::move(merged));
    }
    /**
     * @brief 递归展开一个文件的顶层项，把非 import 项按顺序移入合并列表。
     * @param[in] index 待展开文件下标。
     * @param[in,out] merged 接收移动后的顶层项。
     * @param[in,out] emitted 记录已展开文件，供重复导入与菱形依赖去重。
     */
    void emit(std::size_t index, std::vector<std::unique_ptr<TopItem>> &merged,
              std::vector<bool> &emitted) {
        if (emitted[index])
            return;
        emitted[index] = true;
        for (auto &item : files_[index].items) {
            const auto *import = dynamic_cast<const ImportDecl *>(item.get());
            if (!import) {
                merged.push_back(std::move(item));
                continue;
            }
            const auto target = targets_.find(import);
            if (target == targets_.end())
                fail({failure_, import->span()}, FailureDomain::Internal, ReasonCode::Invariant,
                     "import target was not recorded during loading");
            emit(target->second, merged, emitted);
        }
    }

    EmergencyFailure &failure_;
    SourceManager &sources_;
    HostIO &io_;
    std::vector<File> files_;
    std::unordered_map<std::string, std::size_t> index_by_path_; ///< 绝对路径到文件下标。
    std::unordered_map<const ImportDecl *, std::size_t> targets_; ///< import 节点到目标下标。
};
} // namespace
Importer::Importer(EmergencyFailure &failure, SourceManager &sources, HostIO &io)
    : failure_(failure), sources_(sources), io_(io) {}
Importer::~Importer() noexcept = default;
std::unique_ptr<AstProgram> Importer::load(std::string_view entry_path) {
    LoadSession session(failure_, sources_, io_);
    return session.run(entry_path);
}
} // namespace myb
