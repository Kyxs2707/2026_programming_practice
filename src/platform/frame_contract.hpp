#pragma once
#include <cstddef>
#include <cstdint>
namespace myb {
/** @brief 帧记录允许的最大列数。 */
inline constexpr std::uint32_t max_frame_columns = 1000;
/** @brief 帧记录允许的最大行数。 */
inline constexpr std::uint32_t max_frame_rows = 1000;
/** @brief 一次虚拟屏幕允许的最大单元数。 */
inline constexpr std::uint64_t max_frame_cells = 100000;
/** @brief 一次运行允许累计的帧文本字节数。 */
inline constexpr std::size_t max_frame_bytes = 64u * 1024u * 1024u;
/**
 * @brief 判断虚拟屏幕尺寸是否在帧记录允许范围内。
 * @param[in] width 可见区列数。
 * @param[in] height 可见区行数。
 * @return 宽高至少为 1、各自不超过上限且总单元数不超过上限时为 true。
 */
constexpr bool valid_frame_size(std::uint32_t width, std::uint32_t height) noexcept {
    return width >= 1 && height >= 1 && width <= max_frame_columns &&
           height <= max_frame_rows &&
           static_cast<std::uint64_t>(width) * height <= max_frame_cells;
}
} // namespace myb
