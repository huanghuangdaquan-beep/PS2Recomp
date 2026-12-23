// =============================================================================
// 补丁块：合入 GSDx11Vram 类公有声明区（保留既有 PushGpu() 签名兼容）
// =============================================================================
// 仅上传与 neededPages 相交的活跃脏页（activePages = hostNewer_ & neededPages），
// 按连续脏页区间调用 UpdateSubresource，禁止空转 512 页或整块 4 MiB MAP_WRITE_DISCARD。
bool PushGpuPages(const GSDx11PageSet &neededPages);