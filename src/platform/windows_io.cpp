#include "platform/host_io.hpp"
#include "platform/console_layout.hpp"
#include "source/utf8.hpp"
#define WIN32_LEAN_AND_MEAN
#include <algorithm>
#include <chrono>
#include <climits>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <mmsystem.h>
#ifdef MYB_TEST_HOOKS
#include "test_hooks.hpp"
#endif

namespace myb {
/**
 * @brief 页面发布缓冲的实际存储；保存一次读回的控制台字符单元。
 * 只在页面发布期间存在，容量按可见区大小增长并复用。
 */
struct PagePublishBuffer {
    std::vector<CHAR_INFO> cells;
};
namespace {
/** @brief 抛出只保存宿主原因与已捕获 Windows 代码的无分配异常。 */
[[noreturn]] void io_error(const char *message, DWORD code) {
    throw IoFailure(ReasonCode::IO, message, code);
}
/** @brief 封装读操作，测试构建可分别注入 OS 失败和实际分配失败。 */
BOOL read_bytes(HANDLE handle, void *buffer, DWORD capacity, DWORD &read) {
#ifdef MYB_TEST_HOOKS
    TestHooks::hit(FaultPoint::OsRead);
    if (auto code = TestHooks::take_os_failure(FaultPoint::OsRead)) {
        SetLastError(*code);
        return FALSE;
    }
#endif
    return ReadFile(handle, buffer, capacity, &read, nullptr);
}
/** @brief 封装写操作，返回实际推进的字节数并保留失败时的 OS 代码。 */
BOOL write_bytes(HANDLE handle, const void *buffer, DWORD size, DWORD &written) {
#ifdef MYB_TEST_HOOKS
    TestHooks::hit(FaultPoint::OsWrite);
    if (auto code = TestHooks::take_os_failure(FaultPoint::OsWrite)) {
        SetLastError(*code);
        return FALSE;
    }
#endif
    return WriteFile(handle, buffer, size, &written, nullptr);
}
/** @brief 独占文件句柄；正常关闭报告失败，异常清理只关闭且不抛出异常。 */
struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    ~Handle() noexcept {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
    /** @brief 显式关闭后撤销所有权，失败保留原 OS 代码；失败清理不重复关闭。 */
    void close() {
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::OsClose);
        if (auto code = TestHooks::take_os_failure(FaultPoint::OsClose))
            io_error("file close failed", *code);
#endif
        auto handle = value;
        value = INVALID_HANDLE_VALUE;
        if (!CloseHandle(handle)) {
            const auto code = GetLastError();
            io_error("file close failed", code);
        }
    }
};
/** @brief 将 OS 文本转换的容量上限交给统一资源错误边界。 */
void check_conversion_size(std::size_t size, ErrorSite site) {
    if (size > INT_MAX)
        fail(site, FailureDomain::Resource, ReasonCode::Capacity,
             "Windows text conversion exceeds capacity");
}
/** @brief 严格转换宿主 UTF-8，编码失败不预先决定语言错误阶段。 */
std::wstring wide_text(std::string_view input, ErrorSite site) {
    if (input.empty())
        return {};
    check_conversion_size(input.size(), site);
    const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                                         static_cast<int>(input.size()), nullptr, 0);
    if (!size)
        throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 at Windows boundary", GetLastError());
    std::wstring result(size, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(),
                           static_cast<int>(input.size()), result.data(), size) != size)
        throw IoFailure(ReasonCode::Encoding, "UTF-8 conversion failed", GetLastError());
    return result;
}
/** @brief 严格转换宿主 UTF-16，拒绝孤立代理项并保留 NUL。 */
std::string utf8_text(std::wstring_view input, ErrorSite site) {
    if (input.empty())
        return {};
    check_conversion_size(input.size(), site);
    const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(),
                                         static_cast<int>(input.size()), nullptr, 0, nullptr, nullptr);
    if (!size)
        throw IoFailure(ReasonCode::Encoding, "invalid UTF-16 at Windows boundary", GetLastError());
    std::string result(size, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(),
                          static_cast<int>(input.size()), result.data(), size, nullptr, nullptr) != size)
        throw IoFailure(ReasonCode::Encoding, "UTF-16 conversion failed", GetLastError());
    return result;
}
/** @brief 拒绝路径 NUL，并以启动工作目录拼接相对路径；不创建目录。 */
std::wstring file_path(std::string_view path, std::wstring_view directory, ErrorSite site) {
    if (path.find('\0') != path.npos)
        throw IoFailure(ReasonCode::IO, "path contains NUL");
    auto wide = wide_text(path, site);
    if (wide.empty())
        io_error("empty file path", ERROR_PATH_NOT_FOUND);
    // 盘符相对路径交给 Windows 解析；普通相对路径固定使用启动目录。
    if (wide[0] != L'/' && wide[0] != L'\\' && !(wide.size() > 1 && wide[1] == L':'))
        return std::wstring(directory) + L'\\' + wide;
    return wide;
}
/** @brief 严格分块解码 UTF-8，carry 只保存跨块的未完整字符；sink 增长可触发 GC。 */
void append_utf8(Utf8Sink &sink, std::string &carry, std::string_view input, bool final) {
    carry.append(input);
    std::size_t at = 0;
    while (at < carry.size()) {
        const auto first = static_cast<unsigned char>(carry[at]);
        const std::size_t width = first < 0x80 ? 1 : first >= 0xc2 && first <= 0xdf ? 2
                                                    : first >= 0xe0 && first <= 0xef ? 3
                                                    : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
        if (!width)
            throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
        if (carry.size() - at < width) {
            if (final)
                throw IoFailure(ReasonCode::Encoding, "truncated UTF-8 input");
            break;
        }
        if (!utf8::decode_one(carry, at))
            throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
        at += width;
    }
    if (at)
        sink.append(std::span<const char>(carry.data(), at));
    carry.erase(0, at);
}
/** @brief 按字节写尽普通文件和管道；部分写入继续，零进度停止并报告固定 OS 代码。 */
void write_all(HANDLE handle, std::string_view bytes) {
    std::size_t at = 0;
    while (at < bytes.size()) {
        DWORD written{};
        const auto size = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - at, 65536));
        if (!write_bytes(handle, bytes.data() + at, size, written)) {
            const auto code = GetLastError();
            io_error("file or stream write failed", code);
        }
        if (!written)
            io_error("file or stream write made no progress", ERROR_WRITE_FAULT);
        at += written;
    }
}
/** @brief 按句柄类型写尽 UTF-8 字节或 UTF-16 单元，借用句柄而不关闭。 */
void write_handle(HANDLE handle, std::string_view bytes, ErrorSite site) {
    DWORD mode{};
    if (!GetConsoleMode(handle, &mode)) {
        write_all(handle, bytes);
        return;
    }
    auto wide = wide_text(bytes, site);
    std::size_t at = 0;
    while (at < wide.size()) {
        auto size = std::min<std::size_t>(wide.size() - at, 4096);
        if (at + size < wide.size() && wide[at + size - 1] >= 0xd800 &&
            wide[at + size - 1] <= 0xdbff)
            --size;
        DWORD written{};
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::OsWrite);
        if (auto code = TestHooks::take_os_failure(FaultPoint::OsWrite))
            io_error("console write failed", *code);
#endif
        if (!WriteConsoleW(handle, wide.data() + at, static_cast<DWORD>(size), &written, nullptr)) {
            const auto code = GetLastError();
            io_error("console write failed", code);
        }
        if (!written)
            io_error("console write made no progress", ERROR_WRITE_FAULT);
        at += written;
    }
}
/** @brief 读取一个输入块；零进度、ERROR_HANDLE_EOF 和读端断管都表示 EOF。 */
bool fill_bytes(HANDLE handle, std::string &buffer) {
    char bytes[4096];
    DWORD size{};
    if (!read_bytes(handle, bytes, sizeof(bytes), size)) {
        const auto code = GetLastError();
        if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE)
            return false;
        io_error("input read failed", code);
    }
    buffer.assign(bytes, size);
    return size != 0;
}
/** @brief 读取控制台 UTF-16 块，保留原代码单元以延后验证下一行。 */
bool fill_console(HANDLE handle, std::wstring &buffer) {
    wchar_t units[4096];
    DWORD size{};
#ifdef MYB_TEST_HOOKS
    TestHooks::hit(FaultPoint::OsRead);
    if (auto code = TestHooks::take_os_failure(FaultPoint::OsRead)) {
        if (*code == ERROR_HANDLE_EOF || *code == ERROR_BROKEN_PIPE)
            return false;
        io_error("console read failed", *code);
    }
#endif
    if (!ReadConsoleW(handle, units, 4096, &size, nullptr)) {
        const auto code = GetLastError();
        if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE)
            return false;
        io_error("console read failed", code);
    }
    buffer.assign(units, size);
    return size != 0;
}
/**
 * @brief 逐块划分一行，保留尾 CR 至确定 LF 或 EOF；只把当前行交给编码器。
 * 缓冲最多保存一个 OS 读取块；emit 可以扩容 sink 并触发 GC，所有片段仅借用至调用结束。
 */
