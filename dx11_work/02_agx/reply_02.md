生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补完 DX11 渲染后端设计及接口实现细节
[Agent 状态] 编写 GSDx11Backend 完整头文件定义
[思考] 编写后端头文件以继续第2节的代码输出
模型输出:
接续上一轮 `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h` 截断处，完整补全 **§2.1–§7**。

---

## 2. DX11 GS 光栅后端总体架构（续）

### 2.1 完整公有头文件（无 Win32 / D3D11 头文件污染）

`GSDx11Backend` 通过 PImpl（`struct Impl`）把 `<d3d11_1.h>`、`<dxgi1_2.h>`、`<wrl/client.h>` 及内部包装的 `GSCpuBackend cpu_`、`std::unique_ptr<GSCpuBackend> refCpu_` 全部隐藏在 `src/lib/gs/dx11/gs_dx11_backend.cpp` 中，避免 `gs_frontend.cpp` 或 `ps2_runtime.cpp` 引入任何 Win32 符号而与 raylib 5.5 冲突。

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/gs_backend.h"

#include <cstdint>
#include <memory>
#include <vector>

struct GSRegisters;

struct GSDx11Capabilities
{
    uint32_t featureLevel = 0;
    bool supportsNoOverwriteStructuredSrv = false;
    bool supportsDualSourceBlend = false;
    bool isWarpAdapter = false;
    bool ready = false;
    bool deviceLost = false;
};

struct GSDx11RuntimeStats
{
    uint64_t primSubmitted = 0;
    uint64_t primAcceptedUav = 0;
    uint64_t primAcceptedHwRt = 0;
    uint64_t primFallbackCpu = 0;
    uint64_t uavFlushes = 0;
    uint64_t pushPagesTotal = 0;
    uint64_t pullPagesTotal = 0;
    uint64_t clutReloadsSkipped = 0;
    uint64_t zeroContribCount = 0;
    uint64_t compareFrames = 0;
    uint64_t compareMismatchFrames = 0;
};

class GSDx11Backend final : public GSRasterBackend
{
public:
    explicit GSDx11Backend(const GSDx11Config &config = LoadGSDx11ConfigFromEnv());
    ~GSDx11Backend() override;

    GSDx11Backend(const GSDx11Backend &) = delete;
    GSDx11Backend &operator=(const GSDx11Backend &) = delete;
    GSDx11Backend(GSDx11Backend &&) = delete;
    GSDx11Backend &operator=(GSDx11Backend &&) = delete;

    // 非虚辅助扩展（不动 GSRasterBackend 17 个虚函数签名）
    void SetDisplayRegisters(const GSRegisters *regs);
    void SetCpuRasterThreads(uint32_t participants);
    bool IsDxReady() const;
    bool IsDeviceLost() const;
    GSDx11Capabilities GetCapabilities() const;
    GSDx11RuntimeStats GetStats() const;

    // GSRasterBackend 16 个纯虚方法（与 gs_backend.h 逐字一致）
    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;

