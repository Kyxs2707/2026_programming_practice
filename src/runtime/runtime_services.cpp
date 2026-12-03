#include "runtime/runtime_services.hpp"
#include <chrono>
#include <random>

namespace myb {
namespace {
/** @brief 组合宿主熵与高精度计时；random_device 不可用时退回计时值。 */
std::uint64_t entropy_seed() noexcept {
    const auto ticks = static_cast<std::uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    try {
        std::random_device device;
        const auto high = (static_cast<std::uint64_t>(device()) << 32) ^
                          static_cast<std::uint64_t>(device());
        return high ^ ticks;
    } catch (...) {
        return ticks;
    }
}
} // namespace

RuntimeServices::RuntimeServices() noexcept : state_(entropy_seed()) {}

void RuntimeServices::seed(std::uint64_t value) noexcept {
    state_ = value;
}

std::uint64_t RuntimeServices::next_bits() noexcept {
    // SplitMix64：状态只做加法，输出经三轮移位与乘法混合。
    state_ += 0x9E3779B97F4A7C15ull;
    auto mixed = state_;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ull;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBull;
    return mixed ^ (mixed >> 31);
}

std::int64_t RuntimeServices::rand_int(std::int64_t low, std::int64_t high) noexcept {
    // 用无符号减法覆盖整个 Int64 区间；跨度为 2^64 时溢出为 0，表示不再取模。
    const auto span = static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low) + 1ull;
    std::uint64_t offset = 0;
    if (span == 0) {
        offset = next_bits();
    } else {
        // 拒绝小于 2^64 mod span 的样本，使取模结果在 [0, span) 内均匀。
        const auto threshold = (0ull - span) % span;
        std::uint64_t sample = 0;
        do {
            sample = next_bits();
        } while (sample < threshold);
        offset = sample % span;
    }
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(low) + offset);
}
} // namespace myb