template <typename Character, typename Fill, typename Emit>
LineStatus consume_line(std::basic_string<Character> &buffer, bool &ended, Fill fill, Emit emit) {
    bool any = false;
    bool trailing_cr = false;
    for (;;) {
        if (buffer.empty() && !ended)
            ended = !fill(buffer);
        if (buffer.empty() && ended) {
            if (trailing_cr) {
                const Character cr = static_cast<Character>('\r');
                emit(std::basic_string_view<Character>(&cr, 1), false);
            }
            emit({}, true);
            return any ? LineStatus::Line : LineStatus::End;
        }
        const auto lf = buffer.find(static_cast<Character>('\n'));
        auto part = std::basic_string_view<Character>(buffer).substr(0, lf);
        any = any || !part.empty() || lf != buffer.npos;
        if (trailing_cr && (!part.empty() || lf == buffer.npos)) {
            const Character cr = static_cast<Character>('\r');
            emit(std::basic_string_view<Character>(&cr, 1), false);
        }
        trailing_cr = !part.empty() && part.back() == static_cast<Character>('\r');
        if (trailing_cr)
            part.remove_suffix(1);
        emit(part, lf != buffer.npos);
        if (lf != buffer.npos) {
            buffer.erase(0, lf + 1);
            return LineStatus::Line;
        }
        buffer.clear();
    }
}
/** @brief 判断句柄是否属于控制台；管道、文件和关闭句柄都返回 false。 */
bool is_console(HANDLE handle) noexcept {
    DWORD mode{};
    return GetConsoleMode(handle, &mode) != 0;
}
/** @brief 控制台控制事件处理期间的活动页面所有者；同一进程只有一层页面。 */
WindowsHostIO *interrupt_owner = nullptr;
/** @brief 先恢复页面与输入模式，再把控制事件交回系统默认处理。 */
BOOL WINAPI control_handler(DWORD) {
    if (interrupt_owner)
        interrupt_owner->console_interrupt();
    return FALSE;
}
/** @brief 可绘制区域：可见窗口左上角、窗口与缓冲的交集尺寸。 */
struct ConsoleView {
    HANDLE handle{};
    COORD origin{};
    SHORT columns{};
    SHORT rows{};
};
/** @brief 查询可见窗口并把绘制区裁剪到实际缓冲内；失败抛 [IO]。 */
ConsoleView console_view(HANDLE handle) {
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(handle, &info))
        io_error("console size query failed", GetLastError());
    const auto left = info.srWindow.Left;
    const auto top = info.srWindow.Top;
    const auto right = std::min<SHORT>(info.srWindow.Right, static_cast<SHORT>(info.dwSize.X - 1));
    const auto bottom = std::min<SHORT>(info.srWindow.Bottom, static_cast<SHORT>(info.dwSize.Y - 1));
    ConsoleView view{handle, {left, top}, 0, 0};
    if (right >= left)
        view.columns = static_cast<SHORT>(right - left + 1);
    if (bottom >= top)
        view.rows = static_cast<SHORT>(bottom - top + 1);
    return view;
}
/** @brief 把一个输入码点映射为 read_key 文本；控制字符未命名时返回 unknown。 */
std::string character_key(std::uint32_t codepoint) {
    switch (codepoint) {
    case 0x0d:
    case 0x0a:
        return "enter";
    case 0x09:
        return "tab";
    case 0x1b:
        return "esc";
    case 0x08:
    case 0x7f:
        return "backspace";
    case 0x20:
        return "space";
    default:
        break;
    }
    if (codepoint >= 'A' && codepoint <= 'Z')
        return std::string(1, static_cast<char>(codepoint - 'A' + 'a'));
    if (codepoint < 0x20)
        return "unknown";
    std::string text;
    console::append_utf8(text, codepoint);
    return text;
}
/** @brief 功能键虚拟键码到名称的映射；字符键返回空串，交由输入字符继续判断。 */
std::string virtual_key(WORD code) {    switch (code) {
    case VK_RETURN:
        return "enter";
    case VK_SPACE:
        return "space";
    case VK_TAB:
        return "tab";
    case VK_ESCAPE:
        return "esc";
    case VK_BACK:
        return "backspace";
    case VK_DELETE:
        return "delete";
    case VK_UP:
        return "up";
    case VK_DOWN:
        return "down";
    case VK_LEFT:
        return "left";
    case VK_RIGHT:
        return "right";
    case VK_HOME:
        return "home";
    case VK_END:
        return "end";
    case VK_PRIOR:
        return "page_up";
    case VK_NEXT:
        return "page_down";
    case VK_INSERT:
        return "insert";
    default:
        break;
    }
    if (code >= VK_F1 && code <= VK_F12)
        return "f" + std::to_string(code - VK_F1 + 1);
    return {};
}
/** @brief 在原始模式读取期间持有原输入模式，离开作用域时恢复。 */
struct InputModeGuard {
    HANDLE handle{};
    DWORD mode{};
    bool *active{};
    ~InputModeGuard() noexcept {
        SetConsoleMode(handle, mode);
        *active = false;
    }
};
/** @brief 把虚拟键码限制在按键状态表的下标范围内。 */
unsigned key_index(WORD code) noexcept {
    return code < 256 ? code : 255;
}
} // namespace