    void Submit(const GSPrimitiveBatch &batch) override;
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;

    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;

    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 【新增】工厂：按环境变量选择 DX11 或 CPU；DX11 不可用/未编译/初始化失败时返回 GSCpuBackend
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);
```

### 2.2 总体架构各子系统

1. **后端内部成员布局（`GSDx11Backend::Impl`）**：
   - `GSCpuBackend cpu_`：必选，承担所有回退路径（传输、CLUT、点/线/精灵、未支持格式/状态、一期 `Present`）及设备丢失后的全接管。
   - `std::unique_ptr<GSCpuBackend> refCpu_` + `std::vector<uint8_t> refVram_`：仅 `PS2X_GS_COMPARE=1` 时创建，以独立 4 MiB 显存镜像全部 17 虚调用，在 `Present` 边界逐像素比对。
   - `GSDx11Device device_`、`GSDx11Vram vram_`、`GSDx11ClutRing clutRing_`、`GSDx11DynamicRing dynRing_`、`GSDx11Shaders shaders_`、`GSDx11PerfLadder perfLadder_`。

2. **设备与上下文（`GSDx11Device`，后端独占）**：
   - 不做进程级全局 COM 单例（规避 DLL/CRT 退出顺序与 `setRasterBackend` 重建问题），由 `Impl` 独占持有 `ID3D11Device` + `ID3D11DeviceContext`（Immediate Context，单队列串行）。
   - 按 `{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0}` 依次创建；`PS2X_GS_DX11_WARP=1` 时切 `D3D_DRIVER_TYPE_WARP`。
   - 启动时一次性探测：`D3D11_FEATURE_D3D11_OPTIONS::MapNoOverwriteOnDynamicBufferSRV`、`MISC_BUFFER_STRUCTURED + D3D11_USAGE_DYNAMIC` 实测创建、双源混合 `SRC1_ALPHA` 的 `CreateBlendState` 实测校验。
   - **错误检查预算制**：每完成 `errCheckBudget` 次 flush（默认 64）才调用一次 `GetDeviceRemovedReason()`；一旦失败立即置位粘性 `deviceLost_ = true`、`dxReady_ = false`。

3. **VRAM 双副本与 8 KB 页集（`GSDx11PageSet` + `GSDx11Vram`）**：
   - 4 MiB = 512 页 × 8192 B，`GSDx11PageSet` 用 `uint64_t words[8]`（512 bit）表示。
   - 维护 `gpuColor_`（GPU 写颜色脏页）、`gpuZ_`（GPU 写深度脏页）、`hostNewer_`（CPU 写脏页）。
   - GPU `vramBuf` 为 4 MiB `RWStructuredBuffer<uint>`（`1048576 × uint32_t`），配套 4 MiB `D3D11_USAGE_STAGING` 读回缓冲。
   - **UAV 解绑规则**：每次 `pushGpu()`（`UpdateSubresource`）或 `pullGpu()`（`CopySubresourceRegion` 到 Staging）前，若 `uavBound_ == true`，先以空 UAV 调用 `OMSetRenderTargetsAndUnorderedAccessViews` 解绑并置 `uavBound_ = false`，下次 Draw 前懒重绑。
   - **纹理页冲突**：开纹理图元的 `texPages` 与 `gpuColor_ | gpuZ_` 或批内 `batchColorPages | batchZPages` 相交即拒并保序回退。

4. **CLUT 槽环（`GSDx11ClutRing`）**：
   - 64 槽 × 256 项 × 4 字节（64 KB）`StructuredBuffer<uint>`；跟踪 `clutEpoch_` 与上次 `(cbp, cpsm, csm, csa, cld, cbw, cou, cov, vramWriteEpoch_)` 备忘录，一致且无 VRAM 写入时直接跳过 flush 与 256 项重读。
   - 槽位环绕覆盖前若仍有排队批次引用旧槽位，必先 `flushPending()`。

5. **批聚合与动态缓冲环（`GSDx11DynamicRing`）**：
   - **一期默认 M1 UAV 路径**：每个通过 `hwEvaluate` 的三角形打包为 16B 对齐的 `GpuPrimRecord`，`flushPending()` 上传后逐图元发 `Draw(4, 1)`（bbox 四边形 `TRIANGLESTRIP`）；单图元每像素至多 1 个 fragment，无 interlock 竞争，跨 Draw 由 D3D11 单队列 UAV 写有序性保证。
   - **动态缓冲环红线**：无 `ID3D11Fence` 前保守策略为**每帧 `D3D11_MAP_WRITE_DISCARD` 重置、不跨帧复用**；对齐强制 16B（非 2 的幂回退 16B）；`PS2X_GS_DX11_RING_REUSE=1` 默认关闭，仅在 `supportsNoOverwriteStructuredSrv == true` 时启用同帧 `MAP_NO_OVERWRITE`，不支持则自动回落 `DISCARD`。
   - **实验性 HW_RT 路径（默认 OFF）**：同状态 run 合并 + 强制 bbox 重叠检查；FBP/ZBP 切换前将旧 RTV 内容写回 `vramBuf` UAV。

6. **HLSL SM5.0 着色器组织（`gs_dx11_shaders.cpp`）**：
   - 源码按模块拆分为 `< 24 KB` 字面量运行时拼接（规避 MSVC C2026）；`#define NOMINMAX`；全局只读表用 `static const uint`（无构造式数组初始化）；cbuffer 数组用 `uint4[4]`（禁止 `uint[16]`）；禁用 `linear`/`pass` 等保留字。
   - VS 用 `SV_VertexID` 生成 bbox 四边形，NDC Y 为 `1.0f - (y / 1024.0f)`；PS 用 `SV_Position`（`pos.xy`）与 `RWStructuredBuffer<uint> vram : register(u0)`。
   - **双单精度 Z（`ds`）**：CPU 将 `GSVertex::z`（`double`）用 `std::bit_cast<uint64_t>` 拆为 `uint2(lo, hi)`，HLSL 以 `dsFromDoubleBits` + Knuth Two-Sum / Dekker Two-Product 计算 `zd = z0 + (z1 - z0) * w1 + (z2 - z0) * w2`，`zv = uint(float(zd + 0.5))`。
   - **16-bit 原子 RMW**：PSM `2/10/50/58` 使用 `InterlockedAnd` + `InterlockedOr`（带 `out` 原值参数）更新半字。

