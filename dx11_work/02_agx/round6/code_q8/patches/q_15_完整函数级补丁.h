#include <mutex>

class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }

private:
    GSGlDevice *device_ = nullptr;
    std::unique_lock<std::recursive_mutex> lock_;
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool shouldRestore_ = false;
    bool bound_ = false;
};

// 在 GSGlDevice public 区新增（供线程退出或显式交还上下文前调用）：
    void ReleaseCurrentOnThisThread() noexcept;

// 在 GSGlDevice private 区新增（紧接 ownerThreadId_ 之后）：
    mutable std::recursive_mutex contextMtx_;
    std::thread::id boundThreadId_{};
    uint32_t windowCreatorOsTid_ = 0u;
    bool enableHiddenRcReuse_ = false;
    bool strictOwnerThread_ = false;
    bool forceGl33Context_ = false;