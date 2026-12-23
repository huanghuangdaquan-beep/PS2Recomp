生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 整合 DX11 合批路径与纹理状态管理
[Agent 状态] 生成 DX11 合批对照清单与集成补丁
[思考] 寻找缺失的批处理文件以继续编译过程
模型输出:
### 裁决与阻塞定位

1. **当前存在硬阻塞（缺失源文件）**：本次上下文末尾引用的 6 个 round4 V2 文件（`gs_dx11_batcher.h`、`gs_dx11_batcher.cpp`、`gs_dx11_batcher.continuation_from_Upload.cpp`、`gs_dx11_tex_state.h`、`gs_dx11_tex_state.cpp`、`shaders/gs_dx11_tex_sample.hlsl`）全部为 `[MISSING FILE]`，且现状仓库的 `gs_uav_ps.hlsl`、`ps2_gs_psm*.h`、`gs_dx11_backend.h`、`gs_dx11_config.cpp`、`CMakeLists.txt` 未贴入。因此，**本清单不对缺失文件的具体类名、私有成员或 HLSL 行号做猜测**，所有逐符号/逐行冲突裁决需在补齐上述文件后完成二次定稿。
2. **已从现状源码定位出的 3 个合入前置失败点**：
   - **CB 顶点槽与合批语义冲突（高危）**：现状 `gs_dx11_backend.cpp` 中 `GsDrawCbCpu`（416B）携带单图元顶点数组 `vPos[3][4]`、`vCol[3][4]`、`vTex[3][4]`、`vZBits[3][4]`，`BindAndDrawGroup` 仅用 `items[start]` 填充。若 `gs_uav_ps.hlsl` 依赖 CB 顶点数据（如双精度 Z 拆位 `vZBits` 或平面/边方程计算）而非纯 VS 插值，V2 多图元合批会直接错画，必须在接入 V2 前确认并解耦。
   - **VRAM 地址单位混用风险**：现状 `FillCbFromBatch` 中 `cb.fbInfo[0] = gs.frame.fbp` 为 **8KiB 页号**（脏页估算处显式 `<< 5u` 转 256B 块号），而 `cb.texInfo[0] = gs.tex0.tbp0 * 256u` 已转为**字节偏移**，`cb.texClut[0] = gs.tex0.cbp` 为 **256B 块号**。V2 `tex_state` 与 HLSL 若未统一单位，采样必错位。
   - **碎片文件不可直接进构建**：`gs_dx11_batcher.continuation_from_Upload.cpp` 属于截断续写片段，必须先与 `gs_dx11_batcher.cpp` 人工合并去重，禁止作为独立编译单元加入 CMake。
3. **总裁决**：采取**严格隔离共存**策略——现状 `FlushPending` / `BindAndDrawGroup` / `BindAndDrawBatch` / `DrawStateSig` / `GsDrawCbCpu` 全部保留不动；通过默认关闭的 `PS2X_DX11_BATCHER_V2=0` 将 V2 挂载为独立旁路，确保开关为 0 时旧路径逐字等价。

### 合入对照表