7. **与 `GS` 前端的接线方式（`gs_frontend.cpp`）**：
   - `GS::GS()` 与 `GS::init()` 改为通过 `CreateGSRasterBackendFromEnv(&m_regs)` 构造 `m_backend`：仅当编译期 `PS2X_ENABLE_DX11=1` 且 `PS2X_GS_BACKEND=dx11` 时构造 `GSDx11Backend`，否则直接返回 `GSCpuBackend`。
   - `GSDx11Backend::Initialize()` 若设备创建或着色器编译失败（含 `PS2X_GS_FAIL_TEST`），置 `dxReady_ = false`，无缝转交内部 `cpu_`，绝不抛未捕获异常或静默错渲染。
   - `GS::setRasterBackend(std::unique_ptr<GSRasterBackend>)` 保持原逻辑不变（切换前已调用 `Flush()` + `Sync(GSSyncReason::Reset)` + `SnapshotVram()`，新后端 `Initialize(m_localMemoryStorage, m_localMemorySize)` 自动衔接）。

---

## 3. 17 个虚方法逐个职责映射

不变量：每次写 VRAM 操作递增单调序号 `writeSeq_`；任何回退 `cpu_` 的写/绘操作之前，必先 `flushPending()` 并按需 `pullGpu(affectedPages)`；`PS2X_GS_COMPARE=1` 时所有 17 个方法按相同顺序镜像调用 `refCpu_`。

