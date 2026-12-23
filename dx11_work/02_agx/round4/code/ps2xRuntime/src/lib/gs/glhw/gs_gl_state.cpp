    // 落点：EvaluateGlBatch() 第 4 节深度检查块（替换原 if (!config.enableDepthTest) ... else if ...）
    // 遵守仓库 ZMSK 极性与反深度硬约束：
    // 1) enableDepthTest 默认 OFF，仅放行 zmask==true 且 (zte==0 || ztst==1(Always))；
    // 2) 反深度归一化与深度状态绑定未完成前，即使开启 enableDepthTest 也绝不放行 GEQUAL(2)/GREATER(3)。
    if (!config.enableDepthTest)
    {
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
    else
    {
        // 反深度未完成前仅允许 ZTST=ALWAYS(1) 或关闭 ZTE；GEQUAL(2)/GREATER(3)/NEVER(0) 保序回退 CPU
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
```

### 3.5 脏页标记（其余路径核查）
- **结论**：
  - `FlushPendingLocked()` → `vram_->MarkRtDirtyRect(*rt, batchBbox.x0, batchBbox.y0, batchBbox.x1, batchBbox.y1)` 与 `ClearFramebuffer()` → `MarkRtDirtyRect` 口径一致，**现状正确，无需改**。
  - **额外核查提示**：`BeginTransfer()` 中使用了 `command.bitbltbuf.sbp * 32u` / `dbp * 32u`。在 PS2 硬件 `BITBLTBUF` 中 `sbp/dbp` 本身是 64-word block 单位（不是页号），请核对 `gs_types.h` 中 `GSBitbltbufReg::sbp/dbp` 的存值单位——若存的是原始 block 单位，则此处不应再 `* 32u`（因 `gs_types.h` 未贴入，暂不盲改）。

### 3.6 CT32 / CT24 / CT16 swizzle 写回与 CLUT 读回
- **帧缓冲写回现状**：
  - `EvaluateGlBatch` 当前仅放行 `CT32` / `CT24`，`CT16` / `CT16S` 保守回退 CPU，**准入策略现状正确，无需改**。
  - 实际从 FBO 回写 `hostVram_` 的 swizzle 代码在未贴出的 `gs_gl_vram.cpp`（`PullGpuPagesToHost` / `PullAllGpuDirtyToHost`），运行第 2 节自检的 `ReadVram == GSMem::ReadCT32` 即可直接验证 `gs_gl_vram.cpp` 是否已正确调用 `GSMem::WriteCT32` / `WriteCT24` 且 Y 轴方向与 VS/`glScissor` 一致。
- **附带发现的同源 swizzle bug（`GSGlClutCache::DecodeFromHostVram`）**：
  - `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlClutCache::DecodeFromHostVram()` 当前按线性地址 `(baseBytes + (y * stridePx + x) * 4u)` 读 `hostVram_`，未走 `GSMem::ReadCT32` / `ReadCT16` swizzle，会导致 CSM1 256 色调色板（16×16 布局）跨块读错颜色。
- **最小补丁**（替换 `ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp` 中 `GSGlClutCache::DecodeFromHostVram`，并确保文件顶部包含 `#include "runtime/gs/ps2_gs_memory.h"`）：