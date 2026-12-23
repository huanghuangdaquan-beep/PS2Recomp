生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 接入 DSV 槽生命周期并修复深度写差异
[Agent 状态] 接入 DSV 槽位至提交与显示流程
[Agent 状态] 修正 Z32 深度计算与边缘填充差异
[Agent 状态] 验证深度测试与边缘覆盖断言
[思考] 梳理你的代码源文件修改方案
模型输出:
## 结论与根因裁决

1. **DSV 槽生命周期未闭环（①）**：`gs_dx11_backend.cpp` 中 `depthTarget_->AcquireDsvSlot` 从未被调用，`OMSetRenderTargetsAndUnorderedAccessViews` 恒传 `pDepthStencilView = nullptr`；`ResolveDirtySlotsToHostVram()` 仅挂在 `Sync`/`Present`，漏掉了 `Submit` 回退、`LoadClut`、`BeginTransfer`、`UploadImage`、`ClearFramebuffer`、`ConsumeLocalToHostBytes`、`ReadVram`、`WriteVram`、`SnapshotVram` 等 CPU 读回/接管边界；`depthTarget_->InvalidateVramCache()` 也仅在 `Submit` 的一处异常分支调用，未对齐 `clutState_`/`nonIndexedTex_` 的全量失效点。此外，`FlushPending` 在绘制返回 `false` 时无条件调用 `OnDeviceLost`，违反“深度模块粘性回退不触发整卡丢失”的红线。
2. **`I_Z32` `zDiff=286` 根因（②）**：
   - **主因（HLSL 数值精度，`gs_uav_common.hlsl:103-148` & `gs_uav_ps.hlsl:25-38, 210-215`）**：`dsTwoSum` / `dsTwoProd` 缺少 SM5.0 `precise` 限定符，FXC 编译期代数化简将 `s - v` 与 `ca - (ca - a)` 消元，48-bit Double-Single 退化为 24-bit `float32`，导致 `> 2^24` 的 Z32 与斜坡 Z 插值丢低位；同时 `DsToUint32` 中 `if (hiClamped >= 4294967295.0f)` 因 `4294967295.0f` 在 float32 舍入为 `4294967296.0f (2^32)`，会把 `ds.x == 2^32, ds.y < 0` 误钳位到 `0xFFFFFFFFu`，且 `floor(fracPart + 0.5f)` 与边容差外推（`w < 0`）会在边界像素引入 ±1 ULP 偏差。
   - **联动因（覆盖截断，`gs_dx11_backend.cpp:614-618, 768-820`）**：单独开 `PS2X_DX11_Z32_DEPTH=1` 而 `PS2X_DX11_EDGE_COVERAGE=0`（默认）时，UAV 路径仍走 `Draw(3)` `TRIANGLELIST`（半盒截断）+ 严格 `w < 0.0f` 丢弃，边界像素未写入 Z，保留旧 VRAM 深度值。
3. **`F_ZWrite` `edgeDiff=506` 根因（③）**：
   - **主因**：默认关（`PS2X_DX11_Z32_DEPTH=0`）时 `F_ZWrite`（`zmask=false, ztst=1`）被 `EvaluateDepthGate` 拒收走 CPU（`fallback=1, diff=0`）。开启 `PS2X_DX11_Z32_DEPTH=1` 后图元被 DX11 接收，但在 `enableEdgeCoverage=0` 时落入旧 `Draw(3)` + 严格 `w < 0.0f` 路径，与 `GSCpuBackend::DrawTriangle` 的 `v2` 基准 `denom`/`winding`/`kEdgeEpsilon=1e-4f` 边覆盖口径不一致，产生 506 边缘像素差。
   - **已排除项**：核对仓库源码确认 `ZMSK` 极性一致（`gs.zbuf.zmask == true` 为禁写、`false` 为允许写，`EvaluateDepthGate`、`batchZPages_`、`cb.zInfo[3]` 与 `gs_uav_ps.hlsl` 的 `if (g_zInfo.w == 0u)` 均无反转）；`DATE/DATM` 已在 `EvaluateDepthGate` 与 `hwEvaluate` 双重拦截，未串入深度路径；ZBUF 宽统一按 `gs.frame.fbw` 口径对齐。