| 文件 / 模块 | 现状（HEAD=dd71039） | V2 提议（round4） | 处置 | 前置条件 |
| :--- | :--- | :--- | :--- | :--- |
| `src/lib/gs/dx11/gs_dx11_batcher.{h,cpp}` | 无独立 batcher；`GSDx11Backend` 内置 `pending_` + `DrawStateSig` + `FlushPending` | 独立 batcher（拓扑展开、合批、上传） | **共存（直接新增）** | 补齐缺失源码；与 `continuation_from_Upload.cpp` 合并去重；受 `PS2X_DX11_BATCHER_V2` 门控 |
| `src/lib/gs/dx11/gs_dx11_batcher.continuation_from_Upload.cpp` | 无 | `gs_dx11_batcher.cpp` 的续写段 | **弃用（合并后删除）** | 核对与 `gs_dx11_batcher.cpp` 断点拼接，不得单独入 CMake |
| `src/lib/gs/dx11/gs_dx11_tex_state.{h,cpp}` | `FillCbFromBatch` 直接打包 `tex0/tex1/clamp/texa/texclut` 进 `GsDrawCbCpu` | 独立纹理/CLUT 状态打包与校验 | **共存（直接新增）** | 补齐缺失源码；与现状 `DrawStateSig` 字段表、256B 块/字节单位对齐 |
| `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl` | `gs_uav_ps.hlsl` 现行采样路径 | 闭式 swizzle 采样与 CLUT 寻址 HLSL | **共存（直接新增，待校验后 include）** | 补齐缺失源码与 `ps2_gs_psm*.h` 逐 bit 对齐；默认路径不替换现行着色器 |
| `GSDx11Backend::FlushPending` / `BindAndDrawGroup` / `BindAndDrawBatch` | 3 顶点 `TRIANGLELIST`、全对 bbox 拆批、416B `GsDrawCbCpu` | V2 提议新合批发射路径 | **共存（现状保留）** | 开关=0 时原样执行；开关=1 时仅走 V2 分支 |
| `DrawStateSig` / `MakeDrawStateSig` | 已补齐 64-bit `dimx`、`xyOffX/Y`、`aref/datm/aem/colclamp/fogPack/tex1Pack/ctxt` | V2 批键（缺失文件待核） | **以现状为准** | V2 若自带键结构，字段集必须不小于现状 `DrawStateSig` |
| `GsDrawCbCpu`（416B 16B 对齐） | 现状 VS/PS 共用 `b0` 布局 | V2 CB 布局（缺失文件待核） | **现状 `b0` 不动；V2 独立槽位或独立结构** | 禁止破坏旧路径 `sizeof(GsDrawCbCpu) == 416u` 静态断言 |
| `gs_dx11_eval.cpp` (`hwEvaluate`) | 仅放行 `GS_PRIM_TRIANGLE`（3 顶点）、`ZMSK=1 && ZTST==1`、`xyoffset==0` 等 | V2 需放宽拓扑门至 STRIP/FAN/SPRITE | **共存（按开关分流）** | 仅在 `enableBatcherV2=true` 时放宽拓扑检查；其余红线（ZMSK 极性、DATE/ATE/FBA/DTHE/页重叠等）维持不变 |
| `gs_dx11_config.h` / `gs_dx11_config.cpp` | 无 V2 开关 | 新增 `PS2X_DX11_BATCHER_V2` | **补丁新增字段** | 默认值必须为 `false`（0） |
| blend_depth / present / stats / sync_safety（round4 正文描述） | 仓库已有 `mapBlend`/`mapDepthFunc`/`Present`/`MaybeLogStats`/`OnDeviceLost` | 未单独抽文件 | **以仓库现状为准** | 不重做已证伪项（不改 `FRAME_LATENCY=2`、不跨 CLUT 合批、不改 ZMSK 极性） |

### 1. 文件清单与 CMake 接入

- **直接新增进 `PS2X_ENABLE_DX11` 构建的文件**（需在补齐缺失源码并完成合并后接入）：
  - 编译单元（私有源码目录 `ps2xRuntime/src/lib/gs/dx11/`）：
    - `src/lib/gs/dx11/gs_dx11_batcher.cpp`（已合并 `continuation_from_Upload.cpp` 后的完整单文件）
    - `src/lib/gs/dx11/gs_dx11_tex_state.cpp`
  - 私有头文件（同目录，仅 `gs_dx11_*.cpp` 通过相对路径 `#include "gs_dx11_batcher.h"` / `#include "gs_dx11_tex_state.h"` 引用，不暴露到 `include/runtime/gs/` 公共接口层）：
    - `src/lib/gs/dx11/gs_dx11_batcher.h`
    - `src/lib/gs/dx11/gs_dx11_tex_state.h`
  - 着色器文件（纳入 `PS2X_ENABLE_DX11` 的 POST_BUILD 拷贝列表，同步复制到可执行文件旁的 `shaders/` 目录，以便 `D3DCompileFromFile` 解析 `#include`）：
    - `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`
- **命名与符号冲突裁决口径**：
  - 所有新增类型统一使用 `GSDx11BatcherV2`、`GSDx11TexStateV2`（或置于 `namespace dx11_v2`），避免与现状 `gs_dx11_backend.cpp` 匿名命名空间内的 `DrawStateSig`、`VsInputCpu`、`GsDrawCbCpu` 发生 ODR/维护混淆。
  - 若 round4 代码中存在与现状 `GSDx11Bbox`、`GSDx11PageSet`、`GSDx11RingBuffer`、`GSDx11EvalResult` 同名的结构体，一律删除 V2 重复定义，直接 `#include` 仓库现有头文件（`runtime/gs/dx11/gs_dx11_regs.h`、`runtime/gs/dx11/gs_dx11_eval.h`、`gs_dx11_ring.h`、`gs_dx11_vram.h`）。

