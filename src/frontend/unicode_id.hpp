#pragma once

#include "frontend/unicode_id_tables.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace myb::unicode_id {

/** @brief 一个被排除码点的类别与建议替代码点。 */
struct ExclusionInfo {
    ExclusionKind kind;
    /// 兼容汉字与全角 ASCII 的有效替代码点；E1 字符固定为 0。
    char32_t replacement;
};

namespace detail {

/** @brief 在升序区间表中二分查找码点。 */
template <std::size_t N>
inline bool in_ranges(std::uint32_t code_point, const CodePointRange (&ranges)[N]) noexcept {
    std::size_t low = 0;
    std::size_t high = N;
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        if (code_point < ranges[middle].first) {
            high = middle;
        } else if (code_point > ranges[middle].last) {
            low = middle + 1;
        } else {
            return true;
        }
    }
    return false;
}

/** @brief 在升序映射表中二分查找源码点。 */
template <std::size_t N>
inline const CodePointMapping *find_mapping(std::uint32_t code_point,
                                            const CodePointMapping (&mappings)[N]) noexcept {
    std::size_t low = 0;
    std::size_t high = N;
    while (low < high) {
        const std::size_t middle = low + (high - low) / 2;
        if (code_point < mappings[middle].source) {
            high = middle;
        } else if (code_point > mappings[middle].source) {
            low = middle + 1;
        } else {
            return &mappings[middle];
        }
    }
    return nullptr;
}

} // namespace detail

/** @brief 判断码点能否作为标识符首字符；ASCII 走常量比较。 */
inline bool is_identifier_start(char32_t code_point) noexcept {
    if (code_point < 0x80) {
        return (code_point >= U'A' && code_point <= U'Z') ||
               (code_point >= U'a' && code_point <= U'z') || code_point == U'_';
    }
    return detail::in_ranges(static_cast<std::uint32_t>(code_point), kIdentifierStart);
}

/** @brief 判断码点能否作为标识符后续字符；ASCII 走常量比较。 */
inline bool is_identifier_continue(char32_t code_point) noexcept {
    if (code_point < 0x80) {
        return (code_point >= U'A' && code_point <= U'Z') ||
               (code_point >= U'a' && code_point <= U'z') ||
               (code_point >= U'0' && code_point <= U'9') || code_point == U'_';
    }
    return detail::in_ranges(static_cast<std::uint32_t>(code_point), kIdentifierContinue);
}

/**
 * @brief 查询码点是否属于 D78 排除的字符。
 * @return 排除类别与建议替代码点；不在排除范围时返回空值。
 */
inline std::optional<ExclusionInfo> classify_excluded(char32_t code_point) noexcept {
    if (code_point < 0x80)
        return std::nullopt;
    const auto value = static_cast<std::uint32_t>(code_point);
    for (const auto &range : kExclusionRanges) {
        if (value >= range.first && value <= range.last)
            return ExclusionInfo{range.kind, 0};
    }
    if (const auto *mapping = detail::find_mapping(value, kCompatibilityMappings))
        return ExclusionInfo{ExclusionKind::CompatibilityIdeograph,
                             static_cast<char32_t>(mapping->target)};
    if (detail::in_ranges(value, kFullwidthRanges))
        return ExclusionInfo{ExclusionKind::FullwidthForm,
                             static_cast<char32_t>(value - 0xFEE0)};
    return std::nullopt;
}

} // namespace myb::unicode_id