---

## 配置项与开关口径（默认关，零破坏）

复用 HEAD 已有 `GSDx11Config` 字段，不新增破坏性 ABI：

| 配置字段（`GSDx11Config`） | 环境变量名 | 默认值 | 读取落点 | 语义说明 |
|---|---|---|---|---|
| `bool enableZ32Depth` | `PS2X_DX11_Z32_DEPTH` | `false` (`0`) | `LoadGSDx11ConfigFromEnv()`（`gs_dx11_config.cpp`） | 深度写总开关：关时与现有保守口径完全一致（仅放行 `zmask==true && ztst==1`）；开时 M1 UAV 放行 Z32/Z24 `ALWAYS` 写（精确整数 Z），HW_RT DSV 仅承接 Z24（1:1 D24_UNORM），且 `GEQUAL(2)`/`GREATER(3)` 仍禁止 |
| `bool enableHwRt` | `PS2X_DX11_HW_RT` | `false` (`0`) | `LoadGSDx11ConfigFromEnv()` | 仅当 `enableHwRt && enableZ32Depth` 同时开启时启用 DSV 槽绑定（Z24）；默认关走 M1 UAV 路径 |
| `bool enableEdgeCoverage` | `PS2X_DX11_EDGE_COVERAGE` | `false` (`0`) | `LoadGSDx11ConfigFromEnv()` | 边覆盖全 bbox 四边形开关；本次补丁在 `enableZ32Depth==true` 时自动联动开启全 bbox + `FLAG_EDGE_COVERAGE`，`enableZ32Depth==0` 时完全维持现状 |

---

## ① DSV 槽生命周期接入 Submit / Resolve / Present 补丁

### 补丁 1A：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`
- **落点**：`GSDx11Backend` 私有方法区（紧跟 `SampleTelemetryAndSyncHotSwitchLocked()` 后）与私有成员区（紧跟 `gpuWroteSinceSync_` 后）。
- **改动**：增加 `ResolveDepthSlotsIfDirtyLocked()`、`InvalidateAllVramCachesLocked()` 与 `depthDsvDirty_` 跟踪标记，不改动 `GSRasterBackend` 16 个纯虚接口及 `GSDx11DepthTarget` 现有签名。

```cpp
// 插入位置：gs_dx11_backend.h，SampleTelemetryAndSyncHotSwitchLocked() 声明之后
    // Q5-①：DSV 脏槽回读与全缓存失效统一入口（遵循现有 fence/PullGpu 同步口径，不新增独立线程）
    bool ResolveDepthSlotsIfDirtyLocked() const noexcept;
    void InvalidateAllVramCachesLocked() noexcept;
```

```cpp
// 插入位置：gs_dx11_backend.h，mutable bool gpuWroteSinceSync_ = false; 之后
    // Q5-①：标记自上次 ResolveDirtySlotsToHostVram 后是否有 DSV 槽被绑定写入（避免无 DSV 写时无效遍历）
    mutable bool depthDsvDirty_ = false;
```

### 补丁 1B：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`

#### 落点 1：新增辅助函数 `ResolveDepthSlotsIfDirtyLocked` 与 `InvalidateAllVramCachesLocked`（置于 `GSDx11Backend::Reset()` 之前）