### 2. 共存开关 `PS2X_DX11_BATCHER_V2` 与回退链

- **新增配置项**：
  - 结构体字段：`GSDx11Config::enableBatcherV2`（`bool`，默认 `false`）
  - 环境变量：`PS2X_DX11_BATCHER_V2`（`0` | `1`，默认 `0`）
- **开关=0 逐字不变保证**：
  - `Submit` 中先判定 `if (config_.enableBatcherV2)`，为 `false` 时直接落入现状逻辑，不触碰 V2 对象、不改变 `hwEvaluate` 参数、不改变 `pending_` 队列与 `DrawStateSig`。
  - `FlushPending` 中仅在 `config_.enableBatcherV2` 为 `true` 时调用 V2 flush；为 `false` 时原样执行现状 `sameStateBatching` / `BindAndDrawBatch` 分支。
- **开关=1 准入与回退链**：
  1. 设备检查：`!dxReady_ || deviceLost_` → 直接 `cpu_->Submit(batch)`。
  2. 准入评估：走 `hwEvaluate`（V2 分支下仅允许在已实现展开的拓扑 `TRIANGLE/TRIANGLESTRIP/TRIANGLEFAN/SPRITE` 放宽 `PrimType` 门；其余红线如 `ZMSK=1 && ZTST==1`、`xyoffset==0`、`FBMSK==0`、`DATE/ATE/PABE/FBA/FGE/DTHE/COLCLAMP/AA1`、纹理页与 GPU/批内页重叠仍保持拒回）。
  3. V2 入队/冲突拆批：若状态签名变化、CLUT 变化、tile/bbox 冲突或 `vertexRing_` 即将超容，先冲刷当前 V2 批次再入队。
  4. 任一步拒绝或绘制失败：立即 `FlushPending()` → `vram_->PullGpu()` → 检查 `device_->Ready()`（异常走 `OnDeviceLost` 粘性接管 CPU）→ `cpu_->Submit(batch)` → `vram_->HostNewer().setAll()` → `++vramWriteEpoch_`。

#### 函数级补丁 1：配置结构与环境变量解析

- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`，`struct GSDx11Config` 末尾（紧跟 `bool statsLogging = false;` 后插入）。

```cpp
    // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
    bool statsLogging = false;
    // Q4：DX11 Batcher V2 共存开关；默认 OFF(0)，关闭时旧 FlushPending/DrawStateSig 逐字不变。
    bool enableBatcherV2 = false; // PS2X_DX11_BATCHER_V2: 0..1
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（未贴出原文，按现有 bool env 解析辅助函数同口径插入，位置在 `statsLogging` 解析行之后）：

```cpp
    // Q4：默认关闭，仅当环境变量显式设为 1 时启用 V2 batcher 旁路
    cfg.enableBatcherV2 = ParseEnvBool("PS2X_DX11_BATCHER_V2", false);
```

#### 函数级补丁 2：`GSDx11Backend` 开关隔离挂点

- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，分别替换 `Reset()`、`Submit(const GSPrimitiveBatch &)`、`FlushPending()`（前置条件：在 `gs_dx11_backend.h` 中声明 `std::unique_ptr<GSDx11BatcherV2> batcherV2_;` 及私有辅助方法 `bool SubmitViaBatcherV2(const GSPrimitiveBatch &batch) noexcept;`、`void FlushBatcherV2() noexcept;`）。

```cpp
void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    // 开关=1 且 V2 实例存在时同步清空 V2 挂起队列，防止跨 Reset 残留图元
    if (batcherV2_) batcherV2_->Reset();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}
```

```cpp
void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // Q4：仅当 PS2X_DX11_BATCHER_V2=1 时进入 V2 准入与回退链；
    // 开关=0 时此分支不触发，下方旧路径逐字保持不变。
    if (config_.enableBatcherV2 && batcherV2_)
    {
        if (SubmitViaBatcherV2(batch))
        {
            ++acceptedCount_;
            return;
        }
        // V2 拒收时严格按既有同步顺序冲刷 GPU 脏页再交 CPU 回退
        FlushPending();
        if (vram_) vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("Submit V2 fallback device lost");
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        return;
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    pending_.push_back(PendingBatch{batch, bm, box});

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：zbuf.zbp 为页单位，同样 <<5 转块单位再入 estimate。
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}
```

