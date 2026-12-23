// public 区域新增：
  bool IsDualSourceActive() const noexcept { return dualSourceActive_; }
  // private 区域新增：
  bool dualSourceActive_ = false;