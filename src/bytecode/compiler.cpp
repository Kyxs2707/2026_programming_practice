#include "bytecode/compiler.hpp"
#include "bytecode/verify.hpp"
#include "runtime/text_builder.hpp"
#include <limits>
#ifdef MYB_TEST_HOOKS
#include "test_hooks.hpp"
#endif
namespace myb {
namespace {
/** @brief 检查表长度可转为字节码编号，达到上限时保存容量失败。 */
std::uint32_t index_of(std::size_t n, ErrorSite site) {
    if (n >= std::numeric_limits<std::uint32_t>::max())
        fail(site, FailureDomain::Resource, ReasonCode::Capacity, "bytecode table is too large");
    return static_cast<std::uint32_t>(n);
}
/**
 * @brief 仅剥去赋值目标最外层分组，返回实际写入形状。
 * @pre 已由检查器确认剥去分组后是名称、字段或下标目标。
 */
const Expr &unwrap_target(const Expr &target) {
    const Expr *current = &target;
    while (auto *group = dynamic_cast<const GroupExpr *>(current))
        current = &group->expr();
    return *current;
}
/**
 * @brief 判断表达式正常求值后是否必然产生 Bool。
 * 比较、短路与逻辑非的结果类别由语义固定，可跳过冗余的严格检查；错误仍按原位置报告。
 */
bool statically_bool(const Expr &expr) {
    const Expr *current = &expr;
    while (auto *group = dynamic_cast<const GroupExpr *>(current))
        current = &group->expr();
    if (dynamic_cast<const BoolExpr *>(current) || dynamic_cast<const LogicalExpr *>(current))
        return true;
    if (auto *unary = dynamic_cast<const UnaryExpr *>(current))
        return unary->op() == UnaryOp::Not;
    if (auto *binary = dynamic_cast<const BinaryExpr *>(current)) {
        const auto operation = binary->op();
        return std::get_if<CompareOp>(&operation) != nullptr;
    }
    return false;
}
} // namespace
void BytecodeCompiler::compile(const CheckedAst &checked, CompiledProgram &out) {
    if (!out.units.empty())
        fail({first_, {}}, FailureDomain::Internal, ReasonCode::Invariant,
             "program already compiled");
    checked_ = &checked;
    program_ = &out;
    layout_ = BindingLayout::build(checked);
    out.units.resize(layout_.units.size());
    std::vector<const FunctionDecl *> functions;
    std::vector<const StructDecl *> structures;
    for (const auto &item : checked.program->items()) {
        if (auto fn = dynamic_cast<const FunctionDecl *>(&item)) {
            auto id = index_of(functions.size() + 1, {first_, fn->span()});
            out.functions.push_back({out.intern_name(fn->name(), first_),
                                     index_of(fn->parameters().size(), {first_, fn->span()}), id,
                                     fn->name_span()});
            functions.push_back(fn);
        } else if (auto type = dynamic_cast<const StructDecl *>(&item)) {
            auto schema = std::make_unique<StructSchema>();
            schema->id = index_of(out.schemas.size(), {first_, type->span()});
            schema->name = type->name();
            out.intern_name(type->name(), first_);
            out.schemas.push_back(std::move(schema));
            structures.push_back(type);
        }
    }
    // 第一遍先固定全部结构的身份与编号，第二遍再解析字段中的结构引用，支持引用后方声明。
    // 字段解析期间 schemas 集合保持不变，schema_id 从完整集合中查找。
    for (std::size_t i = 0; i < structures.size(); ++i) {
        for (const auto &field : structures[i]->fields()) {
            FieldType type{TypeKind::Null, {}, field.type.nullable};
            const auto &name = field.type.name;
            if (name == "Bool")
                type.kind = TypeKind::Bool;
            else if (name == "Int64")
                type.kind = TypeKind::Int64;
            else if (name == "Float64")
                type.kind = TypeKind::Float64;
            else if (name == "String")
                type.kind = TypeKind::String;
            else if (name == "Array")
                type.kind = TypeKind::Array;
            else if (name != "Null") {
                type.kind = TypeKind::Struct;
                for (const auto &schema : out.schemas)
                    if (schema->name == name)
                        type.schema_id = schema->id;
                if (!type.schema_id)
                    fail({first_, field.type.span}, FailureDomain::Internal, ReasonCode::Invariant,
                         "checked field type is missing");
            }
            out.schemas[i]->fields.push_back({field.name, type});
            out.intern_name(field.name, first_);
        }
    }
    for (std::size_t i = 0; i < out.units.size(); ++i) {
        unit_ = &out.units[i];
        unit_layout_ = &layout_.units[i];
        unit_->local_count = unit_layout_->local_count;
        unit_->parameter_count = unit_layout_->parameter_count;
        scopes_.clear();
        loops_.clear();
        active_iterations_.clear();
        slot_initialized_.assign(unit_->local_count, false);
        if (i == 0) {
            checked.program->accept(*this);
            emit(Op::HALT, checked.program->span());
        } else {
            scopes_.emplace_back();
            std::uint32_t parameter = 0;
            for (const auto &p : functions[i - 1]->parameters()) {
                scopes_.back().emplace(p.name, parameter);
                slot_initialized_[parameter] = true;
                ++parameter;
            }
            functions[i - 1]->body().accept(*this);
            statement();
            constant(Value{NullValue{}}, functions[i - 1]->span());
            emit(Op::RETURN, functions[i - 1]->span());
        }
        verify(*unit_, first_);
    }
    verify(out, first_);
    checked_ = nullptr;
    unit_ = nullptr;
    unit_layout_ = nullptr;
    program_ = nullptr;
}
std::uint32_t BytecodeCompiler::emit(Op op, SourceSpan span, std::uint32_t a, std::uint32_t b) {
    const auto id = index_of(unit_->instructions.size(), {first_, span});
    unit_->instructions.push_back({op, a, b});
    unit_->locations.push_back(span);
    return id;
}
void BytecodeCompiler::patch(std::uint32_t instruction, std::uint32_t target) {
    unit_->instructions[instruction].a = target;
}
void BytecodeCompiler::statement() {
    unit_->statement_boundaries.push_back(index_of(unit_->instructions.size(), {first_, {}}));
    // 按词法嵌套记录活动遍历，使 return/break 后的不可达语句也能恢复核验上下文。
    unit_->boundary_iterations.push_back(active_iterations_);
}
void BytecodeCompiler::clear(LocalRange range, SourceSpan span) {
    if (range.count)
        emit(Op::CLEAR_LOCALS, span, range.first, range.count);
}
void BytecodeCompiler::binding(std::string_view name, SourceSpan span, bool store) {
    if (const auto slot = local_slot(name)) {
        emit(store ? Op::STORE_LOCAL : Op::LOAD_LOCAL, span, *slot);
        return;
    }
    emit(store ? Op::STORE_GLOBAL : Op::LOAD_GLOBAL, span, program_->intern_name(name, first_));
}
std::optional<std::uint32_t> BytecodeCompiler::local_slot(std::string_view name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        auto found = scope->find(std::string(name));
        if (found != scope->end())
            return found->second;
    }
    return std::nullopt;
}
std::optional<std::uint32_t> BytecodeCompiler::initialized_local(const Expr &expr) const {
    const Expr *current = &expr;
    while (auto *group = dynamic_cast<const GroupExpr *>(current))
        current = &group->expr();
    const auto *name = dynamic_cast<const NameExpr *>(current);
    if (!name)
        return std::nullopt;
    const auto slot = local_slot(name->name());
    if (!slot || !definitely_initialized(*slot))
        return std::nullopt;
    return slot;
}
std::optional<std::int64_t> BytecodeCompiler::literal_int(const Expr &expr) const {
    const Expr *current = &expr;
    while (auto *group = dynamic_cast<const GroupExpr *>(current))
        current = &group->expr();
    auto found = checked_->literals.find(current);
    if (found == checked_->literals.end())
        return std::nullopt;
    if (const auto value = std::get_if<std::int64_t>(&found->second))
        return *value;
    return std::nullopt;
}
bool BytecodeCompiler::definitely_initialized(std::uint32_t slot) const {
    return slot < slot_initialized_.size() && slot_initialized_[slot];
}
void BytecodeCompiler::constant(Value value, SourceSpan span) {
    auto index = index_of(unit_->constants.size(), {first_, span});
#ifdef MYB_TEST_HOOKS
    TestHooks::hit(FaultPoint::ProgramConstants);
#endif
    // 宿主表增长不触发 MYB GC；写入后由程序常量集合接管。
    unit_->constants.push_back(value);
    emit(Op::CONST, span, index);
}
void BytecodeCompiler::literal(const Node &node) {
    auto found = checked_->literals.find(&node);
    if (found == checked_->literals.end())
        fail({first_, node.span()}, FailureDomain::Internal, ReasonCode::Invariant,
             "missing normalized literal");
    std::visit(
        [&](const auto &value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::string>) {
                RootedValue result(roots_);
                TextBuilder builder(heap_);
                builder.append(std::span<const char>(value.data(), value.size()));
                heap_.make_string(std::move(builder), result);
                constant(result.get(), node.span());
            } else
                constant(Value{value}, node.span());
        },
        found->second);
}
void BytecodeCompiler::visit(const AstProgram &n) {
    for (const auto &item : n.items())
        item.accept(*this);
}
void BytecodeCompiler::visit(const FunctionDecl &) {}
void BytecodeCompiler::visit(const StructDecl &) {}
void BytecodeCompiler::visit(const ImportDecl &n) {
    // 导入加载器应在合并阶段删除全部 ImportDecl；到达生成器属于内部不变量失败。
    fail({first_, n.span()}, FailureDomain::Internal, ReasonCode::Invariant,
         "import declaration reached bytecode compiler");
}
void BytecodeCompiler::visit(const IntExpr &n) {
    literal(n);
}
void BytecodeCompiler::visit(const FloatExpr &n) {
    literal(n);
}
void BytecodeCompiler::visit(const StringExpr &n) {
    literal(n);
}
void BytecodeCompiler::visit(const BoolExpr &n) {
    constant(Value{n.value()}, n.span());
}
void BytecodeCompiler::visit(const NullExpr &n) {
    constant(Value{NullValue{}}, n.span());
}
void BytecodeCompiler::visit(const NameExpr &n) {
    binding(n.name(), n.name_span(), false);
}
void BytecodeCompiler::visit(const GroupExpr &n) {
    n.expr().accept(*this);
}
void BytecodeCompiler::visit(const UnaryExpr &n) {
    if (checked_->literals.contains(&n)) {
        // 复用 Checker 规范化的 Int64 最小值，跳过无法独立表示的正幅值子表达式。
        literal(n);
        return;
    }
    n.operand().accept(*this);
    emit(Op::UNARY, n.operator_span(), static_cast<std::uint32_t>(n.op()));
}
void BytecodeCompiler::visit(const IncrementExpr &n) {
    // 目标只定位一次：名称直接读写；字段/下标在读取旧值前保留接收对象与下标。
    // 后缀先复制旧值，前缀在写回前复制新值；-- 使用 BINARY Subtract。
    const auto operation =
        static_cast<std::uint32_t>(n.decrement() ? BinaryOp::Subtract : BinaryOp::Add);
    const auto prefix = n.prefix();
    const auto one = [this, &n] { constant(Value{std::int64_t{1}}, n.operator_span()); };
    const Expr &target = unwrap_target(n.target());
    if (auto name = dynamic_cast<const NameExpr *>(&target)) {
        // 词法上已初始化的局部读取不会失败，可用单条融合指令保持运算符位置的错误归属。
        if (const auto slot = local_slot(name->name());
            slot && definitely_initialized(*slot)) {
            emit(n.decrement() ? Op::DEC_LOCAL : Op::INC_LOCAL, n.operator_span(), *slot,
                 prefix ? 1u : 2u);
            return;
        }
        binding(name->name(), name->name_span(), false);
        if (!prefix)
            emit(Op::DUP, n.operator_span());
        one();
        emit(Op::BINARY, n.operator_span(), operation);
        if (prefix)
            emit(Op::DUP, n.operator_span());
        binding(name->name(), name->name_span(), true);
        return;
    }
    if (auto field = dynamic_cast<const FieldExpr *>(&target)) {
        const auto name = program_->intern_name(field->name(), first_);
        field->receiver().accept(*this);
        emit(Op::DUP, field->access_span());
        emit(Op::GET_FIELD, field->access_span(), name);
        if (!prefix)
            emit(Op::DUP, n.operator_span());
        one();
        emit(Op::BINARY, n.operator_span(), operation);
        if (prefix)
            emit(Op::DUP, n.operator_span());
        emit(Op::ROT3, n.operator_span());
        emit(Op::ROT3, n.operator_span());
        emit(Op::SET_FIELD, field->access_span(), name);
        return;
    }
    if (auto index = dynamic_cast<const IndexExpr *>(&target)) {
        index->receiver().accept(*this);
        index->index().accept(*this);
        emit(Op::DUP2, index->access_span());
        emit(Op::GET_INDEX, index->access_span());
        if (!prefix)
            emit(Op::DUP, n.operator_span());
        one();
        emit(Op::BINARY, n.operator_span(), operation);
        if (prefix)
            emit(Op::DUP, n.operator_span());
        emit(Op::ROT4, n.operator_span());
        emit(Op::ROT4, n.operator_span());
        emit(Op::SET_INDEX, index->access_span());
        return;
    }
    fail({first_, n.operator_span()}, FailureDomain::Internal, ReasonCode::Invariant,
         "invalid checked increment");
}
void BytecodeCompiler::visit(const BinaryExpr &n) {
    n.left().accept(*this);
    n.right().accept(*this);
    std::visit(
        [&](auto op) {
            using T = decltype(op);
            emit(std::is_same_v<T, BinaryOp> ? Op::BINARY : Op::COMPARE, n.operator_span(),
                 static_cast<std::uint32_t>(op));
        },
        n.op());
}
void BytecodeCompiler::visit(const LogicalExpr &n) {
    n.left().accept(*this);
    // 跳转只消费副本，短路时保留左值；继续求值则替换为右值，两路均留下一个严格 Bool。
    emit(Op::DUP, n.operator_span());
    const auto jump =
        emit(n.op() == LogicalOp::And ? Op::JUMP_FALSE : Op::JUMP_TRUE, n.operator_span());
    emit(Op::DROP, n.operator_span());
    n.right().accept(*this);
    // 右侧必为 Bool 时严格检查不会失败；其他表达式仍需在短路汇合处检查。
    if (!statically_bool(n.right()))
        emit(Op::CHECK_BOOL, n.operator_span());
    patch(jump, index_of(unit_->instructions.size(), {first_, n.span()}));
}
void BytecodeCompiler::visit(const CallExpr &n) {
    auto index = index_of(unit_->calls.size(), {first_, n.span()});
    unit_->calls.push_back(
        {program_->intern_name(n.name(), first_), index_of(n.args().size(), {first_, n.span()})});
    emit(Op::PRECALL, n.span(), index);
    for (const auto &arg : n.args())
        arg.accept(*this);
    emit(Op::CALL, n.span(), index);
}
void BytecodeCompiler::visit(const ArrayExpr &n) {
    for (const auto &item : n.elements())
        item.accept(*this);
    emit(Op::BUILD_ARRAY, n.span(), index_of(n.elements().size(), {first_, n.span()}));
}
void BytecodeCompiler::visit(const ConstructExpr &n) {
    const auto id = index_of(unit_->constructions.size(), {first_, n.span()});
    ConstructionPlan plan{program_->intern_name(n.name(), first_), {}};
    for (const auto &field : n.fields())
        plan.fields.push_back(program_->intern_name(field.name(), first_));
    unit_->constructions.push_back(std::move(plan));
    emit(Op::CHECK_STRUCT, n.name_span(), id);
    std::uint32_t position = 0;
    for (const auto &field : n.fields()) {
        field.value().accept(*this);
        emit(Op::CHECK_FIELD, field.name_span(), id, position++);
    }
    emit(Op::BUILD_STRUCT, n.span(), id);
}
void BytecodeCompiler::visit(const FieldExpr &n) {
    n.receiver().accept(*this);
    emit(Op::GET_FIELD, n.access_span(), program_->intern_name(n.name(), first_));
}
void BytecodeCompiler::visit(const IndexExpr &n) {
    // 接收者与下标都是已初始化局部时，融合读取两者；非数组与错误路径仍由 GET_INDEX 的语义回退。
    if (const auto receiver = initialized_local(n.receiver())) {
        if (const auto index = initialized_local(n.index())) {
            emit(Op::GET_INDEX_LOCAL, n.access_span(), *receiver, *index);
            return;
        }
    }
    n.receiver().accept(*this);
    n.index().accept(*this);
    emit(Op::GET_INDEX, n.access_span());
}
void BytecodeCompiler::visit(const SliceExpr &n) {
    n.receiver().accept(*this);
    if (n.start())
        n.start()->accept(*this);
    if (n.end())
        n.end()->accept(*this);
    emit(Op::GET_SLICE, n.access_span(), (n.start() ? 1u : 0u) | (n.end() ? 2u : 0u));
}
void BytecodeCompiler::visit(const LetStmt &n) {
    statement();
    std::optional<std::uint32_t> slot;
    if (scopes_.empty())
        emit(Op::DECL_GLOBAL, n.name_span(), program_->intern_name(n.name(), first_));
    else {
        slot = unit_layout_->slots.at(&n);
        // 先建立新局部，使初始化中的同名读取命中未初始化槽；外层同名绑定此时已被遮蔽。
        scopes_.back().emplace(n.name(), *slot);
        emit(Op::DECL_LOCAL, n.name_span(), *slot);
    }
    if (n.initializer()) {
        n.initializer()->accept(*this);
        binding(n.name(), n.name_span(), true);
        // 初始化器执行完成后槽位才有语言值；此前同名读取仍按未初始化处理。
        if (slot)
            slot_initialized_[*slot] = true;
    }
}
void BytecodeCompiler::assign(const Expr &target) {
    if (auto n = dynamic_cast<const GroupExpr *>(&target))
        assign(n->expr());
    else if (auto n = dynamic_cast<const NameExpr *>(&target))
        binding(n->name(), n->name_span(), true);
    else if (auto n = dynamic_cast<const FieldExpr *>(&target)) {
        n->receiver().accept(*this);
        emit(Op::SET_FIELD, n->access_span(), program_->intern_name(n->name(), first_));
    } else if (auto n = dynamic_cast<const IndexExpr *>(&target)) {
        // 右值已求完，目标位置此刻才定位；两个局部槽的读取不产生副作用，融合不改变求值顺序。
        const auto receiver = initialized_local(n->receiver());
        const auto index = initialized_local(n->index());
        if (receiver && index) {
            emit(Op::SET_INDEX_LOCAL, n->access_span(), *receiver, *index);
            return;
        }
        n->receiver().accept(*this);
        n->index().accept(*this);
        emit(Op::SET_INDEX, n->access_span());
    } else
        fail({first_, target.span()}, FailureDomain::Internal, ReasonCode::Invariant,
             "invalid checked assignment");
}
void BytecodeCompiler::visit(const AssignStmt &n) {
    statement();
    const auto compound = n.compound();
    if (!compound) {
        n.value().accept(*this);
        assign(n.target());
        return;
    }
    // 复合赋值按 C1：先定位并读取目标旧值，再求右侧，最后写回；目标只求值一次。
    const auto operation = static_cast<std::uint32_t>(*compound);
    const Expr &target = unwrap_target(n.target());
    if (auto name = dynamic_cast<const NameExpr *>(&target)) {
        // x += 1 与 x -= 1 在已初始化局部上等价于一条自增/自减指令，读取路径不会失败。
        if ((*compound == BinaryOp::Add || *compound == BinaryOp::Subtract) &&
            literal_int(n.value()) == std::int64_t{1}) {
            if (const auto slot = local_slot(name->name());
                slot && definitely_initialized(*slot)) {
                emit(*compound == BinaryOp::Add ? Op::INC_LOCAL : Op::DEC_LOCAL,
                     n.operator_span(), *slot, 0);
                return;
            }
        }
        binding(name->name(), name->name_span(), false);
        n.value().accept(*this);
        emit(Op::BINARY, n.operator_span(), operation);
        binding(name->name(), name->name_span(), true);
        return;
    }
    if (auto field = dynamic_cast<const FieldExpr *>(&target)) {
        const auto name = program_->intern_name(field->name(), first_);
        field->receiver().accept(*this);
        emit(Op::DUP, field->access_span());
        emit(Op::GET_FIELD, field->access_span(), name);
        n.value().accept(*this);
        emit(Op::BINARY, n.operator_span(), operation);
        emit(Op::SWAP, n.operator_span());
        emit(Op::SET_FIELD, field->access_span(), name);
        return;
    }
    if (auto index = dynamic_cast<const IndexExpr *>(&target)) {
        index->receiver().accept(*this);
        index->index().accept(*this);
        emit(Op::DUP2, index->access_span());
        emit(Op::GET_INDEX, index->access_span());
        n.value().accept(*this);
        emit(Op::BINARY, n.operator_span(), operation);
        emit(Op::ROT3, n.operator_span());
        emit(Op::SET_INDEX, index->access_span());
        return;
    }
    fail({first_, n.operator_span()}, FailureDomain::Internal, ReasonCode::Invariant,
         "invalid checked assignment");
}
void BytecodeCompiler::visit(const ExprStmt &n) {
    statement();
    n.expr().accept(*this);
    emit(Op::DROP, n.span());
}
bool BytecodeCompiler::try_emit_swap(const LetStmt &let, const AssignStmt &first,
                                     const AssignStmt &second) {
    if (first.compound() || second.compound())
        return false;
    const auto *initializer = dynamic_cast<const IndexExpr *>(let.initializer());
    const auto *first_target = dynamic_cast<const IndexExpr *>(&first.target());
    const auto *first_value = dynamic_cast<const IndexExpr *>(&first.value());
    const auto *second_target = dynamic_cast<const IndexExpr *>(&second.target());
    const auto *second_value = dynamic_cast<const NameExpr *>(&second.value());
    if (!initializer || !first_target || !first_value || !second_target || !second_value)
        return false;
    if (second_value->name() != let.name())
        return false;
    const auto index_slots = [&](const IndexExpr &index) -> std::optional<std::pair<std::uint32_t, std::uint32_t>> {
        const auto receiver = initialized_local(index.receiver());
        const auto position = initialized_local(index.index());
        if (!receiver || !position)
            return std::nullopt;
        return std::make_pair(*receiver, *position);
    };
    const auto read = index_slots(*initializer);
    const auto first_write = index_slots(*first_target);
    const auto first_read = index_slots(*first_value);
    const auto second_write = index_slots(*second_target);
    if (!read || !first_write || !first_read || !second_write)
        return false;
    if (read->first != first_write->first || read->second != first_write->second)
        return false;
    if (read->first != first_read->first || read->first != second_write->first)
        return false;
    if (first_read->second != second_write->second)
        return false;
    const auto temp = unit_layout_->slots.at(&let);
    let.accept(*this);
    // 两条赋值语句的语句入口指向融合指令；慢路径由该指令内部完成原顺序。
    statement();
    statement();
    const auto site = index_of(unit_->swap_sites.size(), {first_, first.span()});
    unit_->swap_sites.push_back({read->first, read->second, first_read->second, temp,
                                 first_value->access_span(), first_target->access_span(),
                                 second_target->access_span()});
    emit(Op::SWAP_INDEX_LOCAL, first.span(), site);
    return true;
}
void BytecodeCompiler::visit(const BlockStmt &n) {
    statement();
    scopes_.emplace_back();
    const auto &statements = n.statements();
    for (std::size_t i = 0; i < statements.size();) {
        if (i + 2 < statements.size()) {
            const auto *let = dynamic_cast<const LetStmt *>(&statements[i]);
            const auto *first = dynamic_cast<const AssignStmt *>(&statements[i + 1]);
            const auto *second = dynamic_cast<const AssignStmt *>(&statements[i + 2]);
            if (let && first && second && try_emit_swap(*let, *first, *second)) {
                i += 3;
                continue;
            }
        }
        statements[i].accept(*this);
        ++i;
    }
    statement();
    clear(unit_layout_->ranges.at(&n), n.span());
    scopes_.pop_back();
}
void BytecodeCompiler::condition(const Expr &expr, SourceSpan fallback_span,
                                 std::vector<std::uint32_t> &false_jumps) {
    const Expr *current = &expr;
    while (auto *group = dynamic_cast<const GroupExpr *>(current))
        current = &group->expr();
    if (auto *binary = dynamic_cast<const BinaryExpr *>(current)) {
        const auto operation = binary->op();
        if (const auto *compare = std::get_if<CompareOp>(&operation)) {
            // 两侧都是已初始化局部时，融合读取两个槽位；读取不会失败，错误位置仍取比较运算符。
            if (const auto lhs = initialized_local(binary->left())) {
                if (const auto rhs = initialized_local(binary->right())) {
                    const auto site = index_of(unit_->local_compares.size(),
                                               {first_, binary->operator_span()});
                    unit_->local_compares.push_back({*lhs, *rhs, *compare});
                    false_jumps.push_back(emit(Op::JUMP_IF_FALSE_COMPARE_LOCAL,
                                               binary->operator_span(), std::uint32_t{0}, site));
                    return;
                }
            }
            // 比较结果必为 Bool；融合跳转把错误位置保留在比较运算符上。
            binary->left().accept(*this);
            binary->right().accept(*this);
            false_jumps.push_back(emit(Op::JUMP_IF_FALSE_COMPARE, binary->operator_span(),
                                       std::uint32_t{0}, static_cast<std::uint32_t>(*compare)));
            return;
        }
    }
    if (auto *logical = dynamic_cast<const LogicalExpr *>(current);
        logical && logical->op() == LogicalOp::And) {
        // 两侧为假都跳到同一出口；顺序求值保持短路语义。
        condition(logical->left(), logical->operator_span(), false_jumps);
        condition(logical->right(), logical->operator_span(), false_jumps);
        return;
    }
    // 其他条件先求值，再由假跳转严格检查 Bool；错误位置取调用方给出的范围。
    current->accept(*this);
    false_jumps.push_back(emit(Op::JUMP_FALSE, fallback_span));
}
void BytecodeCompiler::visit(const IfStmt &n) {
    statement();
    std::vector<std::uint32_t> false_jumps;
    condition(n.condition(), n.condition().span(), false_jumps);
    n.then_body().accept(*this);
    auto end = emit(Op::JUMP, n.span());
    const auto alternative = index_of(unit_->instructions.size(), {first_, n.span()});
    for (const auto jump : false_jumps)
        patch(jump, alternative);
    if (n.else_body())
        n.else_body()->accept(*this);
    patch(end, index_of(unit_->instructions.size(), {first_, n.span()}));
}
void BytecodeCompiler::visit(const WhileStmt &n) {
    statement();
    auto start = index_of(unit_->instructions.size(), {first_, n.span()});
    std::vector<std::uint32_t> false_jumps;
    condition(n.condition(), n.condition().span(), false_jumps);
    loops_.push_back({start, unit_layout_->ranges.at(&n), {}, {}, true});
    n.body().accept(*this);
    emit(Op::JUMP, n.span(), start);
    const auto end = index_of(unit_->instructions.size(), {first_, n.span()});
    for (const auto jump : false_jumps)
        patch(jump, end);
    for (auto jump : loops_.back().breaks)
        patch(jump, end);
    loops_.pop_back();
}
void BytecodeCompiler::visit(const DoWhileStmt &n) {
    statement();
    const auto start = index_of(unit_->instructions.size(), {first_, n.span()});
    // continue 的重入目标是循环体之后的条件，编译循环体时尚不知道其编号；
    // 先登记未知目标，循环体编译完成后把 continue 跳转修补到条件入口。
    loops_.push_back({0, unit_layout_->ranges.at(&n), {}, {}, false});
    n.body().accept(*this);
    const auto condition_start = index_of(unit_->instructions.size(), {first_, n.span()});
    std::vector<std::uint32_t> false_jumps;
    condition(n.condition(), n.condition().span(), false_jumps);
    emit(Op::JUMP, n.span(), start);
    const auto end = index_of(unit_->instructions.size(), {first_, n.span()});
    for (const auto jump : false_jumps)
        patch(jump, end);
    for (auto jump : loops_.back().continues)
        patch(jump, condition_start);
    for (auto jump : loops_.back().breaks)
        patch(jump, end);
    loops_.pop_back();
}
void BytecodeCompiler::visit(const ForStmt &n) {
    statement();
    n.source().accept(*this);
    auto site = index_of(unit_->iterations.size(), {first_, n.span()});
    const auto slot = unit_layout_->slots.at(&n);
    unit_->iterations.push_back({slot});
    emit(Op::ITER_BEGIN, n.source().span(), site);
    active_iterations_.push_back(site);
    auto next = emit(Op::ITER_NEXT, n.span(), site);
    scopes_.emplace_back();
    scopes_.back().emplace(n.name(), slot);
    // ITER_NEXT 在进入循环体之前初始化循环变量，体内读取不会命中未初始化状态。
    slot_initialized_[slot] = true;
    loops_.push_back({next, unit_layout_->ranges.at(&n), {}, {}, true});
    n.body().accept(*this);
    // 回边前将循环变量与体内局部恢复为未声明状态，下一轮重新使用这些槽位。
    clear(unit_layout_->ranges.at(&n), n.span());
    emit(Op::JUMP, n.span(), next);
    // 耗尽路径与 break 共用此出口，恰好解除一次遍历登记。
    const auto end = emit(Op::ITER_END, n.span(), site);
    active_iterations_.pop_back();
    unit_->instructions[next].b = end;
    for (auto jump : loops_.back().breaks)
        patch(jump, end);
    loops_.pop_back();
    scopes_.pop_back();
}
void BytecodeCompiler::visit(const ReturnStmt &n) {
    statement();
    if (n.value())
        n.value()->accept(*this);
    else
        constant(Value{NullValue{}}, n.span());
    emit(Op::RETURN, n.span());
}
void BytecodeCompiler::visit(const BreakStmt &n) {
    statement();
    clear(loops_.back().locals, n.span());
    loops_.back().breaks.push_back(emit(Op::JUMP, n.span()));
}
void BytecodeCompiler::visit(const ContinueStmt &n) {
    statement();
    // for 的 next 指向 ITER_NEXT；清理局部后直接进入下一轮，保留当前遍历登记。
    // do-while 的条件在循环体之后，此处先记录跳转，等条件入口确定后修补。
    clear(loops_.back().locals, n.span());
    if (loops_.back().next_known)
        emit(Op::JUMP, n.span(), loops_.back().next);
    else
        loops_.back().continues.push_back(emit(Op::JUMP, n.span()));
}
} // namespace myb
