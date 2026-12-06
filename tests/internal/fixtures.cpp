#include "fixtures.hpp"
#include "cli/session.hpp"
#include "platform/console_layout.hpp"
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
EntryBytes MemoryHostIO::read_import(std::string_view path, std::string_view base_directory) {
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
namespace {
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
void VmFixture::push_key(std::string text) {
    keys_.push_back({false, std::move(text)});
}
void VmFixture::push_keys(std::string_view text) {
    // 按 UTF-8 码点切分，保持“一次按键一个字符”的脚本语义。
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto decoded = console::decode(text, offset);
        if (!decoded)
            throw std::invalid_argument("test key text is not valid UTF-8");
        keys_.push_back({false, std::string(text.substr(offset, decoded->bytes))});
        offset += decoded->bytes;
    }
}
void VmFixture::push_key_down(std::string text) {
    key_events_.push_back({MemoryKeyKind::Down, std::move(text)});
}
void VmFixture::push_key_up(std::string text) {
    key_events_.push_back({MemoryKeyKind::Up, std::move(text)});
}
void VmFixture::push_key_down_at(std::string text, std::int64_t at_ms) {
    key_events_.push_back({MemoryKeyKind::Down, std::move(text), at_ms});
}
void VmFixture::push_key_up_at(std::string text, std::int64_t at_ms) {
    key_events_.push_back({MemoryKeyKind::Up, std::move(text), at_ms});
}
void VmFixture::push_focus_lost_at(std::int64_t at_ms) {
    key_events_.push_back({MemoryKeyKind::FocusLost, {}, at_ms});
}
void VmFixture::push_key_event(std::string text) {
    key_events_.push_back({MemoryKeyKind::Key, std::move(text), 0});
}
void VmFixture::push_focus_lost() {
    key_events_.push_back({MemoryKeyKind::FocusLost, {}, 0});
}
void VmFixture::set_clock(std::int64_t milliseconds) {
    clock_ = milliseconds;
}
void VmFixture::set_screen_size(std::uint32_t width, std::uint32_t height) {
    window_ = {width, height};
}
const CompiledProgram &VmFixture::compile(std::string_view source) {
    state_ = std::make_unique<State>();
    state_->io.source = source;
    state_->io.files = import_files_;
    state_->io.keys = keys_;
    state_->io.key_events.assign(key_events_.begin(), key_events_.end());
    state_->io.window = window_;
    state_->io.clock = clock_;
    state_->io.poll_eof = poll_eof_;
    state_->io.flush_failure = flush_failure_;
    return state_->session.compile_entry("fixture.myb");
}
TestRun VmFixture::execute(std::string_view source, bool check) {
    state_ = std::make_unique<State>();
    state_->io.source = source;
    state_->io.files = import_files_;
    state_->io.keys = keys_;
    state_->io.key_events.assign(key_events_.begin(), key_events_.end());
    state_->io.window = window_;
    state_->io.clock = clock_;
    state_->io.poll_eof = poll_eof_;
    state_->io.flush_failure = flush_failure_;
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
    result.screen_draws = state_->io.draws;
    result.visible_draws = state_->io.visible_draws;
    result.staged_draws = state_->io.staged_draws;
    result.key_reads = state_->io.key_reads;
    result.screen_begins = state_->io.screen_begins;
    result.screen_ends = state_->io.screen_ends;
    result.screen_clears = state_->io.screen_clears;
    result.screen_flushes = state_->io.screen_flushes;
    result.screen_publishes = state_->io.screen_publishes;
    result.screen_active = state_->io.screen_active;
    result.screen_dirty = state_->io.screen_dirty;
    result.screen_size = state_->io.window;
    result.clock = state_->io.clock;
    result.sleeps = state_->io.sleeps;
    result.published_rows = state_->io.published_row_history;
    result.published_cells = state_->io.published_cells;
    result.frames = state_->io.frame_rows;
    result.visible_rows = state_->io.visible_rows();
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
