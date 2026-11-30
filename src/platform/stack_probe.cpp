#include "platform/stack_probe.hpp"
#ifdef MYB_STACK_PROBE
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
namespace myb {
namespace {
/** @brief 栈增长与扫描的页粒度。 */
constexpr std::uintptr_t kPageSize = 4096;
/** @brief 填充时在栈下界保留的安全边距，避免填充本身触发栈溢出。 */
constexpr std::uintptr_t kMargin = 64 * 1024;
/** @brief 填充使用的固定字节，扫描时据此判断页面是否被使用。 */
constexpr unsigned char kPattern = 0xA5;
/** @brief 是否通过环境变量请求输出测量结果。 */
bool report_requested() noexcept {
    char value[4]{};
    const DWORD length = GetEnvironmentVariableA("MYB_STACK_REPORT", value, sizeof value);
    return length == 1 && value[0] == '1';
}
} // namespace

StackProbe::StackProbe() noexcept {
    enabled_ = report_requested();
    if (!enabled_)
        return;
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    if (high <= low || high - low <= kMargin + kPageSize) {
        enabled_ = false;
        return;
    }
    low_ = reinterpret_cast<void *>(low);
    high_ = reinterpret_cast<void *>(high);
    char marker = 0;
    char *const start = &marker;
    start_ = start;
    std::uintptr_t page = reinterpret_cast<std::uintptr_t>(start) & ~(kPageSize - 1);
    const std::uintptr_t stop = low + kMargin;
    // 逐页向下填充。每次只跨越一个页面，让保护页机制逐页扩展栈，避免越界访问。
    while (page >= stop + kPageSize) {
        page -= kPageSize;
        for (std::uintptr_t offset = 0; offset < kPageSize; ++offset)
            *reinterpret_cast<volatile unsigned char *>(page + offset) = kPattern;
    }
}

StackProbe::~StackProbe() noexcept {
    if (!enabled_)
        return;
    const auto low = reinterpret_cast<std::uintptr_t>(low_);
    const auto high = reinterpret_cast<std::uintptr_t>(high_);
    const auto start = reinterpret_cast<std::uintptr_t>(start_);
    std::uintptr_t at = low + kMargin;
    while (at < start && *reinterpret_cast<volatile unsigned char *>(at) == kPattern)
        ++at;
    const auto peak = static_cast<unsigned long long>(high - at);
    const auto reserve = static_cast<unsigned long long>(high - low);
    std::fprintf(stderr, "MYB_STACK_PEAK bytes=%llu reserve=%llu margin=%llu\n", peak, reserve,
                 static_cast<unsigned long long>(kMargin));
}
} // namespace myb
#else
namespace myb {
StackProbe::StackProbe() noexcept = default;
StackProbe::~StackProbe() noexcept = default;
} // namespace myb
#endif