```cpp
void GSDx11Backend::FlushPending() noexcept
{
    // Q4：V2 路径开启时先冲刷 V2 挂起批；开关=0 时跳过，旧路径零侵入。
    if (config_.enableBatcherV2 && batcherV2_ && !batcherV2_->Empty())
    {
        FlushBatcherV2();
    }

    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            vram_->CopyTextureMirror(); // P1-1：flush 边界同步只读纹理镜像
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->GpuColorPages().orWith(batchColorPages_);
        vram_->GpuZPages().orWith(batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}
```

### 3. UAV 软路径拓扑改法

- **统一展开至 `TRIANGLELIST`（独立三角 VB 直 `Draw(3*N, 0)`）的口径**：
  - `GS_PRIM_TRIANGLE`（3 顶点）：直接写入 `(v0, v1, v2)`，3 顶点/图元。
  - `GS_PRIM_TRIANGLESTRIP`（`k >= 3` 顶点）：展开为 `k - 2` 个三角形：
    - 偶数 `t`：`(v[t], v[t+1], v[t+2])`；奇数 `t`：`(v[t+1], v[t], v[t+2])`（保持一致绕序，且 PS2 provoking vertex 恒为最后提交顶点 `v[t+2]`，展开后放在第 3 槽）。
    - 当 `!prim.iip`（Flat shading）时，将 `v[t+2]` 的颜色复制到该三角形全部 3 顶点，消除 D3D11 硬件 `nointerpolation` 首顶点（leading vertex）与 PS2 尾顶点（provoking vertex）语义差异。
  - `GS_PRIM_TRIANGLEFAN`（`k >= 3` 顶点）：展开为 `k - 2` 个三角形 `(v0, v[t+1], v[t+2])`，`!prim.iip` 时同样统一取 `v[t+2]` 颜色。
  - `GS_PRIM_SPRITE`（2 顶点 `v0`, `v1`）：
    - 合成 4 角点 `p00=(x0,y0)`、`p10=(x1,y0)`、`p01=(x0,y1)`、`p11=(x1,y1)`，拆为 2 个三角形 `(p00, p10, p11)` 与 `(p00, p11, p01)`（6 顶点）。
    - **关键语义**：PS2 SPRITE 的颜色、Z 与 fog 全部取自 `v1`（非 `v0`），4 角点均须拷贝 `v1` 的 RGBA/Z/fog；纹理坐标仅在两轴做对角组合（`p10` 取 `(u1, v0)` / `(s1, t0)`，`p01` 取 `(u0, v1)` / `(s0, t1)`）；`q` 强制为 `1.0f`（SPRITE 不做透视校正）。
- **独立三角 VB `Draw(3*N)` vs 实例化盒静态 IB + `DrawIndexedInstanced` 的取舍（面向 i3-4170 + HD 4400 UMA 20.8GB/s）**：
  - **独立三角 VB `Draw(3*N)`（推荐一期优先）**：与现状 `VsInputCpu`（56B）和单一 VS/IA 完全兼容，TRI/STRIP/FAN/SPRITE 能在同状态签名下混入同一批次发射，零管线切换。带宽代价为每 SPRITE `6 * 56B = 336B`（1000 个 SPRITE 仅 336KB，对 20.8GB/s UMA 远非瓶颈）。
  - **静态 IB + `DrawIndexedInstanced(6, N, 0, 0, 0)`（仅作二期 SPRITE 专用优化）**：仅在 SPRITE 占比极高且每实例结构体显著小于 `6 * 56B` 时有收益，但会强制按“SPRITE vs 非 SPRITE”拆批并引入第二套 InputLayout + VS，且若与现有 `GsDrawCbCpu` 混用需额外维护实例缓冲。
- **与全对 bbox 拆批的配合**：
  - `computePrimBbox` 现状只读前 3 个顶点（`batch.vertices[0..2]`），V2 放宽拓扑后必须改为遍历 `0 .. batch.vertexCount - 1` 计算整体包围盒（对 SPRITE 为 `min/max(v0, v1)` 裁剪至 scissor，并按半开区间 `[min, max)` 判空）。
  - 同一 STRIP/FAN/SPRITE 展开出的子三角，默认视为单次提交的原图元；跨原图元仍必须在 UAV 软路径判冲突拆批。
  - **必查前置**：`BindAndDrawGroup` 现状仍把单个图元的顶点塞进 `GsDrawCbCpu::vPos/vCol/vTex/vZBits`。合入 V2 前必须核实 `gs_uav_ps.hlsl` 不再读 CB 顶点槽（全部改为 VS→PS 插值传递），否则合批超过 1 个三角形就会复用首图元顶点。