std::int64_t HostIO::now_ms() {
    // 默认宿主使用 steady_clock；Windows 实现改用 QPC，测试宿主可注入虚拟时钟。
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
void HostIO::sleep_ms(std::int64_t milliseconds) {
    if (milliseconds <= 0) {
        std::this_thread::yield();
        return;
    }
    // 分块等待，避免极长请求在一次性换算或宿主休眠时溢出。
    constexpr std::int64_t chunk = 60000;
    while (milliseconds > 0) {
        const auto part = std::min(milliseconds, chunk);
        std::this_thread::sleep_for(std::chrono::milliseconds(part));
        milliseconds -= part;
    }
}

WindowsHostIO::WindowsHostIO(EmergencyFailure &failure) : failure_(failure) {
    const auto capacity = GetCurrentDirectoryW(0, nullptr);
    if (!capacity)
        fail({failure_, {}}, FailureDomain::Internal, ReasonCode::IO,
             "cannot read working directory", GetLastError());
    working_directory_.resize(capacity);
    const auto used = GetCurrentDirectoryW(capacity, working_directory_.data());
    if (!used || used >= capacity)
        fail({failure_, {}}, FailureDomain::Internal, ReasonCode::IO,
             "cannot read working directory", GetLastError());
    working_directory_.resize(used);
}
std::wstring utf8_to_wide(std::string_view input, ErrorSite site) {
    try {
        return wide_text(input, site);
    } catch (const IoFailure &failure) {
        fail(site, FailureDomain::Internal, failure.reason(), failure.what(), failure.os_code());
    }
}
std::string wide_to_utf8(std::wstring_view input, ErrorSite site) {
    try {
        return utf8_text(input, site);
    } catch (const IoFailure &failure) {
        fail(site, FailureDomain::Internal, failure.reason(), failure.what(), failure.os_code());
    }
}
EntryBytes WindowsHostIO::read_entry(std::string_view path) {
    const ErrorSite site{failure_, {}};
    std::string absolute_path_utf8;
    try {
        const auto wide = file_path(path, working_directory_, site);
        const auto capacity = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
        if (!capacity)
            io_error("cannot resolve source path", GetLastError());
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::EntryPathBuffer);
        if (auto code = TestHooks::take_os_failure(FaultPoint::EntryPathBuffer))
            io_error("cannot resolve source path", *code);
#endif
        std::wstring absolute(capacity, L'\0');
        const auto used = GetFullPathNameW(wide.c_str(), capacity, absolute.data(), nullptr);
        if (!used || used >= capacity)
            io_error("cannot resolve source path", GetLastError());
        absolute.resize(used);
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::EntryPathText);
        if (auto code = TestHooks::take_os_failure(FaultPoint::EntryPathText))
            throw IoFailure(ReasonCode::Encoding, "cannot encode source path", *code);
#endif
        // 完整解析并转换后再发布文本；打开、读取和关闭失败均复用这一绝对路径。
        absolute_path_utf8 = utf8_text(absolute, site);
        Handle file{CreateFileW(absolute.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (file.value == INVALID_HANDLE_VALUE)
            io_error("cannot open source file", GetLastError());
        std::string bytes, block;
        while (fill_bytes(file.value, block))
            bytes.append(block);
        file.close();
        return {std::move(absolute_path_utf8), std::move(bytes)};
    } catch (const IoFailure &failure) {
        // 在拼接入口路径前固定首错，消息分配再次失败时仍保留入口错误退出状态。
        failure_.record_first({FailureDomain::EntryIO, failure.reason(), {}, failure.os_code()});
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::EntryDiagnostic);
#endif
        std::string message(failure.what());
        message += ": ";
        message += absolute_path_utf8.empty() ? path : std::string_view(absolute_path_utf8);
        fail(site, FailureDomain::EntryIO, failure.reason(), message, failure.os_code());
    }
}
EntryBytes WindowsHostIO::read_import(std::string_view path, std::string_view base_directory) {
    // 导入读取与入口读取的区别只在错误归属：本接口只抛无分配 IoFailure，
    // 不记录会话首错，也不把失败映射为 EntryIO；路径解析与读取流程保持一致。
    if (path.find('\0') != std::string_view::npos ||
        base_directory.find('\0') != std::string_view::npos)
        throw IoFailure(ReasonCode::IO, "import path contains NUL");
    // 先在窄字节层拒绝超过转换上限的输入，避免宿主容量故障进入会话首错。
    if (path.size() > INT_MAX || base_directory.size() > INT_MAX)
        throw IoFailure(ReasonCode::Capacity, "import path exceeds conversion capacity");
    const ErrorSite site{failure_, {}};
    auto wide_path = wide_text(path, site);
    if (wide_path.empty())
        io_error("empty import path", ERROR_PATH_NOT_FOUND);
    // 绝对路径原样解析；相对路径拼到基准目录之后，再交给 GetFullPathNameW 归一化。
    std::wstring target;
    const bool absolute = wide_path[0] == L'/' || wide_path[0] == L'\\' ||
                          (wide_path.size() > 1 && wide_path[1] == L':');
    if (absolute) {
        target = std::move(wide_path);
    } else {
        target = wide_text(base_directory, site);
        if (!target.empty())
            target += L'\\';
        target += wide_path;
    }
    const auto capacity = GetFullPathNameW(target.c_str(), 0, nullptr, nullptr);
    if (!capacity)
        io_error("cannot resolve import path", GetLastError());
    std::wstring absolute_wide(capacity, L'\0');
    const auto used = GetFullPathNameW(target.c_str(), capacity, absolute_wide.data(), nullptr);
    if (!used || used >= capacity)
        io_error("cannot resolve import path", GetLastError());
    absolute_wide.resize(used);
    auto absolute_path_utf8 = utf8_text(absolute_wide, site);
    Handle file{CreateFileW(absolute_wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
        io_error("cannot open imported source file", GetLastError());
    std::string bytes, block;
    while (fill_bytes(file.value, block))
        bytes.append(block);
    file.close();
    return {std::move(absolute_path_utf8), std::move(bytes)};
}
void WindowsHostIO::write_stdout(std::string_view bytes, bool append_lf) {
    const auto handle = reinterpret_cast<HANDLE>(active_output());
    write_handle(handle, bytes, {failure_, {}});
    if (append_lf)
        write_handle(handle, "\n", {failure_, {}});
}
void WindowsHostIO::write_stderr(std::string_view bytes) {
    try {
        write_handle(GetStdHandle(STD_ERROR_HANDLE), bytes, {failure_, {}});
    } catch (const IoFailure &failure) {
        fail({failure_, {}}, FailureDomain::Internal, failure.reason(), failure.what(), failure.os_code());
    }
}
void WindowsHostIO::write_emergency() noexcept {
    constexpr char bytes[] = "myb: failure (diagnostic unavailable)\n";
    constexpr wchar_t wide[] = L"myb: failure (diagnostic unavailable)\n";
    const auto handle = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode{};
    const bool console = GetConsoleMode(handle, &mode) != 0;
    constexpr auto length = static_cast<DWORD>(sizeof(bytes) - 1);
    DWORD at = 0;
    try {
        while (at < length) {
#ifdef MYB_TEST_HOOKS
            TestHooks::hit(FaultPoint::OsWrite);
            if (TestHooks::take_os_failure(FaultPoint::OsWrite))
                return;
#endif
            DWORD written{};
            const auto success = console
                ? WriteConsoleW(handle, wide + at, length - at, &written, nullptr)
                : WriteFile(handle, bytes + at, length - at, &written, nullptr);
            if (!success || !written)
                return;
            at += written;
        }
    } catch (...) {
    }
}
void WindowsHostIO::read_text(std::string_view path, Utf8Sink &sink) {
    const auto wide = file_path(path, working_directory_, {failure_, {}});
    Handle file{CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
        io_error("cannot open text file", GetLastError());
    std::string block, carry;
    bool first = true;
    while (fill_bytes(file.value, block)) {
        if (first) {
            carry.append(block);
            if (carry.size() < 3)
                continue;
            if (carry.starts_with("\xef\xbb\xbf"))
                carry.erase(0, 3);
            block.swap(carry);
            carry.clear();
            first = false;
        }
        append_utf8(sink, carry, block, false);
    }
    append_utf8(sink, carry, {}, true);
    file.close();
}
void WindowsHostIO::write_text(std::string_view path, std::string_view text) {
    const auto wide = file_path(path, working_directory_, {failure_, {}});
    if (!utf8::valid(text))
        throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 text");
    Handle file{CreateFileW(wide.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
        io_error("cannot create text file", GetLastError());
    write_all(file.value, text);
    file.close();
}
LineStatus WindowsHostIO::read_line(Utf8Sink &sink) {
    start_input();
    const auto handle = reinterpret_cast<HANDLE>(input_handle_);
    if (!input_console_) {
        std::string carry;
        return consume_line(input_bytes_, input_end_,
                            [&](std::string &buffer) { return fill_bytes(handle, buffer); },
                            [&](std::string_view part, bool final) { append_utf8(sink, carry, part, final); });
    }
    std::wstring carry;
    bool held_control_z = false;
    bool emitted = false;
    const auto status = consume_line(input_wide_, input_end_,
        [&](std::wstring &buffer) { return fill_console(handle, buffer); },
        [&](std::wstring_view part, bool final) {
            if (held_control_z && !part.empty()) {
                const char control_z = '\x1a';
                sink.append(std::span<const char>(&control_z, 1));
                held_control_z = false;
                emitted = true;
            }
            if (!emitted && carry.empty() && !held_control_z && part == L"\x1a") {
                held_control_z = true;
                return;
            }
            carry.append(part);
            auto count = carry.size();
            if (!final && count && carry.back() >= 0xd800 && carry.back() <= 0xdbff)
                --count;
            const auto bytes = utf8_text(std::wstring_view(carry).substr(0, count), {failure_, {}});
            if (!bytes.empty()) {
                sink.append(std::span<const char>(bytes.data(), bytes.size()));
                emitted = true;
            }
            carry.erase(0, count);
        });
    if (held_control_z && !emitted) {
        input_end_ = true;
        input_wide_.clear();
        return LineStatus::End;
    }
    return status;
}
WindowsHostIO::~WindowsHostIO() noexcept {
    restore_console();
}
std::uintptr_t WindowsHostIO::active_output() noexcept {
    if (page_output_)
        return page_output_;
    return reinterpret_cast<std::uintptr_t>(GetStdHandle(STD_OUTPUT_HANDLE));
}
std::uintptr_t WindowsHostIO::draw_target() noexcept {
    // 页面内绘制只改后台缓冲，可见页面在 screen_flush 时才更新一次。
    if (page_back_)
        return page_back_;
    return active_output();
}
void WindowsHostIO::start_input() {
    if (input_started_)
        return;
    const auto handle = GetStdHandle(STD_INPUT_HANDLE);
    input_handle_ = reinterpret_cast<std::uintptr_t>(handle);
    DWORD mode{};
    input_console_ = GetConsoleMode(handle, &mode) != FALSE;
    input_started_ = true;
}
void WindowsHostIO::restore_console() noexcept {
    if (control_handler_) {
        SetConsoleCtrlHandler(control_handler, FALSE);
        control_handler_ = false;
        if (interrupt_owner == this)
            interrupt_owner = nullptr;
    }
    // 页面退出、运行时错误、Ctrl+C 与析构共用这一路径：按键状态与等待精度一并还原。
    clear_key_state(true);
    if (timer_period_) {
        timeEndPeriod(1);
        timer_period_ = false;
    }
    const auto page = reinterpret_cast<HANDLE>(page_output_);
    const auto back = reinterpret_cast<HANDLE>(page_back_);
    // 先撤销页面状态；即使后续恢复步骤失败，也不会重复关闭或重复发布。
    page_output_ = 0;
    page_back_ = 0;
    page_dirty_ = false;
    page_cells_ = 0;
    page_dirty_all_ = false;
    page_dirty_rows_.clear();
    page_publish_.reset();
    if (page) {
        const auto original = reinterpret_cast<HANDLE>(original_output_);
        if (original) {
            // 先切回原缓冲，再按光标、属性、代码页的顺序恢复可见状态。
            SetConsoleActiveScreenBuffer(original);
            if (cursor_saved_) {
                CONSOLE_CURSOR_INFO cursor{original_cursor_size_,
                                           original_cursor_visible_ ? TRUE : FALSE};
                SetConsoleCursorInfo(original, &cursor);
            }
            if (attributes_saved_)
                SetConsoleTextAttribute(original, original_attributes_);
            if (cursor_saved_)
                SetConsoleCursorPosition(original, {original_cursor_x_, original_cursor_y_});
            if (code_page_saved_)
                SetConsoleOutputCP(original_output_cp_);
        }
        original_output_ = 0;
        CloseHandle(page);
    }
    if (back)
        CloseHandle(back);
    if (input_mode_saved_) {
        SetConsoleMode(reinterpret_cast<HANDLE>(input_handle_), saved_input_mode_);
        input_mode_saved_ = false;
    }
}
void WindowsHostIO::console_interrupt() noexcept {
    restore_console();
}
KeyEvent WindowsHostIO::read_key() {
    start_input();
    if (!input_console_)
        return read_pipe_key(input_handle_);
    return read_console_key(input_handle_);
}
KeyEvent WindowsHostIO::read_pipe_key(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    for (;;) {
        if (!input_bytes_.empty()) {
            const auto first = static_cast<unsigned char>(input_bytes_[0]);
            const std::size_t width = first < 0x80 ? 1 : first >= 0xc2 && first <= 0xdf ? 2
                                                        : first >= 0xe0 && first <= 0xef ? 3
                                                        : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
            if (!width)
                throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
            if (input_bytes_.size() >= width) {
                const auto decoded = console::decode(input_bytes_, 0);
                if (!decoded)
                    throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
                input_bytes_.erase(0, decoded->bytes);
                return {false, character_key(decoded->value)};
            }
            if (input_end_)
                throw IoFailure(ReasonCode::Encoding, "truncated UTF-8 input");
        } else if (input_end_) {
            return {true, {}};
        }
        std::string block;
        if (fill_bytes(handle, block))
            input_bytes_ += block;
        else
            input_end_ = true;
    }
}
KeyEvent WindowsHostIO::key_with_repeat(std::string text, std::uint32_t repeat) {
    const auto remaining = repeat > 1 ? repeat - 1 : 0;
    repeat_pending_ = static_cast<std::uint16_t>(std::min<std::uint32_t>(remaining, 0xffff));
    repeat_text_ = repeat_pending_ ? text : std::string();
    return {false, std::move(text)};
}
KeyEvent WindowsHostIO::read_console_key(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    if (repeat_pending_) {
        --repeat_pending_;
        return {false, repeat_text_};
    }
    // key_down 与非阻塞查询从平台取出但尚未交出的按键先于新的阻塞读取返回，保持事件顺序。
    if (!key_buffer_.empty()) {
        auto text = std::move(key_buffer_.front());
        key_buffer_.pop_front();
        return {false, std::move(text)};
    }
    if (!input_wide_.empty()) {
        const auto first = static_cast<std::uint32_t>(input_wide_[0]);
        if (first >= 0xdc00 && first <= 0xdfff)
            throw IoFailure(ReasonCode::Encoding, "invalid UTF-16 console input");
        if (first >= 0xd800 && first <= 0xdbff) {
            if (input_wide_.size() < 2)
                throw IoFailure(ReasonCode::Encoding, "truncated UTF-16 console input");
            const auto second = static_cast<std::uint32_t>(input_wide_[1]);
            if (second < 0xdc00 || second > 0xdfff)
                throw IoFailure(ReasonCode::Encoding, "invalid UTF-16 console input");
            input_wide_.erase(0, 2);
            return {false, character_key(0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00))};
        }
        input_wide_.erase(0, 1);
        return {false, character_key(first)};
    }
    if (input_end_)
        return {true, {}};
    DWORD mode{};
    if (!GetConsoleMode(handle, &mode))
        io_error("console input mode query failed", GetLastError());
    // 这里只临时切换本次读取的模式；页面进入时保存的恢复模式由 screen_begin 单独持有。
    bool transient_mode = true;
    InputModeGuard guard{handle, mode, &transient_mode};
    // 保留 ENABLE_PROCESSED_INPUT，使 Ctrl+C 仍交给系统中断处理。
    if (!SetConsoleMode(handle, ENABLE_PROCESSED_INPUT))
        io_error("console input mode change failed", GetLastError());
    for (;;) {
        INPUT_RECORD record{};
        DWORD read{};
        if (!ReadConsoleInputW(handle, &record, 1, &read)) {
            const auto code = GetLastError();
            if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
                input_end_ = true;
                return {true, {}};
            }
            io_error("console key read failed", code);
        }
        if (!read || record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) {
            if (read && record.EventType == FOCUS_EVENT && !record.Event.FocusEvent.bSetFocus)
                clear_key_state(false);
            continue;
        }
        const auto &key = record.Event.KeyEvent;
        if (auto name = virtual_key(key.wVirtualKeyCode); !name.empty())
            return key_with_repeat(std::move(name), key.wRepeatCount);
        const auto unit = static_cast<std::uint32_t>(key.uChar.UnicodeChar);
        if (!unit) {
            // 修饰键、锁定键、输入法处理键等无字符事件不产生按键结果，
            // 继续等待下一个字符或命名键，避免一次物理按键先闪现 unknown。
            continue;
        }
        if (unit >= 0xdc00 && unit <= 0xdfff)
            return key_with_repeat("unknown", key.wRepeatCount);
        if (unit >= 0xd800 && unit <= 0xdbff) {
            // 非 BMP 字符分两个事件到达；把紧随其后的低代理项并回同一码点。
            for (;;) {
                INPUT_RECORD next{};
                DWORD next_read{};
                if (!ReadConsoleInputW(handle, &next, 1, &next_read)) {
                    const auto code = GetLastError();
                    if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
                        input_end_ = true;
                        return {true, {}};
                    }
                    io_error("console key read failed", code);
                }
                if (!next_read || next.EventType != KEY_EVENT || !next.Event.KeyEvent.bKeyDown) {
                    if (next_read && next.EventType == FOCUS_EVENT &&
                        !next.Event.FocusEvent.bSetFocus)
                        clear_key_state(false);
                    continue;
                }
                const auto low = static_cast<std::uint32_t>(next.Event.KeyEvent.uChar.UnicodeChar);
                if (low >= 0xdc00 && low <= 0xdfff)
                    return key_with_repeat(character_key(0x10000 + ((unit - 0xd800) << 10) +
                                                         (low - 0xdc00)),
                                           key.wRepeatCount);
                // 高代理项后不是低代理项：当前按键记为 unknown，并把后续字符放回缓冲。
                if (low)
                    input_wide_.push_back(static_cast<wchar_t>(low));
                return key_with_repeat("unknown", 1);
            }
        }
        return key_with_repeat(character_key(unit), key.wRepeatCount);
    }
}
KeyPoll WindowsHostIO::poll_key() {
    start_input();
    if (!input_console_)
        return poll_pipe_key(input_handle_);
    return poll_console_key(input_handle_);
}
KeyPoll WindowsHostIO::poll_console_key(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    for (;;) {
        if (repeat_pending_) {
            --repeat_pending_;
            return {KeyStatus::Key, repeat_text_};
        }
        // 已从平台取出的按键先于新事件返回，保持按下、抬起与自动重复的事件顺序。
        if (!key_buffer_.empty()) {
            auto text = std::move(key_buffer_.front());
            key_buffer_.pop_front();
            return {KeyStatus::Key, std::move(text)};
        }
        if (!input_wide_.empty()) {
            const auto first = static_cast<std::uint32_t>(input_wide_[0]);
            if (first >= 0xdc00 && first <= 0xdfff) {
                input_wide_.erase(0, 1);
                return {KeyStatus::Key, "unknown"};
            }
            if (first >= 0xd800 && first <= 0xdbff) {
                if (input_wide_.size() < 2) {
                    input_wide_.clear();
                    return {KeyStatus::Key, "unknown"};
                }
                const auto second = static_cast<std::uint32_t>(input_wide_[1]);
                input_wide_.erase(0, 2);
                if (second < 0xdc00 || second > 0xdfff)
                    return {KeyStatus::Key, "unknown"};
                return {KeyStatus::Key,
                        character_key(0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00))};
            }
            input_wide_.erase(0, 1);
            return {KeyStatus::Key, character_key(first)};
        }
        if (input_end_)
            return {KeyStatus::End, {}};
        DWORD available{};
        if (!GetNumberOfConsoleInputEvents(handle, &available)) {
            const auto code = GetLastError();
            if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
                input_end_ = true;
                return {KeyStatus::End, {}};
            }
            io_error("console input query failed", code);
        }
        if (!available)
            return {KeyStatus::None, {}};
        // 最多处理当前批次；每次循环结束都回到缓冲检查，保证返回顺序。
        for (DWORD left = available; left > 0 && key_buffer_.empty() && !input_end_; --left)
            read_console_event(raw);
    }
}
KeyPoll WindowsHostIO::poll_pipe_key(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    for (;;) {
        if (!input_bytes_.empty()) {
            const auto first = static_cast<unsigned char>(input_bytes_[0]);
            const std::size_t width = first < 0x80 ? 1 : first >= 0xc2 && first <= 0xdf ? 2
                                                        : first >= 0xe0 && first <= 0xef ? 3
                                                        : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
            if (!width)
                throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
            if (input_bytes_.size() >= width) {
                const auto decoded = console::decode(input_bytes_, 0);
                if (!decoded)
                    throw IoFailure(ReasonCode::Encoding, "invalid UTF-8 input");
                input_bytes_.erase(0, decoded->bytes);
                return {KeyStatus::Key, character_key(decoded->value)};
            }
            if (input_end_)
                throw IoFailure(ReasonCode::Encoding, "truncated UTF-8 input");
        } else if (input_end_) {
            return {KeyStatus::End, {}};
        }
        // 管道先看可读字节量；没有数据立即返回 None，绝不调用阻塞读取。
        if (GetFileType(handle) == FILE_TYPE_PIPE) {
            DWORD available{};
            if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
                const auto code = GetLastError();
                if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
                    input_end_ = true;
                    continue;
                }
                io_error("input availability query failed", code);
            }
            if (!available)
                return {KeyStatus::None, {}};
        }
        std::string block;
        if (fill_bytes(handle, block))
            input_bytes_ += block;
        else
            input_end_ = true;
    }
}
void WindowsHostIO::read_console_event(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    INPUT_RECORD record{};
    DWORD read{};
    if (!ReadConsoleInputW(handle, &record, 1, &read)) {
        const auto code = GetLastError();
        if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
            input_end_ = true;
            return;
        }
        io_error("console key read failed", code);
    }
    if (!read)
        return;
    if (record.EventType == FOCUS_EVENT) {
        if (!record.Event.FocusEvent.bSetFocus)
            clear_key_state(false);
        return;
    }
    if (record.EventType != KEY_EVENT)
        return;
    const auto &key = record.Event.KeyEvent;
    const auto index = key_index(key.wVirtualKeyCode);
    if (!key.bKeyDown) {
        key_names_[index].clear();
        return;
    }
    const auto repeat = std::max<std::uint32_t>(key.wRepeatCount, 1);
    // 一次事件最多展开 65535 次重复；这是台端重复计数的上限，保持与 read_key 一致。
    const auto emit = [&](std::string text) {
        for (std::uint32_t i = 0; i < repeat; ++i)
            key_buffer_.push_back(text);
    };
    if (auto name = virtual_key(key.wVirtualKeyCode); !name.empty()) {
        key_names_[index] = name;
        emit(std::move(name));
        return;
    }
    const auto unit = static_cast<std::uint32_t>(key.uChar.UnicodeChar);
    if (!unit) {
        key_names_[index].clear();
        return;
    }
    if (unit >= 0xd800 && unit <= 0xdbff) {
        if (key_high_surrogate_) {
            // 前一个高代理项无法配对：先交出 unknown，当前高代理项留待下一条记录配对。
            key_names_[index] = "unknown";
            key_high_surrogate_ = unit;
            key_buffer_.push_back("unknown");
            return;
        }
        key_high_surrogate_ = unit;
        key_names_[index] = "unknown";
        return;
    }
    if (unit >= 0xdc00 && unit <= 0xdfff) {
        if (!key_high_surrogate_) {
            key_names_[index] = "unknown";
            key_buffer_.push_back("unknown");
            return;
        }
        const auto high = key_high_surrogate_;
        key_high_surrogate_ = 0;
        auto name = character_key(0x10000 + ((high - 0xd800) << 10) + (unit - 0xdc00));
        key_names_[index] = name;
        emit(std::move(name));
        return;
    }
    if (key_high_surrogate_) {
        // 高代理项后不是低代理项：先交出 unknown，再把当前字符按顺序排在其后。
        key_high_surrogate_ = 0;
        auto current = character_key(unit);
        key_names_[index] = current;
        key_buffer_.push_back("unknown");
        emit(std::move(current));
        return;
    }
    auto name = character_key(unit);
    key_names_[index] = name;
    emit(std::move(name));
}
void WindowsHostIO::drain_console_events(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    for (;;) {
        DWORD available{};
        if (!GetNumberOfConsoleInputEvents(handle, &available)) {
            const auto code = GetLastError();
            if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) {
                input_end_ = true;
                return;
            }
            io_error("console input query failed", code);
        }
        if (!available || input_end_)
            return;
        for (DWORD left = available; left > 0 && !input_end_; --left)
            read_console_event(raw);
    }
}
bool WindowsHostIO::key_down(std::string_view key) {
    start_input();
    if (!input_console_ || key.empty())
        return false;
    drain_console_events(input_handle_);
    return std::any_of(key_names_.begin(), key_names_.end(),
                       [&](const std::string &name) { return name == key; });
}
void WindowsHostIO::clear_key_state(bool clear_buffer) noexcept {
    for (auto &name : key_names_)
        name.clear();
    repeat_pending_ = 0;
    repeat_text_.clear();
    key_high_surrogate_ = 0;
    if (clear_buffer)
        key_buffer_.clear();
}
void WindowsHostIO::start_clock() {
    if (clock_frequency_)
        return;
    LARGE_INTEGER frequency{};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0)
        io_error("monotonic clock query failed", GetLastError());
    clock_frequency_ = frequency.QuadPart;
}
std::int64_t WindowsHostIO::now_ms() {
    start_clock();
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter))
        io_error("monotonic clock read failed", GetLastError());
    const auto ticks = counter.QuadPart > 0 ? counter.QuadPart : 0;
    // 先分整秒再换算余数，避免计数器乘以 1000 造成 64 位溢出。
    auto milliseconds = (ticks / clock_frequency_) * 1000 +
                        (ticks % clock_frequency_) * 1000 / clock_frequency_;
    // 同一会话内保证不回退；QPC 本身单调，这里只防御底层异常跳变。
    if (milliseconds < last_now_ms_)
        milliseconds = last_now_ms_;
    else
        last_now_ms_ = milliseconds;
    return milliseconds;
}
void WindowsHostIO::sleep_ms(std::int64_t milliseconds) {
    if (milliseconds <= 0) {
        Sleep(0);
        return;
    }
    // 超长等待分块，避免换算成 DWORD 时截断；Sleep 只承诺“至少等待”。
    constexpr std::int64_t chunk = 60000;
    while (milliseconds > 0) {
        const auto part = std::min(milliseconds, chunk);
        Sleep(static_cast<DWORD>(part));
        milliseconds -= part;
    }
}
ScreenSize WindowsHostIO::screen_size() {
    const auto handle = reinterpret_cast<HANDLE>(active_output());
    if (!is_console(handle))
        return {80, 25};
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(handle, &info))
        io_error("console size query failed", GetLastError());
    const auto width = static_cast<std::uint32_t>(info.srWindow.Right - info.srWindow.Left + 1);
    const auto height = static_cast<std::uint32_t>(info.srWindow.Bottom - info.srWindow.Top + 1);
    return {std::max<std::uint32_t>(1, width), std::max<std::uint32_t>(1, height)};
}
void WindowsHostIO::clear_console(std::uintptr_t raw) {
    const auto handle = reinterpret_cast<HANDLE>(raw);
    const auto view = console_view(handle);
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(handle, &info))
        io_error("console size query failed", GetLastError());
    if (!attributes_saved_) {
        original_attributes_ = info.wAttributes;
        attributes_saved_ = true;
    }
    if (view.columns > 0 && view.rows > 0) {
        const auto count = static_cast<DWORD>(view.columns) * static_cast<DWORD>(view.rows);
        DWORD written{};
        if (!FillConsoleOutputCharacterW(handle, L' ', count, view.origin, &written))
            io_error("console clear failed", GetLastError());
        if (!FillConsoleOutputAttribute(handle, original_attributes_, count, view.origin, &written))
            io_error("console clear failed", GetLastError());
    }
    if (!SetConsoleCursorPosition(handle, view.origin))
        io_error("console cursor move failed", GetLastError());
    SetConsoleTextAttribute(handle, original_attributes_);
}
void WindowsHostIO::screen_clear() {
    const auto handle = reinterpret_cast<HANDLE>(draw_target());
    if (!is_console(handle))
        return;
    clear_console(reinterpret_cast<std::uintptr_t>(handle));
    // 页面内清屏只改后台缓冲；所有行都必须在下一次发布时更新。
    if (page_back_) {
        page_dirty_ = true;
        mark_all_rows();
    }
}
void WindowsHostIO::mark_all_rows() {
    const auto handle = reinterpret_cast<HANDLE>(page_back_ ? page_back_ : page_output_);
    if (!is_console(handle)) {
        page_dirty_all_ = true;
        return;
    }
    const auto view = console_view(handle);
    page_dirty_rows_.assign(static_cast<std::size_t>(std::max<SHORT>(view.rows, 0)), 1);
    page_dirty_all_ = true;
}
std::vector<std::uint8_t> &WindowsHostIO::dirty_rows(std::size_t rows) {
    if (page_dirty_rows_.size() != rows)
        page_dirty_rows_.assign(rows, 0);
    return page_dirty_rows_;
}
void WindowsHostIO::screen_draw(std::int64_t row, std::int64_t col, std::string_view text,
                                std::uint8_t fg, std::uint8_t bg) {
    const auto handle = reinterpret_cast<HANDLE>(draw_target());
    if (!is_console(handle))
        return;
    // 绘制边界取可见窗口与缓冲的较小值，缓冲不足时按实际可写区裁剪。
    const auto view = console_view(handle);
    if (row < 0 || row >= view.rows)
        return;
    const ScreenSize area{static_cast<std::uint32_t>(view.columns),
                          static_cast<std::uint32_t>(view.rows)};
    const auto cells = console::clip_line(area, row, col, text);
    if (cells.empty())
        return;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(handle, &info))
        io_error("console size query failed", GetLastError());
    if (!attributes_saved_) {
        original_attributes_ = info.wAttributes;
        attributes_saved_ = true;
    }
    const auto attribute = static_cast<WORD>((static_cast<WORD>(bg) << 4) | fg);
    const auto origin_y = static_cast<SHORT>(view.origin.Y + static_cast<SHORT>(row));
    std::size_t at = 0;
    while (at < cells.size()) {
        // 合并连续列，减少定位与写入次数；宽字符占位由输入单元宽度决定。
        std::size_t end = at + 1;
        while (end < cells.size() &&
               cells[end].column == cells[end - 1].column + cells[end - 1].width)
            ++end;
        std::wstring run;
        for (auto index = at; index < end; ++index)
            run += wide_text(cells[index].text, {failure_, {}});
        const auto column = static_cast<SHORT>(view.origin.X + static_cast<SHORT>(cells[at].column));
        if (!SetConsoleCursorPosition(handle, {column, origin_y}))
            io_error("console cursor move failed", GetLastError());
        if (!SetConsoleTextAttribute(handle, attribute))
            io_error("console color change failed", GetLastError());
        DWORD written{};
        if (!WriteConsoleW(handle, run.data(), static_cast<DWORD>(run.size()), &written, nullptr))
            io_error("console draw failed", GetLastError());
        if (written != run.size())
            io_error("console draw made no progress", ERROR_WRITE_FAULT);
        at = end;
    }
    SetConsoleTextAttribute(handle, original_attributes_);
    if (page_back_) {
        page_dirty_ = true;
        auto &rows = dirty_rows(static_cast<std::size_t>(std::max<SHORT>(view.rows, 0)));
        const auto index = static_cast<std::size_t>(row);
        if (index < rows.size())
            rows[index] = 1;
        else
            page_dirty_all_ = true;
    }
}
void WindowsHostIO::screen_flush() {
    if (!page_output_ || !page_back_ || !page_dirty_)
        return;
    const auto visible = reinterpret_cast<HANDLE>(page_output_);
    const auto back = reinterpret_cast<HANDLE>(page_back_);
    if (!is_console(visible) || !is_console(back))
        return;
    // 两个缓冲尺寸可能因窗口缩放而分离；复制可见窗口左上起的交集，避免滚屏。
    const auto visible_view = console_view(visible);
    const auto back_view = console_view(back);
    const auto columns = std::min<SHORT>(visible_view.columns, back_view.columns);
    const auto rows = std::min<SHORT>(visible_view.rows, back_view.rows);
    if (columns <= 0 || rows <= 0)
        return;
    const auto cell_count = static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows);
    // 发布缓冲按可见区容量复用；分配失败向上抛 std::bad_alloc，由统一边界映射为资源错误。
    if (!page_publish_)
        page_publish_ = std::make_unique<PagePublishBuffer>();
    if (cell_count > page_cells_) {
        page_publish_->cells.resize(cell_count);
        page_cells_ = cell_count;
    }
    // 窗口尺寸或可见窗口位置变化后，旧行号不再对应同一屏幕位置，保守地重新发布全部行。
    const bool geometry_changed =
        published_columns_ != static_cast<std::uint32_t>(columns) ||
        published_rows_ != static_cast<std::uint32_t>(rows) ||
        published_visible_x_ != visible_view.origin.X ||
        published_visible_y_ != visible_view.origin.Y ||
        published_back_x_ != back_view.origin.X || published_back_y_ != back_view.origin.Y;
    if (page_dirty_all_ || geometry_changed)
        page_dirty_rows_.assign(static_cast<std::size_t>(rows), 1);
    else
        dirty_rows(static_cast<std::size_t>(rows));
    const COORD size{columns, rows};
    const COORD buffer_origin{0, 0};
    std::size_t first = 0;
    while (first < static_cast<std::size_t>(rows)) {
        if (!page_dirty_rows_[first]) {
            ++first;
            continue;
        }
        std::size_t end = first + 1;
        while (end < static_cast<std::size_t>(rows) && page_dirty_rows_[end])
            ++end;
        // 只读回、只写入连续脏行的区段；跨段发布保持同一次调用的顺序。
        const auto segment = static_cast<SHORT>(end - first);
        SMALL_RECT read_area{back_view.origin.X,
                             static_cast<SHORT>(back_view.origin.Y + static_cast<SHORT>(first)),
                             static_cast<SHORT>(back_view.origin.X + columns - 1),
                             static_cast<SHORT>(back_view.origin.Y + static_cast<SHORT>(first) +
                                                segment - 1)};
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::OsRead);
        if (auto code = TestHooks::take_os_failure(FaultPoint::OsRead))
            io_error("console page publish read failed", *code);
