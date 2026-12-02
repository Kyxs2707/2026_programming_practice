#include "fixtures.hpp"
#include "cli/session.hpp"
#include <stdexcept>
namespace myb {
std::string resolve_import_path(std::string_view path, std::string_view base_directory) {
    // 先拼接再逐段归一化：绝对路径忽略基准目录，相对路径沿用 Windows 宿主
    // “基准目录 + 分隔符 + 导入路径”的解析顺序。
    std::string joined;
    const bool absolute = (!path.empty() && (path.front() == '/' || path.front() == '\\')) ||
                          (path.size() >= 2 && path[1] == ':');
    if (absolute) {
        joined.assign(path);
    } else {
        joined.assign(base_directory);
        if (!joined.empty() && joined.back() != '/' && joined.back() != '\\')
            joined.push_back('/');
        joined.append(path);
    }
    std::string prefix;
    std::string_view rest = joined;
    if (rest.size() >= 2 && rest[1] == ':') {
        prefix.assign(rest.substr(0, 2));
        rest.remove_prefix(2);
        if (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) {
            prefix.push_back('/');
            rest.remove_prefix(1);
        }
    } else if (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) {
        prefix.assign("/");
        rest.remove_prefix(1);
    }
    std::vector<std::string> parts;
    std::size_t begin = 0;
    while (begin <= rest.size()) {
        const auto separator = rest.find_first_of("/\\", begin);
        const auto end = separator == std::string_view::npos ? rest.size() : separator;
        const auto segment = rest.substr(begin, end - begin);
        if (!segment.empty() && segment != ".") {
            if (segment == "..") {
                if (!parts.empty() && parts.back() != "..")
                    parts.pop_back();
                else if (prefix.empty())
                    parts.emplace_back(segment);
            } else {
                parts.emplace_back(segment);
            }
        }
        if (separator == std::string_view::npos)
            break;
        begin = separator + 1;
    }
    std::string result = prefix;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0 || (!result.empty() && result.back() != '/'))
            result.push_back('/');
        result += parts[i];
    }
    if (result.empty())
        result = ".";
    return result;
}
namespace {
class MemoryHostIO final : public HostIO {
  public:
    std::string source, out, err, entry_path;
    std::vector<std::pair<std::string, std::string>> files;
    std::vector<std::string> imported_paths;
    std::size_t reads{}, calls{}, import_reads{};
    EntryBytes read_entry(std::string_view path) override {
        entry_path = std::string(path);
        return {std::string(path), source};
    }
    EntryBytes read_import(std::string_view path, std::string_view base_directory) override {
        ++import_reads;
        if (path.empty())
            throw IoFailure(ReasonCode::IO, "empty import path", 3);
        if (path.find('\0') != std::string_view::npos)
            throw IoFailure(ReasonCode::IO, "import path contains NUL");
        std::string target = resolve_import_path(path, base_directory);
        imported_paths.push_back(target);
        // 后登记的同名文件覆盖先前的；找不到按宿主缺失文件失败，带 Windows 错误码。
        for (auto entry = files.rbegin(); entry != files.rend(); ++entry) {
            if (entry->first == target)
                return {std::move(target), entry->second};
        }
        // 入口文件自身也可被导入，用于覆盖“入口被直接或间接导入”的环用例。
        if (target == entry_path)
            return {std::move(target), source};
        throw IoFailure(ReasonCode::IO, "cannot open imported source file", 2);
    }
    LineStatus read_line(Utf8Sink &) override {
        ++reads;
        return LineStatus::End;
    }
    void read_text(std::string_view, Utf8Sink &) override {
        throw std::logic_error("unexpected read_text");
    }
    void write_text(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected write_text");
    }
    void write_text_lines(std::string_view, std::span<const std::string_view>) override {
        throw std::logic_error("unexpected write_text_lines");
    }
    void append_text(std::string_view, std::string_view) override {
        throw std::logic_error("unexpected append_text");
    }
    bool file_exists(std::string_view) override { throw std::logic_error("unexpected file_exists"); }
    std::uint64_t file_size(std::string_view) override {
        throw std::logic_error("unexpected file_size");
    }
    void write_stdout(std::string_view text, bool newline) override {
        out += text;
        if (newline)
            out += '\n';
    }
    void write_stderr(std::string_view text) override {
        err += text;
    }
};
void counted_print(NativeContext &ctx, std::span<const Value> args, RootedValue &result) {
    ++static_cast<MemoryHostIO &>(ctx.io).calls;
    builtin_descriptors()[0].invoke(ctx, args, result);
}
void counted_write(NativeContext &ctx, std::span<const Value> args, RootedValue &result) {
    ++static_cast<MemoryHostIO &>(ctx.io).calls;
    builtin_descriptors()[1].invoke(ctx, args, result);
}
} // namespace
struct VmFixture::State {
    EmergencyFailure first;
    MemoryHostIO io;
    std::vector<BuiltinDescriptor> descriptors;
    BuiltinRegistry registry;
    Session session{first, io, registry};
    State() : descriptors(builtin_descriptors().begin(), builtin_descriptors().end()),
              registry(descriptors) {
        for (auto &entry : descriptors) {
            if (entry.name == "print")
                entry.invoke = counted_print;
            else if (entry.name == "write")
                entry.invoke = counted_write;
        }
    }
};
VmFixture::VmFixture() = default;
VmFixture::~VmFixture() = default;
void VmFixture::add_import_file(std::string path, std::string source) {
    import_files_.emplace_back(resolve_import_path(path, "."), std::move(source));
}
const CompiledProgram &VmFixture::compile(std::string_view source) {
    state_ = std::make_unique<State>();
    state_->io.source = source;
    state_->io.files = import_files_;
    return state_->session.compile_entry("fixture.myb");
}
TestRun VmFixture::execute(std::string_view source, bool check) {
    state_ = std::make_unique<State>();
    state_->io.source = source;
    state_->io.files = import_files_;
    TestRun result;
    result.exit_code = state_->session.run({check ? RunMode::Check : RunMode::Run, "fixture.myb"});
    result.stdout_bytes = state_->io.out;
    result.stderr_bytes = state_->io.err;
    if (state_->first.is_set())
        result.failure = state_->first.header();
    result.stdin_reads = state_->io.reads;
    result.native_calls = state_->io.calls;
    result.import_reads = state_->io.import_reads;
    result.imported_paths = state_->io.imported_paths;
    for (const auto &entry : state_->session.call_trace())
        result.call_names.push_back(entry.name);
    return result;
}
TestRun VmFixture::run(std::string_view source) {
    return execute(source, false);
}
TestRun VmFixture::check(std::string_view source) {
    return execute(source, true);
}
} // namespace myb