### 4. `tex_state` / HLSL 闭式 swizzle 与仓库 GSMem 逐 bit 对齐清单

由于 `gs_dx11_tex_state.{h,cpp}`、`gs_dx11_tex_sample.hlsl` 与 `ps2_gs_psm*.h` 原文缺失，合入前必须按以下逐 bit 口径核对并明确修改归属：

| 对齐项 | 仓库 GSMem 真值口径（`ps2_gs_psm*.h` / `TargetPixelOffset` / `BlockOffset`） | 常见不一致点 | 处置归属 |
| :--- | :--- | :--- | :--- |
| 基址与步长单位 | `tbp0` / `cbp` 为 256B 块号；`tbw` / `cbw` 为 64px 宽单位；`fbp` / `zbp` 为 8KiB 页号（`= 32` 块） | 现状 `cb.texInfo[0]` 存 `tbp0 * 256u`（字节），而 `cb.texClut[0]` 存 `cbp`（块号）；V2 若直接用块号乘 256 或重复乘 256 会错位 | **改 C++（`tex_state`）**：在 CB 注释与打包层强制统一所有基址单位（建议全部传 256B 块号，或全部传字节偏移并加字段后缀 `_bytes`/`_blocks`） |
| PSM 页尺寸与块序 | `CT32/CT24/T8H/T4HL/T4HH`：64×32 px/page；`CT16/CT16S`：64×64 px/page（16S 块表独立于 16）；`T8`：128×64 px/page；`T4`：128×128 px/page | HLSL 漏分 `CT16` 与 `CT16S` 块表，或对 `T8/T4` 未按 128px 页宽算页号（`tbw` 须按 2 块对齐，奇数 `tbw` 页步长易算错） | **改 HLSL**：以 `ps2_gs_psm*.h` 块表/列/像素位偏移逐表核对，禁止近似公式 |
| 高位通道复用（`T8H/T4HL/T4HH`） | 共享 `CT32` 32-bit 寻址：`T8H` 取 `(word >> 24) & 0xFF`；`T4HL` 取 `(word >> 24) & 0x0F`；`T4HH` 取 `(word >> 28) & 0x0F` | 把 `T8H` 当普通 `T8` 寻址，或把 `T4HL`/`T4HH` 高低半字节写反 | **改 HLSL**：`T8H/T4HL/T4HH` 统一走 `CT32` 地址函数再做位移掩码 |
| `CT24` / `CT16` / `CT16S` Alpha 展开 | `CT24` 忽略 VRAM 高 8 bit，按 `TEXA.TA0` + `AEM`（RGB==0 则 A=0）生成 Alpha；`CT16/16S` 按 bit15 选 `TA0` 或 `TA1` 并应用 `AEM` | 忽略 `TEXA.TA0/TA1` 或 `AEM`，直接硬编码 `A=128/255` | **改 C++ + HLSL**：C++ 传 `ta0/ta1/aem`，HLSL 按 `PixelStorageTraits::Read` 逐 bit 还原 |
| CLUT 寻址（`CSM1` vs `CSM2`） | `CSM1(csm=0)`：`T8` 索引须做槽交换 `(i & 0xE7) \| ((i & 0x08) << 1) \| ((i & 0x10) >> 1)`，基址 `cbp` 块号；`T4` 受 `csa * 16` 偏移。`CSM2(csm=1)`：按 `TEXCLUT(cbw, cou*16 + i, cov)` 查 `cpsm` 页表 | HLSL 漏做 CSM1 8..15 与 16..23 槽交换；或漏接 `csa` 偏移（`T4` 16 项槽位）；或 `CSM2` 直接未实现 | **改 HLSL**（补 CSM1 槽交换与 `csa`）；`CSM2` 未验前 **改 C++（`eval`）** 拒回 CPU，禁止静默错采 |
| `CLAMP.WMS/WMT` 寻址模式 | `0=REPEAT` (`u & (w-1)`)；`1=CLAMP` (`clamp(u,0,w-1)`)；`2=REGION_CLAMP` (`clamp(u,minu,maxu)`)；`3=REGION_REPEAT` (`(u & minu) \| maxu`) | 把模式 `3` 误实现为标准 D3D `MIRROR`（镜像翻转） | **改 HLSL**：PS2 无硬件镜像模式，模式 `3` 必须严格写为 `(u & minu) | maxu` |
| 线性过滤（Bilinear） | texel 中心偏移 `-0.5`（非 FST：`s/q * tw - 0.5`；FST：`u/16.0 - 0.5`）；4 个邻点各自先做 wrap/clamp + CLUT 查找再双线性插值；`tex1.mmin >= 2` 与 `tfx >= 2` 维持回退 | 对 `T8/T4` 索引值先插值再查 CLUT（必然花屏）；或漏 `-0.5` 偏移导致半像素漂移 | **改 HLSL**（先查 CLUT 后插值 + `-0.5` 偏移）；mipmap 仍由 C++ `eval` 拒回 |

