# 取码阶段 · 批次 5 续：补完 `gs_dx11_vram.cpp` 剩余方法

上一轮 `gs_dx11_vram.h` 完整；`.cpp` 在 `WriteVram` 的 16-bit 分支处中断，`SnapshotVram` 未产出。请从断点继续，只交付 `gs_dx11_vram.cpp` 补全后的完整内容（可重复已给出的辅助函数，保持单文件自洽）。

## 必须补完

1. **`WriteVram`**：2-bit/16-bit 分支按 PSM 写 host 副本（CT16/CT16S/Z16/Z16S 写 16-bit；CT32/CT24/Z32/Z24 写 32-bit，CT24/Z24 掩低 24 位）；写完把对应页 `hostNewer_.set(pageOfOffset(off))`；越界/未支持 PSM 安全返回。
2. **`SnapshotVram(std::vector<uint8_t> &out) const`**：先 `pullGpuInternal()`，再 `out.assign(hostVram_, hostVram_ + vramSize_)`；host 未就绪时 `out.clear()`。
3. 保持与 `gs_dx11_vram.h` 声明一致；`ComputePixelOffset` 维持【实现待定】注释（地址口径以 `GSCpuBackend` 为准）。

## 硬性约束

- 完整代码，不要省略号/伪代码；显式包含所需头；不臆造 API。
- 若本轮截断，结尾标注「未完成: <符号>」，下一轮 `-r` 续问补齐。
