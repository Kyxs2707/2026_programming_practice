#pragma once
namespace myb {
/**
 * @brief 测量构建使用的栈高水位记录器。
 *
 * 仅在定义 MYB_STACK_PROBE 且环境变量 MYB_STACK_REPORT=1 时启用。构造时把当前
 * 线程栈未使用区填充固定字节，析构时找出被改写的下界并输出峰值、reserve 与
 * 预留安全边距。正常构建为空操作，不读取环境变量之外的任何状态，也不写输出。
 *
 * @pre 在目标会话的宿主线程上构造与析构；构造后到析构前不得在其他线程使用同一
 *      对象。填充与扫描会触及已保留栈区的页面，不改变语言可见行为。
 */
class StackProbe {
  public:
    StackProbe() noexcept;
    ~StackProbe() noexcept;
    StackProbe(const StackProbe &) = delete;
    StackProbe &operator=(const StackProbe &) = delete;

  private:
#ifdef MYB_STACK_PROBE
    bool enabled_{};
    void *low_{};
    void *high_{};
    char *start_{};
#endif
};
} // namespace myb
