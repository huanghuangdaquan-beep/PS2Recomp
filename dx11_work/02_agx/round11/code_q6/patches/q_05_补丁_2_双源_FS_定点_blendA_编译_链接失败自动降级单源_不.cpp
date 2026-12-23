// 在 GSGlShaders 公有方法区新增：
bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }
bool IsDualSourceActive() const noexcept { return dualSourceActive_; }

// 在 GSGlShaders 私有成员区（紧邻 bool supportsDualSourceBlend_ = false;）新增：
bool dualSourceActive_ = false; // 仅当配置开启 + 驱动支持 + 双源 FS 编译链接均成功时为 true