#endif
        if (!ReadConsoleOutputW(back, page_publish_->cells.data(), size, buffer_origin, &read_area))
            io_error("console page publish read failed", GetLastError());
        SMALL_RECT write_area{
            visible_view.origin.X,
            static_cast<SHORT>(visible_view.origin.Y + static_cast<SHORT>(first)),
            static_cast<SHORT>(visible_view.origin.X + columns - 1),
            static_cast<SHORT>(visible_view.origin.Y + static_cast<SHORT>(first) + segment - 1)};
#ifdef MYB_TEST_HOOKS
        TestHooks::hit(FaultPoint::OsWrite);
        if (auto code = TestHooks::take_os_failure(FaultPoint::OsWrite))
            io_error("console page publish write failed", *code);
#endif
        if (!WriteConsoleOutputW(visible, page_publish_->cells.data(), size, buffer_origin,
                                 &write_area))
            io_error("console page publish write failed", GetLastError());
        first = end;
    }
    // 只有全部脏行区段成功写出后才清除标记；失败保留，脚本可在同一次运行中重试。
    page_dirty_ = false;
    page_dirty_all_ = false;
    std::fill(page_dirty_rows_.begin(), page_dirty_rows_.end(), std::uint8_t{0});
    published_columns_ = static_cast<std::uint32_t>(columns);
    published_rows_ = static_cast<std::uint32_t>(rows);
    published_visible_x_ = visible_view.origin.X;
    published_visible_y_ = visible_view.origin.Y;
    published_back_x_ = back_view.origin.X;
    published_back_y_ = back_view.origin.Y;
}
void WindowsHostIO::screen_begin() {
    if (page_output_)
        return;
    const auto original = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!is_console(original))
        return;
    start_input();
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!GetConsoleScreenBufferInfo(original, &info))
        io_error("console size query failed", GetLastError());
    CONSOLE_CURSOR_INFO cursor{};
    if (!GetConsoleCursorInfo(original, &cursor))
        io_error("console cursor query failed", GetLastError());
    const auto page = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE,
                                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                CONSOLE_TEXTMODE_BUFFER, nullptr);
    if (page == INVALID_HANDLE_VALUE)
        io_error("console page create failed", GetLastError());
    // 先发布可恢复状态，后续任一步失败都走同一恢复路径。
    original_output_ = reinterpret_cast<std::uintptr_t>(original);
    page_output_ = reinterpret_cast<std::uintptr_t>(page);
    original_attributes_ = info.wAttributes;
    attributes_saved_ = true;
    original_cursor_size_ = cursor.dwSize;
    original_cursor_visible_ = cursor.bVisible != FALSE;
    original_cursor_x_ = info.dwCursorPosition.X;
    original_cursor_y_ = info.dwCursorPosition.Y;
    cursor_saved_ = true;
    original_output_cp_ = GetConsoleOutputCP();
    code_page_saved_ = original_output_cp_ != 0;
    try {
        const auto columns = static_cast<SHORT>(info.srWindow.Right - info.srWindow.Left + 1);
        const auto rows = static_cast<SHORT>(info.srWindow.Bottom - info.srWindow.Top + 1);
        if (!SetConsoleScreenBufferSize(page, {columns, rows}))
            io_error("console page resize failed", GetLastError());
        if (!SetConsoleActiveScreenBuffer(page))
            io_error("console page switch failed", GetLastError());
        CONSOLE_CURSOR_INFO hidden{cursor.dwSize, FALSE};
        if (!SetConsoleCursorInfo(page, &hidden))
            io_error("console cursor change failed", GetLastError());
        if (!SetConsoleCursorPosition(page, {0, 0}))
            io_error("console cursor move failed", GetLastError());
        if (!SetConsoleOutputCP(CP_UTF8))
            io_error("console code page change failed", GetLastError());
        // 页面内保持原始按键模式和窗口事件，使 poll_key 不必每次切换模式即可非阻塞读取；
        // 保留 ENABLE_PROCESSED_INPUT，使 Ctrl+C 仍交给系统中断处理。退出时统一恢复。
        if (input_console_) {
            DWORD mode{};
            const auto input = reinterpret_cast<HANDLE>(input_handle_);
            if (!GetConsoleMode(input, &mode))
                io_error("console input mode query failed", GetLastError());
            saved_input_mode_ = mode;
            input_mode_saved_ = true;
            if (!SetConsoleMode(input, ENABLE_PROCESSED_INPUT | ENABLE_WINDOW_INPUT))
                io_error("console input mode change failed", GetLastError());
        }
        clear_key_state(true);
        // 页面期间把 Windows 计时精度提高到 1 ms；恢复路径与 Ctrl+C 都调用 timeEndPeriod。
        if (timeBeginPeriod(1) == TIMERR_NOERROR)
            timer_period_ = true;
        if (!control_handler_) {
            interrupt_owner = this;
            if (!SetConsoleCtrlHandler(control_handler, TRUE)) {
                interrupt_owner = nullptr;
                io_error("console handler registration failed", GetLastError());
            }
            control_handler_ = true;
        }
        screen_clear();
        // 后台缓冲与可见页面同尺寸；页面内的清屏与绘制只写这里。
        const auto back = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE,
                                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                    CONSOLE_TEXTMODE_BUFFER, nullptr);
        if (back == INVALID_HANDLE_VALUE)
            io_error("console back page create failed", GetLastError());
        page_back_ = reinterpret_cast<std::uintptr_t>(back);
        if (!SetConsoleScreenBufferSize(back, {columns, rows}))
            io_error("console back page resize failed", GetLastError());
        screen_clear();
        page_dirty_ = true;
        page_dirty_all_ = true;
    } catch (...) {
        restore_console();
        throw;
    }
}
void WindowsHostIO::screen_end() noexcept {
    restore_console();
}
} // namespace myb