| # | 虚方法 | DX11 内部职责与执行顺序 | 先 Flush 还是先判准入 / 回退与保序保证 |
|---|---|---|---|
| 1 | `~GSDx11Backend()` | 先 `Flush()`，再按顺序释放 GPU COM 对象与 `cpu_`/`refCpu_`；开启诊断时打印最终 `[prof]`。 | 无条件安全析构。 |
| 2 | `Initialize(vram, vramSize)` | 1. 存 `hostVram_`/`vramSize_`；2. 调 `cpu_.Initialize`（按 `PS2X_GS_DX11_CPU_ASYNC` 设异步）；3. 若 `COMPARE=1` 建 4 MiB `refVram_` 与 `refCpu_`；4. 建 D3D11 设备/探测能力/建 `vramBuf`+Staging/编 SM5.0 着色器；5. `hostNewer_.setAll()`，清 `gpuColor_`/`gpuZ_`。 | 设备/能力/shader 任一失败或命中 `FAIL_TEST` → `dxReady_=false`，全路径回退 `cpu_`。 |
| 3 | `Reset()` | 1. 清空挂起批次并重置动态环/CLUT 环/备忘录/`writeSeq_=0`；2. 调 `cpu_.Reset()`（及 `refCpu_`）；3. `hostNewer_.setAll()`，清 `gpuColor_`/`gpuZ_`。 | `!dxReady_ \|\| deviceLost_` 仅调 `cpu_.Reset()`；粘性 `deviceLost_` 不清除。 |
| 4 | `Submit(batch)` | 1. 若 `COMPARE=1` 先镜像 `refCpu_->Submit(batch)`；2. 若 `!dxReady_ \|\| deviceLost_` 直转 `cpu_.Submit(batch)`；3. **先判准入** `hwEvaluate(batch, evalCtx)`；4. **通过**：检查 `hwEvaluateBatchMerge`（冲突先 `flushPending()`），入队并更新 `batchColorPages`/`batchZPages`；5. **拒绝**：先 `flushPending()` → `pullGpu(affectedPages)` → `cpu_.Submit(batch)` → 标脏 `hostNewer_` 并递增 `writeSeq_`。 | **先判准入，拒绝再 Flush+Pull**（避免连续通过图元被打断）；任何 `HW_R_* != HW_R_OK`、退化、打包失败均保序回退 `cpu_`。 |
| 5 | `LoadClut(tex0, texclut)` | 1. 调 `cpu_.LoadClut` 维护 CPU 权威 CLUT；2. 查重载备忘录，`(tex0, texclut, vramWriteEpoch_)` 未变则跳过 GPU 上传（`clutReloadsSkipped++`）；3. 若 CLUT 源页在 `gpuColor_ \| gpuZ_` 中，先 `flushPending()` + `pullGpu(clutPages)` 再让 CPU 重读；4. 分配 CLUT 槽（环满先 `flushPending()`）上传 256 项到 GPU。 | CLUT 槽覆盖前强制 `flushPending()`，杜绝排队批次读到新 CLUT。 |
| 6 | `BeginTransfer(command)` | 1. **先 `flushPending()`**；2. 若 `direction==1`（L→H）或 `2`（L→L），先 `pullGpu(srcPages)`（L→L 且部分写时并拉 `dstPages`）；3. 直转 `cpu_.BeginTransfer(command)`；4. 若 `direction==0` 或 `2`，记录目标页区间并递增 `vramWriteEpoch_`。 | 全部传输由 `cpu_` 权威执行。 |
| 7 | `UploadImage(data, sizeBytes)` | 1. 若当前传输目标页与挂起批或 `gpuColor_ \| gpuZ_` 重叠，先 `flushPending()` + `pullGpu(dstPages)`；2. 直转 `cpu_.UploadImage(data, sizeBytes)`；3. 将目标页置入 `hostNewer_`，递增 `vramWriteEpoch_`/`writeSeq_`。 | 全部转 `cpu_`，保序零偏差。 |
| 8 | `Flush()` | 1. 若 `dxReady_ && !deviceLost_` 且有挂起批，执行 `flushPending()`（`pushGpu()` → 绑定 UAV/CB/Shaders → `Draw(4,1)` → 更新 `gpuColor_`/`gpuZ_` → 按预算检查 `GetDeviceRemovedReason`）；2. 调 `cpu_.Flush()`。 | `!dxReady_ \|\| deviceLost_` 直转 `cpu_.Flush()`。 |
| 9 | `TextureFlush()` | 1. **先 `flushPending()`**；2. 递增 `texFlushEpoch_` 使 CLUT/纹理备忘录失效；3. 直转 `cpu_.TextureFlush()`。 | 确保 TEXFLUSH 前后纹理缓存不串味。 |
| 10 | `Sync(reason)` | 1. **先 `flushPending()`**；2. `LocalToHost`/`Presentation`/`DebugReadback`/`Reset` 时执行 `pullGpu(gpuColor_ \| gpuZ_)`；`Finish` 仅做一次 GPU 提交冲刷（P3 单次往返）；3. 直转 `cpu_.Sync(reason)`。 | `deviceLost_` 跳过 GPU 同步直转 `cpu_.Sync(reason)`。 |
| 11 | `ClearFramebuffer(context, rgba)` | 一期保守：**先 `flushPending()`** → `fbmsk != 0` 先 `pullGpu(fbPages)` → 转 `cpu_.ClearFramebuffer(context, rgba)` → 成功则将对应页从 `gpuColor_` 移除并标脏 `hostNewer_`。 | 完整保留 `fbmsk`/scissor/PSM 语义。 |
| 12 | `ConsumeLocalToHostBytes(dst, maxBytes)` | 1. 若有未同步脏页先 `flushPending()` + `pullGpu(gpuColor_ \| gpuZ_)`；2. 直转 `cpu_.ConsumeLocalToHostBytes(dst, maxBytes)`（`refCpu_` 同步消费到临时缓冲丢弃）。 | 全量转 `cpu_`。 |
| 13 | `ReadVram(psm, base, bw, x, y) const` | 1. 计算像素所在 8 KB 页 `p`；2. 若 `p` 在挂起队列或 `gpuColor_ \| gpuZ_` 中，经 `mutable` 通道 `flushPending()` + `pullGpu(page(p))`；3. 返回 `cpu_.ReadVram(...)`。 | `const` 签名不变，内部 `mutable` 按页同步。 |
| 14 | `WriteVram(psm, base, bw, x, y, value)` | 1. 计算页 `p`，若在挂起队列或 `gpuColor_ \| gpuZ_` 中先 `flushPending()` + `pullGpu(page(p))`；2. 转 `cpu_.WriteVram(...)`；3. 标脏 `hostNewer_.set(p)`，清 `gpuColor_`/`gpuZ_` 对应位，递增 `vramWriteEpoch_`。 | 防止直接写 VRAM 被旧 GPU 脏页覆盖。 |
| 15 | `SnapshotVram(out) const` | 1. 经 `mutable` 通道 `flushPending()` + `pullGpu(gpuColor_ \| gpuZ_)`；2. 转 `cpu_.
WebChannel 会话已建立并关闭 (SID=GY9oUW...nh_g)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_7c605c00d57ea972 responseId=rc_c4f1300026a63344
生成遥测: 出 4.0K tok · 解码 135.3 t/s (峰值 188) · 端到端 85.2 t/s · 首字 16.8s · 总 47.5s