```cpp
bool GSDx11Backend::ResolveDepthSlotsIfDirtyLocked() const noexcept
{
    // 仅在存在脏 DSV 槽且深度模块就绪时执行回读；模块粘性回退时不触发整卡 OnDeviceLost
    if (!depthDsvDirty_ || !depthTarget_ || !depthTarget_->Ready())
    {
        depthDsvDirty_ = false;
        return true;
    }
    const bool ok = depthTarget_->ResolveDirtySlotsToHostVram();
    depthDsvDirty_ = false;
    return ok;
}

void GSDx11Backend::InvalidateAllVramCachesLocked() noexcept
{
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (nonIndexedTex_) nonIndexedTex_->InvalidateVramCache();
    if (depthTarget_) depthTarget_->InvalidateVramCache();
}
```

#### 落点 2：`GSDx11Backend::Reset()`（完整函数替换）

```cpp
void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    depthDsvDirty_ = false;
    ++vramWriteEpoch_;
    if (batcherV2_) { batcherV2_->ClearPending(); batcherV2_->EndFrame(); }
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (nonIndexedTex_) nonIndexedTex_->Reset();
        if (depthTarget_) depthTarget_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}
```

#### 落点 3：`GSDx11Backend::Submit()` 回退/失效点对齐（替换 `Submit` 内 3 处回退块）

```cpp
    // 落点 3a：Submit() 内 if (!res.accepted) 分支（完整替换该 if 块）
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
        return;
    }
```

```cpp
    // 落点 3b：Submit() 内 if (!clutOk) 分支（完整替换该 if 块）
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            InvalidateAllVramCachesLocked();
            return;
        }
```

```cpp
    // 落点 3c：Submit() 内 if (!texOk) 分支（完整替换该 if 块）
        if (!texOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            InvalidateAllVramCachesLocked();
            return;
        }
```

#### 落点 4：CPU 读回/接管与同步边界（`LoadClut` / `BeginTransfer` / `UploadImage` / `TextureFlush` / `Sync` / `Present` / `ClearFramebuffer` / `ConsumeLocalToHostBytes` / `ReadVram` / `WriteVram` / `SnapshotVram`）

```cpp
// 落点 4a：LoadClut() 中 PullGpu 后补 DSV 脏槽回读（替换原 if (vram_ && dxReady_ && !deviceLost_) 块）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }
```

```cpp
// 落点 4b：BeginTransfer()（完整函数替换）
void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽、GPU 脏页与 DSV 脏槽
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() ||
             !vram_->GpuZPages().isEmpty() || depthDsvDirty_))
        {
            vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}
```

```cpp
// 落点 4c：UploadImage()（完整函数替换）
void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽、GPU 脏页与 DSV 脏槽，避免旧 hostVram_ 覆写
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() ||
         !vram_->GpuZPages().isEmpty() || depthDsvDirty_))
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    InvalidateAllVramCachesLocked();
}
```

```cpp
// 落点 4d：TextureFlush()（完整函数替换）
void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    InvalidateAllVramCachesLocked();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}
```

```cpp
// 落点 4e：Sync()（完整函数替换）
void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1 + Q5-①：存在在途异步槽、GPU 脏页或 DSV 脏槽时必须排干回读
        const bool needPull = gpuWroteSinceSync_ || depthDsvDirty_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            // 复用 PullGpu 后的 GPU 顺序同步窗口，将脏 DSV 槽按 Z24 swizzle 回写 hostVram（保留高 8 位）
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() &&
                vram_->GpuZPages().isEmpty() && !depthDsvDirty_)
            {
                gpuWroteSinceSync_ = false;
            }
        }
    }
    if (cpu_) cpu_->Sync(reason);
}
```

```cpp
// 落点 4f：Present() 内 `if (vram_) { ... }` 块（完整替换该 if 块）
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hw
WebChannel 会话已建立并关闭 (SID=7YtZ2V...YamA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_63f376d45faed875 requestId=r_f69d101192245cb4 responseId=rc_dac35bf566aca597
生成遥测: 出 3.9K tok · 解码 31.6 t/s (峰值 833) · 端到端 13.0 t/s · 首字 137.9s · 总 298.1s
