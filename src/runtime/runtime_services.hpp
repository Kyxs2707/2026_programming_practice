#pragma once
#include <cstdint>
namespace myb {
/**
 * @brief 每一次会话拥有的可变运行时服务，保存跨内置调用仍然有效的状态。
 *
 * 当前只保存伪随机序列状态。构造时用宿主熵播种；调用 seed 后，相同的种子在同一次
 * 会话内产生相同序列，供测试复现。服务由 Session 拥有并借用给 VM 与原生回调，
 * 寿命覆盖整个会话，回调不得保存指向它的引用。
 */
class RuntimeServices final {
  public:
    /** @brief 用宿主熵初始化伪随机序列，避免每次运行得到相同起点。 */
    RuntimeServices() noexcept;
    RuntimeServices(const RuntimeServices &) = delete;
    RuntimeServices &operator=(const RuntimeServices &) = delete;
    /**
     * @brief 用给定 64 位值重置序列状态。
     * @param[in] value 新状态；任意值都产生确定序列，0 也是合法种子。
     */
    void seed(std::uint64_t value) noexcept;
    /**
     * @brief 返回闭区间 [low, high] 内均匀分布的 Int64。
     * @pre low <= high；调用方在进入前完成检查。
     * @return 落在闭区间内的伪随机整数，取模偏差由拒绝采样消除。
     */
    std::int64_t rand_int(std::int64_t low, std::int64_t high) noexcept;

  private:
    /** @brief 推进一次 SplitMix64 状态并返回 64 位输出。 */
    std::uint64_t next_bits() noexcept;
    std::uint64_t state_;
};
} // namespace myb
