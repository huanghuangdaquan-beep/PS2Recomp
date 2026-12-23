// 在 GSGlShaders public 区新增：
    bool IsDualSourceActive() const noexcept { return dualSourceActive_; }

// 在 GSGlShaders private 区新增：
    bool dualSourceActive_ = false;