### 5. UAV 冲突拆批与跨批资源生命周期

- **tile 位图 vs 现状全对 bbox 拆批**：
  - 现状全对 bbox（`gs_dx11_backend.cpp` `FlushPending` 内层 `for (j = i; j < e; ++j)`）最坏 `O(K^2)`，但无假冲突。
  - V2 tile 位图方案：若取 32×32 px tile，覆盖 2048×2048 仅需 `64 * 64 = 4096` bit（`64` 个 `uint64_t` = **512B**，常驻 L1 cache），每个图元覆盖 tile 判交与置位为 `O(tiles)` 均摊 `O(1)`。
  - **推荐混合口径**：批内先用 512B tile 位图做快速初筛——位图无交则直接合并并置位；位图命中时再回退精确 bbox 列表复核（仅当精确 bbox 也相交才拆批）。这样既避免 tile 粒度假阳性把相邻 UI 强行拆碎，又把绝大多数不重叠图元的检查压到 `O(1)`；单批上限仍受 `config_.batchMaxPrims`（clamp `[1, 256]`）约束。
- **状态变化触发拆批的条件**：
  - 凡现状 `DrawStateSig` 中任一字段不同即拆批，特别强调：**严禁跨 CLUT 合批**（`cbp/cpsm/csm/csa/cld/cou` 任一变化即拆批）、`dimx` 完整 64-bit、`xyOffX/Y`、`aref/datm/aem/colclamp/fogPack/tex1Pack/ctxt`、帧缓冲/深度目标/scissor/fbmsk/blend/depth 状态变化均须拆批。
- **跨批资源生命周期**：
  - **Ring Buffer 容量护栏**：`vertexRing_` / `constRing_` 在单次 `FlushPending()` 内可能连续发射多个子批；若某子批展开顶点数超出剩余 ring 空间或 `Alloc` 失败，必须先解绑已映射切片并按现有口径走 `OnDeviceLost` + 剩余图元按序回退 CPU，严禁越界写。
  - **UAV / SRV 读写屏障（Intel HD 4400 驱动关键点）**：每次 `Draw` 结束后必须立即解绑 `u0`（`vram_->UnbindUav()`）与 `t0..t3`（`PSSetShaderResources(0, 4, nullSrvs)`）。
  - **纹理自读写 hazard**：若某批次 UAV 写入了页集 `W`，后续批次开启纹理采样且 `texPages` 与 `W` 相交，必须先拆批、解绑 `u0`，再执行 `vram_->CopyTextureMirror()` 更新只读镜像，或按现状 `hwEvaluate` 直接回退 CPU（一期建议保持 `TexHwOwnedOverlap` / `TexBatchOverlap` 拒回 CPU，避免批内反复整块 4MiB `CopyResource` 吃光 20.8GB/s UMA 带宽）。

### 6. 风险、验证方式与未验证项

- **开关=0 回归自检（旧路径不变）**：
  1. 静态检查：`PS2X_DX11_BATCHER_V2=0`（及未设置该环境变量）时，确认 `Submit` 与 `FlushPending` 完全不调用 `batcherV2_`，`GsDrawCbCpu` 保持 `static_assert(sizeof == 416u)`。
  2. 运行对比：以 `PS2X_GS_BACKEND=dx11 PS2X_GS_COMPARE=1 PS
WebChannel 会话已建立并关闭 (SID=dxvPKS...QVKA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_809d68a6c6a38b06 requestId=r_9d4bfa4db4a28a94 responseId=rc_8bd74ff9dbee8973
生成遥测: 出 7.4K tok · 解码 10.1 t/s (峰值 181) · 端到端 9.0 t/s · 首字 61.4s · 总 812.5s
