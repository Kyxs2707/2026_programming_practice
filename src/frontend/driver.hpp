#pragma once
#include "ast/factory.hpp"
#include "source/source.hpp"
#include <memory>
namespace myb {
/**
 * @brief 协调一次完整源码的扫描与递归下降解析。
 *
 * SourceManager 及其 EmergencyFailure 由调用方保活，须覆盖 Driver 的寿命。
 * 每次 parse() 新建一次性的 Lexer 与 RdParser，不保留跨解析状态；
 * factory()、failure() 和 source_id() 返回本次解析使用的借用对象或编号。
 * 词法单元、源码视图和 AST 树的所有权边界见各阶段接口。
 */
class Driver {
  public:
    /**
     * @brief 为已登记的源码建立解析驱动。
     * @pre SourceId 对应 sources 中已完成 UTF-8 验证的源码。
     */
    Driver(SourceManager &, SourceId);
    ~Driver() noexcept;
    Driver(const Driver &) = delete;
    Driver &operator=(const Driver &) = delete;
    Driver(Driver &&) = delete;
    Driver &operator=(Driver &&) = delete;
    /**
     * @brief 从源码起点解析完整文件，成功后转移整棵树的所有权。
     * @return 完整程序树，空文件也返回有效程序节点。
     * @throws FrontendFailure 发生词法或语法错误；在首错处终止解析。
     * @throws HostFailure 解析深度、AST 高度、分配等受控宿主故障。
     * @throws std::bad_alloc 宿主容器或节点分配失败。
     * 异常传播时不向调用方交付部分树。
     */
    std::unique_ptr<AstProgram> parse();
    /** @brief 借用本次解析使用的 AST 工厂。 */
    AstFactory &factory() noexcept {
        return factory_;
    }
    /** @brief 返回当前源码编号。 */
    SourceId source_id() const noexcept {
        return source_;
    }
    /** @brief 借用会话首错记录。 */
    EmergencyFailure &failure() const noexcept {
        return sources_.failure();
    }

  private:
    SourceManager &sources_;
    SourceId source_;
    AstFactory factory_;
};
} // namespace myb
