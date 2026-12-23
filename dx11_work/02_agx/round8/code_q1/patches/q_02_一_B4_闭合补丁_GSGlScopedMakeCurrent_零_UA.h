// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：析构仅调用静态 RestoreCurrentStatic(prevDc_, prevRc_)，
// 不持有/解引用 GSGlDevice*，彻底消除作用域内触发 OnDeviceLostLocked()->ctx_.reset() 后的堆 UAF。
// -----------------------------------------------------------------------------
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }
    void Release() noexcept;

private:
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};