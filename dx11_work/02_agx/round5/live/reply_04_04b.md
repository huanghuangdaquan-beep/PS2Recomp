生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 通过对照清单集成 batcherV2 与纹理状态机
[Agent 状态] 建立 DX11 batcherV2 对照接入表
[Agent 状态] 配置 batcherV2 共存开关与条件准入
[Agent 状态] 同步 tex_state 寻址与 GSMem 位对齐
[Agent 状态] 实现 UAV 软路径与实例盒绘制
[Agent 状态] 进行 batcherV2 开关切换验证
[思考] 分析清单
模型输出:
### 裁决结论（直接合入阻断点）

Round4 抽取的 V2 代码**不可直接按原样合入**，存在 6 处编译/运行期硬冲突，必须在合入前按本清单逐项修正：
1. **顶点/常量布局与现有着色器失配**：V2 `GSDx11BatchVertex`（48B）与 `GSDx11BatchConstants`（80B）被直接绑定到现状 `shaders_->Layout()/Vs()/Ps()`（期望 56B `VsInputCpu` + 416B `GsDrawCbCpu` 且 PS 从 `b0` 的 `g_vPos[0..2]` 手算重心坐标），直接运行会触发 InputLayout 错位与全黑/崩溃。
2. **文件截断与符号缺失**：`gs_dx11_batcher.cpp` 在 `Upload(` 处截断且缺少 `staticUavQuadIb_` 声明与创建；`gs_dx11_tex_sample.hlsl` 在 `SampleGsTexture` 截断；`gs_dx11_tex_state.{h,cpp}` 为增量片段且引用了仓库不存在的 `GSMem::PixelStorageTraits` / `PageTableC32` / `GSDx11PageMask`；`EnqueueBatcherV2Locked` 引用了不存在的 `GSDx11BlendMapping::kind`。
3. **跨 CLUT 合批与 R6-1/Q1/Q2 回归**：V2 `GSDx11BatchKey` 漏掉 `clutSlot`，且用 `clutMemoEpoch_` 代替 `drawClutEpoch`，违背“禁止跨 CLUT 合批”红线；V2 的 `Submit()` 补丁丢失了 R6-1（`fbp << 5u` / `zbp << 5u`）、Q1 设备丢失检测、Q2 CLUT 校验与 `InvalidateVramCache()`。
4. **栈越界 UB**：V2 `FlushBatcherV2Locked` 调用 `ctx->PSSetShaderResources(0u, 4u, &nullSrv)` 传单指针地址却声明 `NumViews = 4u`。
5. **HLSL `tbw < 2` 寻址错误**：`ComputeByteAddrT8` / `ComputePixelAddrT4` 使用 `(bw >> 1u)`、`ComputeByteAddr32/16` 直接用 `bw`，未对齐仓库 `ps2_gs_psm*.h` 的 `pagesPerRow = max(1u, ...)`，`tbw == 1` 时 T8/T4 跨页行全部回绕覆写第 0 页。
6. **CLUT/纹理寄存器槽位冲突**：现状 `gs_uav_ps.hlsl` 用 `t0=CLUT(512×slots)`、`t1=Tex`、`t2=IdxTex(R8_UINT)`；V2 `gs_dx11_tex_sample.hlsl` 用 `t0=vramRead(StructuredBuffer)`、`t1=CLUT(1D 512)`、`b1=TexSampleCB`，二者必须在着色器层隔离。

---

### 合入对照总表

| 文件 / 模块 | 现状（HEAD=dd71039） | Round4 V2 提议 | 处置 | 前置条件 |
| :--- | :--- | :--- | :--- | :--- |
| `src/lib/gs/dx11/gs_dx11_batcher.h` | 无 | `GSDx11BatchAccumulator` / `GSDx11BatchVertexRing` / `GSDx11ParamDedup` / `GSDx11BatchKey` | **直接新增（修正后）** | 补 `staticUavQuadIb_`、`clutSlot`、修正 `tex1Pack` 掩码与 `alphaKind` 打包 |
| `src/lib/gs/dx11/gs_dx11_batcher.cpp` | 无 | 合并 `gs_dx11_batcher.cpp` + `continuation_from_Upload.cpp` | **直接新增（合并清洗）** | 去掉末尾 Markdown 文本与遥测日志；补齐 `staticUavQuadIb_` 创建与销毁 |
| `include/runtime/gs/dx11/gs_dx11_config.h` + `src/lib/gs/dx11/gs_dx11_config.cpp` | `enableBatching` / `sameStateBatching` / `enableTextureSampling` / `enableClutSample` / `enableCsm2Clut` | 追加 `useBatcherV2` / `useBatcherV2SpriteIb` / `useBatcherV2UavInst`；另起 `GSDx11TexConfig` | **共存（仅追加 V2 开关）** | 弃用 `gs_dx11_tex_state` 独立 env 读取，全部统一收口到 `GSDx11Config` |
| `include/runtime/gs/dx11/gs_dx11_backend.h` + `src/lib/gs/dx11/gs_dx11_backend.cpp` | `pending_` + `FlushPending` + `BindAndDrawBatch` + `BindAndDrawGroup` + `DrawStateSig` | 共存 `batcherV2_` + `FlushBatcherV2Locked` | **共存（默认走旧路径）** | 开关=0 零改动旧 `FlushPending`；修复 R6-1/Q1/Q2 回归与 `&nullSrv` UB |
| `src/lib/gs/dx11/gs_dx11_eval.cpp` | 仅放行 `GS_PRIM_TRIANGLE` (3 顶点)；`ZMSK=1 && ZTST==1` | 同仓库门禁口径（预留 Sprite 展开） | **共存（门控扩展）** | 默认不放行 Sprite；仅在 `useBatcherV2 && enableV2Sprite` 时放开 `GS_PRIM_SPRITE` |
| `src/lib/gs/dx11/gs_dx11_tex_state.{h,cpp}` | 已有 `gs_dx11_clut_state.cpp` + `gs_dx11_vram.cpp` + `gs_dx11_pages.h` (`GSDx11PageSet`) | 增量片段：`GSDx11TexReadMirror` / `GSDx11ClutCache` / `GSDx11PageMask` | **弃用整文件，按函数吸收** | 复用现状 `GSDx11PageSet`、`GSDx11ClutState`、`GSDx11Vram`；仅吸收按需页区段 `CopySubresourceRegion` 镜像同步与 `TexSampleCB` 构建 |
| `src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl` | `gs_uav_ps.hlsl` 采样 `t0/t1/t2` | 闭式 swizzle 读 `StructuredBuffer<uint>` | **共存（修复截断后新增）** | 补全 `SampleGsTexture`、修 `max(1u, ...)`、补 `T8H/T4HL/T4HH` 与 `REGION_CLAMP/REPEAT`，仅由 V2 Shader `#include` |
| `shaders/gs_v2_vs.hlsl` & `gs_v2_ps.hlsl`（需新建） | 现状 `gs_uav_vs/ps.hlsl` 绑定 56B VB + 416B CB | Round4 未提供独立 V2 shader | **前置新增（阻塞 V2=1 绘制）** | 与 `GSDx11BatchVertex`(48B) + `GSDx11BatchConstants`(80B) + `gs_dx11_tex_sample.hlsl` 对齐，或退回让 V2 复用现状 56B/416B 布局 |
| `ps2xRuntime/CMakeLists.txt` | `PS2X_ENABLE_DX11` 列 8 个 `.cpp` + 3 个 `.hlsl` | 新增 V2 编译单元与 shader 拷贝 | **增量追加** | `gs_dx11_batcher.cpp` 加入 `target_sources`；新 `.hlsl` 加入 `PS2X_DX11_SHADERS` |

---

### 1. 文件清单与 CMake 接入

#### 1.1 编译单元与 Include 路径
- **直接新增（修复后）**：
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h`（私有头，位于已在 CMake `PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11` 搜索路径内）
  - `ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp`（合并原文件与 `continuation_from_Upload.cpp`，删去截断日志与末尾 Markdown）
  - `ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`（补全截断尾部并修正寻址 bug）
- **不直接新增的文件**：
  - `gs_dx11_tex_state.{h,cpp}`：它与现状 `gs_dx11_clut_state.cpp`、`gs_dx11_vram.cpp`、`gs_dx11_pages.h` 职责高度重叠且依赖不存在的 `GSMem::PixelStorageTraits`。应将其中有价值的两项逻辑——**按 `dirty ∩ needed` 合并连续页区段做 `CopySubresourceRegion`**（放进 `GSDx11Vram`）与 **`BuildDx11TexSampleConstants`**（放进 `gs_dx11_batcher.cpp` 或独立小头）——吸收进现状模块。
- **重复 / 冲突口径裁决（以哪边为准）**：
  - **页位图类型**：以现状 `GSDx11PageSet`（`include/runtime/gs/dx11/gs_dx11_pages.h`）为准，弃用 `GSDx11PageMask`。
  - **状态签名字段**：以现状 `DrawStateSig`（含 R6-4 `dimx` 64-bit、`tex1Pack` 显式掩码、Q2 `clutSlot/clutEpoch`）为基准，`GSDx11BatchKey` 必须补齐 `clutSlot` 与掩码。
  - **配置结构体与 env**：以现状 `GSDx11Config` + `LoadGSDx11ConfigFromEnv()` 为唯一真值源，弃用 `GSDx11TexConfig` 与重复的 `ReadEnvBool`。
  - **CB 与顶点布局**：旧路径（开关=0）保持 `VsInputCpu`(56B) + `GsDrawCbCpu`(416B) + `gs_uav_{vs,ps}.hlsl` 不变；V2 路径（开关=1）必须使用独立的 V2 InputLayout + V2 VS/PS（或先以 `VsInputCpu`+`GsDrawCbCpu` 仅做批合集验证，严禁把 48B VB / 80B CB 喂给现状 `gs_uav_ps.hlsl`）。

#### 1.2 CMake 接入补丁
- **落点**：`ps2xRuntime/CMakeLists.txt`，`if(WIN32 AND PS2X_ENABLE_DX11)` 块内 `target_sources` 与 `PS2X_DX11_SHADERS` 替换：

```cmake
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_backend.cpp
        src/lib/gs/dx11/gs_dx11_batcher.cpp
        src/lib/gs/dx11/gs_dx11_clut_state.cpp
        src/lib/gs/dx11/gs_dx11_config.cpp
        src/lib/gs/dx11/gs_dx11_device.cpp
        src/lib/gs/dx11/gs_dx11_eval.cpp
        src/lib/gs/dx11/gs_dx11_ring.cpp
        src/lib/gs/dx11/gs_dx11_shaders.cpp
        src/lib/gs/dx11/gs_dx11_vram.cpp
    )
    target_include_directories(ps2_runtime
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_ENABLE_DX11=1)
    target_link_libraries(ps2_runtime PRIVATE d3d11 dxgi d3dcompiler dxguid)

    set(PS2X_DX11_SHADERS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl
    )
endif()
```

---

### 2. 共存开关与准入回退链

#### 2.1 配置字段与环境变量定义
- **落点**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`（`struct GSDx11Config` 末尾追加）与 `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`（`ParseAllConfigFromEnv()` 末尾追加）：

```cpp
// ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h（struct GSDx11Config 末尾）
    // Q4 batcherV2 共存开关：默认全部 OFF，保持现状 FlushPending / BindAndDrawGroup 逐字不变
    bool useBatcherV2 = false;          // PS2X_DX11_BATCHER_V2: 0..1（总开关，默认 0）
    bool useBatcherV2SpriteIb = false;  // PS2X_DX11_BATCHER_V2_SPRITE_IB: 0..1（仅纯 Sprite 批静态 IB，默认 0）
    bool useBatcherV2UavInst = false;   // PS2X_DX11_BATCHER_V2_UAV_INST: 0..1（UAV 实例化盒，默认 0）
    bool useBatcherV2Swizzle = true;    // PS2X_DX11_TEX_SWIZZLE: 0..1（V2 闭式 swizzle 开关，默认 1）

// ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp（ParseAllConfigFromEnv() 末尾 return cfg; 之前）
    cfg.useBatcherV2 = ParseBoolEnv("PS2X_DX11_BATCHER_V2", false);
    cfg.useBatcherV2SpriteIb = ParseBoolEnv("PS2X_DX11_BATCHER_V2_SPRITE_IB", false);
    cfg.useBatcherV2UavInst = ParseBoolEnv("PS2X_DX11_BATCHER_V2_UAV_INST", false);
    cfg.useBatcherV2Swizzle = ParseBoolEnv("PS2X_DX11_TEX_SWIZZLE", true);
```

#### 2.2 `PS2X_DX11_BATCHER_V2=0`（默认）零旁路保证
- `TryInitializeDevice()`：仅在 `config_.useBatcherV2 == true` 时初始化 `batchRingV2_` 与 V2 着色器/InputLayout；开关=0 时 `batcherV2Ready_` 恒为 `false`，零额外显存/缓冲分配。
- `IsBatcherV2Active()`：`return config_.useBatcherV2 && batcherV2Ready_;` 恒为 `false`。
- `Submit()` / `FlushPending()`：`pending_` 永远独占主路径，`DrawStateSig`、`BindAndDrawBatch`、`BindAndDrawGroup`、Q1/Q2、R6-1 页估计逻辑完全不被旁路。

#### 2.3 `PS2X_DX11_BATCHER_V2=1` 准入与回退链
1. **初始化降级**：`batchRingV2_.Initialize` 或 V2 shader 创建失败 → `batcherV2Ready_ = false`，自动静默降级回现状 `pending_` + `FlushPending()`，不触发 `OnDeviceLost`。
2. **单图元准入**：仍先经 `hwEvaluate(batch, evalCtx)`（保留 `ZMSK=1 && ZTST==1`、R2-4 纹理/混合门、Q2 CLUT 校验）；未通过则先 `FlushPending()`（排空 V2 队列）+ `PullGpu()` + 检查设备丢失 → 回退 `cpu_->Submit(batch)` + 标脏 `HostNewer().setAll()` + `++vramWriteEpoch_` + `InvalidateVramCache()`。
3. **主环溢出降级**：`batchRingV2_.Upload` 返回 `Overflow` → 自动转 `UploadSpill`（独立 64 KiB 对齐动态 VB），不影响主环。
4. **绘制/映射失败保序回退**：`UploadBatchConstants` / `UploadSpill` / `UploadUavInstances` 失败 → `OnDeviceLost(...)` + 按 `pendingV2Source_` 原始提交顺序重放全部未提交图元给 `cpu_->Submit(...)`，随后进入粘性 CPU 接管。

#### 2.4 修正后的关键函数级补丁

**补丁 A：修复 `gs_dx11_batcher.h` 缺失字段与 `clutSlot`**
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.h`
  1. `GSDx11BatchKey` 末尾追加 `uint32_t clutSlot = 0u;`（阻断跨 CLUT 槽合批）；
  2. `GSDx11BatchVertexRing` `public:` 追加 `ID3D11Buffer *StaticUavQuadIndexBuffer() const noexcept { return staticUavQuadIb_.Get(); }`，`private:` 追加 `Microsoft::WRL::ComPtr<ID3D11Buffer> staticUavQuadIb_;`；
  3. `GSDx11BatchAccumulator::BuildBatchKey` 签名增加 `uint32_t clutSlot` 参数。

```cpp
// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_batcher.cpp
// 替换 GSDx11BatchAccumulator::BuildBatchKey（修复 tex1Pack 脏高位掩码与 clutSlot 缺失）
GSDx11BatchKey GSDx11BatchAccumulator::BuildBatchKey(const GSPrimitiveBatch &batch,
                                                     uint8_t alphaKind,
                                                     uint32_t clutSlot,
                                                     uint64_t clutEpoch,
                                                     uint64_t texCacheEpoch) noexcept
{
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    const uint64_t test = ctx.test;
    const uint64_t alpha = ctx.alpha;
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(ctx.tex1);

    GSDx11BatchKey k{};
    k.fbp = ctx.frame.fbp;
    k.fbw = ctx.frame.fbw; // 保持原值，不篡改 fbw=0（hwEvaluate 已拦截）
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = static_cast<uint8_t>((test >> 16u) & 0x1ull);
    k.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    k.zmask = ctx.zbuf.zmask ? 1u : 0u; // 仓库 ZMSK 极性：1=放行，原样入键

    k.ate = static_cast<uint8_t>(test & 0x1ull);
    k.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    k.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    k.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    k.date = static_cast<uint8_t>((test >> 14u) & 0x1ull);
    k.datm = static_cast<uint8_t>((test >> 15u) & 0x1ull);
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = alphaKind;
    k.csel = static_cast<uint8_t>(alpha & 0x3ull);
    k.bsel = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    k.asel = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    k.dsel = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    k.alphaFix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx; // 完整 64-bit DIMX（对齐 R6-4）

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.ctxt = st.prim.ctxt ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;
    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.cld = ctx.tex0.cld;
        k.cbw = st.texclut.cbw;
        k.cou = st.texclut.cou;
        k.cov = st.texclut.cov;
        k.clamp = ctx.clamp;
        k.tex1Mmin = t1.mmin;
        // R6-4：显式掩码 mxl/l/k，避免上游脏高位污染相邻字段
        k.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                     (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                     (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                     (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                     (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                     (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = clutSlot; // 锁定提交时刻 CLUT 槽号，严禁跨 CLUT 合批
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }
    return k;
}
```

**补丁 B：修复 `GSDx11Backend::Submit` 接入点（保留 Q1/Q2/R6-1，消除 V2 补丁回归）**
- **落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`，`GSDx11Backend::Submit` 内 `pending_.push_back(...)` 处替换（其余 Q1/Q2/R6-1 逻辑**原样保留**）：

```cpp
    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    if (IsBatcherV2Active())
    {
        // V2 路径：携带已校验的 drawClutSlot / drawClutEpoch 入队，确保与旧路径相同的 CLUT 隔离语义
        EnqueueBatcherV2Locked(batch, bm, box, drawClutSlot, drawClutEpoch);
    }
    else
    {
        // 旧路径（PS2X_DX11_BATCHER_V2=0 默认）：逐字不变
        pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});
    }
```

- **落点**：`EnqueueBatcherV2Locked` 中 `alphaKind` 打包（替代不存在的 `bm.kind`）与 `FlushBatcherV2Locked` 中 SRV 解绑修复：

```cpp
// 替代不存在的 bm.kind：按有效混合配置打包为 8-bit 键
const uint8_t alphaKind = static_cast<uint8_t>(
    (bm.supported ? 1u : 0u) |
    ((static_cast<uint32_t>(bm.blendOp) & 0x3u) << 1u) |
    (bm.dualSource ? 0x08u : 0u));

// FlushBatcherV2Locked 中解绑 SRV（修复 &nullSrv 单指针传 NumViews=4 栈越界 UB）
ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
ctx->PSSetShaderResources(0u, 4u, nullSrvs);
```

---

### 3. UAV 软路径拓扑改法

1. **拓扑统一为 `TRIANGLELIST`（展开规则与绕序/重复顶点口径）**：
   - **独立三角形（`GS_PRIM_TRIANGLE`）**：原样 3 顶点 `(v0, v1, v2)`，provoking vertex = `v2`（`iip == 0` 时全三角取 `v2` 颜色）。
   - **三角形带（`GS_PRIM_TRIANGLESTRIP`）**：第 `k` 个三角（`k = 0, 1, ...`，对应输入顶点 `i = k + 2`）：
     - `k` 为偶数：输出 `(v[i-2], v[i-1], v[i])`；
     - `k` 为奇数：输出 `(v[i-1], v[i-2], v[i])`（翻转前两点保持绕序一致，防止背面剔除/面积符号翻转）；
     - 无论奇偶，provoking vertex 恒为当前顶点 `v[i]`。
   - **三角形扇（`GS_PRIM_TRIANGLEFAN`）**：第 `k` 个三角（`i = k + 2`）输出 `(v[0], v[i-1], v[i])`，provoking vertex 恒为 `v[i]`。
   - **精灵（`GS_PRIM_SPRITE`，2 顶点 `v0=TL, v1=BR`）**：
     - 展开 4 角点 `TL(v0.x,v0.y), TR(v1.x,v0.y), BR(v1.x,v1.y), BL(v0.x,v1.y)`；**4 角点的 `z` 与 `rgba` 全部强制取 `v1`（PS2 硬件规范）**，`s/u` 沿 X 插值、`t/v` 沿 Y 插值。
     - 非索引模式：写 6 顶点 `(TL, TR, BR, TL, BR, BL)`，`Draw(6*N)`；
     - 静态 IB 模式（`PS2X_DX11_BATCHER_V2_SPRITE_IB=1`）：写 4 顶点 `(TL, TR, BR, BL)`，配合 24 KiB `IMMUTABLE` IB `{0,1,2, 0,2,3}`，`DrawIndexed(6*N)`（减少 1/3 VB 带宽，契合 DDR3-1333 UMA）。
     - 共对角线 `(TL, BR)` 由 DX11 top-left fill rule 保证零像素重绘、零裂缝。
   - **注意**：`gs_frontend` 若已在前端将 STRIP/FAN 拆为独立 3 顶点 `GS_PRIM_TRIANGLE`，后端仅需对 `GS_PRIM_SPRITE` 做上述展开；若直接放行 SPRITE，需在 `gs_dx11_eval.cpp` 中增加 `ctx.enableBatcherV2Sprite` 门控（默认 `false`），不影响旧路径。
2. **独立三角 VB `Draw(3*N)` vs UAV 实例化盒 `DrawIndexedInstanced(6, N)` 取舍**：
   - **现状 `gs_uav_ps.hlsl` 限制**：当前 PS 在 `b0` 中只有 1 组 `g_vPos[3]`，直接 `DrawIndexedInstanced(6, N)` 会让所有实例都画第 0 个三角；必须把逐图元顶点改存 `StructuredBuffer<PrimData>` 并按 `SV_InstanceID` 读取。
   - **HD 4400（DDR3-1333 UMA）性能取舍**：实例化盒按 bbox 光栅化，斜向三角形会有约 50% 无效 PS 线程（overdraw + 额外 `StructuredBuffer` 读），而 **独立三角 VB 直 `Draw(3*N)`**（由硬件光栅器直接剔除三角外像素并插值 `pos/color/st/q/uv/z`，PS 只做纹理采样 + 混合 + UAV swizzle 写回）PS 调用减半且省去 `PrimData` 缓冲。因此 **优先采用独立三角 VB `Draw(3*N)`**，`useBatcherV2UavInst` 保持默认 `false`。

---

### 4. `tex_state` / HLSL 闭式 Swizzle 与仓库 GSMem 逐 Bit 对齐

#### 4.1 逐项对齐表

| 对齐项 | 仓库 GSMem (`ps2_gs_psm*.h`) | V2 `gs_dx11_tex_sample.hlsl` / `tex_state.cpp` | 一致性 | 处置 |
| :--- | :--- | :--- | :--- | :--- |
| **CT32/CT24 `blockTable32` & `columnTable32`** | `blockTable32[4][8]`、`columnTable32[8][8]` | `SwizzleBlockC32`、`SwizzleCol32` | **逐 bit 一致** | 保留 HLSL 公式 |
| **CT16/CT16S `blockTable16/16S` & `columnTable16`** | `blockTable16/16S[8][4]`、`columnTable16[2][16]` + `((y>>1)&3)*64` | `SwizzleBlockC16/16S`、`SwizzleCol16` | **逐 bit 一致** | 保留 HLSL 公式 |
| **T8 `blockTable8` & `columnTable8`** | `blockTable8[4][8]`、`columnTable8[16][16]` | `SwizzleBlockC32`、`SwizzleCol8` | **逐 bit 一致** | 保留 HLSL 公式 |
| **T4 `blockTable4` & `columnTable4`** | `blockTable4[8][4]`、`columnTable4[16][32]` | `SwizzleBlockC16`、`SwizzleCol4` | **逐 bit 一致** | 保留 HLSL 公式 |
| **非页对齐 `bp & 31` 进位** | `pageOffset = (blockId >> 5) << 13` | `(bp & 31) + SwizzleBlock` 不取模自然进位 | **逐 bit 一致** | 保留 HLSL 公式 |
| **`pagesPerRow` 零值保底（CT32/CT16）** | `(width != 0u) ? width : 1u` | HLSL 直接用 `bw` | **不一致** | **改 HLSL**：`max(1u, bw)` |
| **`pagesPerRow` 零值保底（T8/T4，`tbw=1`）** | `((width >> 1u) != 0u) ? (width >> 1u) : 1u` | HLSL 直接用 `(bw >> 1u)`；C++ `ComputeDx11TexPages` 用 `(tbw*64)/128`（`tbw=1` 得 0） | **严重 Bug** | **同时改 HLSL 与 C++**：`max(1u, bw >> 1u)` |
| **T8H / T4HL / T4HH 高位通道** | `gs_dx11_eval.cpp` + `gs_uav_ps.hlsl` 支持 | V2 `IsDx11SupportedTexPsm` 拒绝，HLSL 无分支 | **不一致** | **改 HLSL**：复用 `ComputeByteAddr32(..., false)` 取高 8/4 bit |
| **CLUT `cpsm == CT24`** | `gs_dx11_eval.cpp` 允许，PS 按 `ta0/aem` 展开 | V2 `ReadClutPixelSwizzled` 缺失 CT24 | **不一致** | **改 C++**：补 CT24 读取（按 C32 读后掩码 `0x00FFFFFFu`） |
| **CLAMP 模式（WMS/WMT）** | 现状 `gs_uav_ps.hlsl` 支持 0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT（无镜像） | V2 仅支持 0/1，无 `minu/maxu/minv/maxv` | **不一致** | **改 HLSL + CB**：`TexSampleCB` 追加 `uint4 g_clampRegion` 或在 C++ 门禁明确拒 `wms>1 \|\| wmt>1` 回退 CPU |
| **线性过滤（`linearFilter`）** | 索引纹理手动 4-tap `lerp`，受 `TEX1.mmin < 2` 门控 | `SampleGsTexture` 被截断 | **缺失** | **改 HLSL**：补全 4-tap `FetchTexelRaw` 双线性插值（`fx = u - 0.5f`，逐 tap `WrapOrClampCoord`） |

#### 4.2 `gs_dx11_tex_sample.hlsl` 修正补丁（修复 `max(1u, ...)`、补 `T8H/T4HL/T4HH` 与截断的 `SampleGsTexture`）
- **落点**：`ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`，替换常量区、`ComputeByteAddr*`、`FetchTexelRaw` 尾部与 `SampleGsTexture`：

```hlsl
// 1. 常量区追加高位索引 PSM（与 ps2_gs_memory.h 一致）
static const uint GS_PSM_T8H  = 27u;
static const uint GS_PSM_T4HL = 36u;
static const uint GS_PSM_T4HH = 44u;

// 2. 替换 4 个地址函数：补齐 pagesPerRow = max(1u, ...)，与 ps2_gs_psm*.h 逐 bit 对齐
uint ComputeByteAddr32(uint bp, uint bw, uint x, uint y, bool isDepth)
{
    uint pagesPerRow = max(1u, bw); // 对齐 GSPSMCT32::addrPSMCT32 的 (width != 0) ? width : 1
    uint page = (bp >> 5u) + (y >> 5u) * pagesPerRow + (x >> 6u);
    uint bx = (x >> 3u) & 7u;
    uint by = (y >> 3u) & 3u;
    uint blk = (bp & 31u) + (isDepth ? SwizzleBlockZ32(bx, by) : SwizzleBlockC32(bx, by));
    uint col = SwizzleCol32(x & 7u, y & 7u);
    uint pixelAddr = (page << 11u) + (blk << 6u) + col;
    return (pixelAddr << 2u) & (kVramSizeBytes - 4u);
}

uint ComputeByteAddr16(uint bp, uint bw, uint x, uint y, bool is16S)
{
    uint pagesPerRow = max(1u, bw); // 对齐 GSPSMCT16::addrPSMCT16Like
    uint page = (bp >> 5u) + (y >> 6u) * pagesPerRow + (x >> 6u);
    uint bx = (x >> 4u) & 3u;
    uint by = (y >> 3u) & 7u;
    uint blk = (bp & 31u) + (is16S ? SwizzleBlockC16S(bx, by) : SwizzleBlockC16(bx, by));
    uint col = SwizzleCol16(x & 15u, y & 7u);
    uint pixelAddr = (page << 12u) + (blk << 7u) + col;
    return (pixelAddr << 1u) & (kVramSizeBytes - 2u);
}

uint ComputeByteAddrT8(uint bp, uint bw, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw >> 1u); // 修复 tbw==1 时 bw>>1==0 导致跨页行回绕的 Bug
    uint page = (bp >> 5u) + (y >> 6u) * pagesPerRow + (x >> 7u);
    uint bx = (x >> 4u) & 7u;
    uint by = (y >> 4u) & 3u;
    uint blk = (bp & 31u) + SwizzleBlockC32(bx, by);
    uint col = SwizzleCol8(x & 15u, y & 15u);
    uint pixelAddr = (page << 13u) + (blk << 8u) + col;
    return pixelAddr & (kVramSizeBytes - 1u);
}

uint ComputePixelAddrT4(uint bp, uint bw, uint x, uint y)
{
    uint pagesPerRow = max(1u, bw >> 1u); // 对齐 GSPSMT4::addrPSMT4
    uint page = (bp >> 5u) + (y >> 7u) * pagesPerRow + (x >> 7u);
    uint bx = (x >> 5u) & 3u;
    uint by = (y >> 4u) & 7u;
    uint blk = (bp & 31u) + SwizzleBlockC16(bx, by);
    uint col = SwizzleCol4(x & 31u, y & 15u);
    return (page << 14u) + (blk << 9u) + col;
}

// 3. 在 FetchTexelRaw 末尾（return float4(1,1,1,1) 之前）追加 T8H/T4HL/T4HH 高位通道分支
    if (g_texPsm == GS_PSM_T8H || g_texPsm == GS_PSM_T4HL || g_texPsm == GS_PSM_T4HH)
    {
        // 高位索引格式共享 CT32 寻址布局，索引位于 32-bit 像素的高 8 位
        uint byteAddr = useSwizzle
            ? ComputeByteAddr32(g_tbp0Blocks, g_tbwBlocks, x, y, false)
            : ((baseBytes + (y * linearStridePixels + x) * 4u) & (kVramSizeBytes - 4u));
        uint packed = g_vramRead[(byteAddr >> 2u) & kVramWordMask];
        uint rawIdx = (g_texPsm == GS_PSM_T8H)  ? ((packed >> 24u) & 0xFFu)
                    : (g_texPsm == GS_PSM_T4HL) ? ((packed >> 24u) & 0xFu)
                                                : ((packed >> 28u) & 0xFu);
        return LookupClutColor(rawIdx, aem);
    }

// 4. 补全截断的 SampleGsTexture（与现状 gs_uav_ps.hlsl 过滤口径对齐：仅 REPEAT/CLAMP + 手动 4-tap 双线性）
float4 SampleGsTexture(float2 uvTexels, float2 stOverQ, float qVal)
{
    bool isFst = ((g_texFlags >> 2u) & 1u) != 0u;
    bool isLinear = ((g_texFlags >> 3u) & 1u) != 0u;

    float2 coord;
    if (isFst)
    {
        coord = uvTexels; // 调用方已按 /16.0 换算为像素坐标
    }
    else
    {
        float safeQ = (abs(qVal) > 1e-6f) ? qVal : 1e-6f;
        coord = (stOverQ / safeQ) * float2(float(g_texWidth), float(g_texHeight));
    }

    if (!isLinear)
    {
        return FetchTexelRaw(int(floor(coord.x)), int(floor(coord.y)));
    }

    // 原始 VRAM StructuredBuffer 无法使用硬件双线性采样器，必须逐 tap 做 wrap/clamp 后手动插值
    float2 f = coord - 0.5f;
    int x0 = int(floor(f.x));
    int y0 = int(floor(f.y));
    float2 a = frac(f);
    float4 c00 = FetchTexelRaw(x0, y0);
    float4 c10 = FetchTexelRaw(x0 + 1, y0);
    float4 c01 = FetchTexelRaw(x0, y0 + 1);
    float4 c11 = FetchTexelRaw(x0 + 1, y0 + 1);
    return lerp(lerp(c00, c10, a.x), lerp(c01, c11, a.x), a.y);
}
```

---

### 5. UAV 冲突拆批与跨批资源生命周期

1. **Tile 位图 vs 现状全对 bbox 取舍**：
   - **现状 / V2 方案（Union AABB $O(1)$ 快筛 + `primBoxes_` 全对精确检测）**：`batchMaxPrims <= 256` 时 `primBoxes_` 仅占 `256 × 16B = 4 KiB`（全驻 Haswell 32 KiB L1D），最坏情况扫描耗时远小于 1 µs，且**零假阳性**（相邻 1 px 的 UI 字形/图标不会误拆）。
   - **Tile 位图方案**（如 `32×32` tile → `64×64 = 512B` 位图）：虽检测恒定 $O(\text{tiles})$，但会对落入同一 tile 却不相交的小图元产生**假阳性拆批**；在 i3-4170 2C4T + HD 4400 上，多一次 D3D11 Draw 的驱动开销远大于 L1D 扫 bbox。
   - **结论**：保留 V2 的 **Union AABB + 全对精确 bbox**；仅当未来 `batchMaxPrims > 512` 时，才把 `64×64` tile 位图作为**二级快筛**（位图无交直接放行，有交再精确复核 bbox）。
2. **触发拆批的完整条件**：
   - `GSDx11BatchKey` 任一字段变化（FB/Z/Scissor/XYOffset/Test/Alpha/Fog/Dimx/Tex0/Tex1/Clamp/TexA/**`clutSlot`**/`clutEpoch`/`texCacheEpoch`）；
   - `primCount_ >= maxPrims_` 或 `vertices_.size() + expandedVerts > maxVertices_`；
   - `indexedSpriteMode_` 切换（纯 Sprite 静态 IB 批与通用三角批不可混批）；
   - `UavSoft` 路径下 `HasUavBoxConflict(newBox) == true`；
   - 外部强同步边界：`LoadClut`（未命中备忘录）、`BeginTransfer`、`UploadImage`、`Flush`、`TextureFlush`、`Sync`、`Present`、`ClearFramebuffer`、`WriteVram`、以及任意图元被 `hwEvaluate` 拒回 CPU 之前。
3. **跨批资源生命周期**：
   - `ringVb_`：批内 `MAP_WRITE_NO_OVERWRITE` 顺序推进，回绕时 `MAP_WRITE_DISCARD` 触发驱动重命名，绝不覆盖在途顶点；单批超容量走独立 `drawSpillVb_`（`WRITE_DISCARD`）。
   - `staticSpriteIb_` / `staticUavQuadIb_`：`D3D11_USAGE_IMMUTABLE`，设备存活期零 Map/零拷贝。
   - `vramReadBuf_`（SRV 镜像）：按 `sampleMirrorDirty_ ∩ neededPages` 合并连续 8 KiB 页区间做 `CopySubresourceRegion`，**不把 `TextureFlush()` 当 no-op**；每次 Draw 结束后必须先 `UnbindUav()` 再清 `t0..t3`，防止 D3D11 SRV/UAV hazard 静默解绑。
   - `clutTex_`：单槽更新前必须先 `FlushPending()`，多槽模式通过 `clutSlot` + `clutEpoch` 锁死在 `GSDx11BatchKey` 内，杜绝跨 CLUT 合批。

---

### 6. 验证方式与未验证风险

#### 验证方式
1. **旧路径不变性自检（`PS2X_DX11_BATCHER_V2=0`）**：
   - 开启 `PS2X_GS_BACKEND=dx11 PS2X_GS_COMPARE=1 PS2X_GS_COMPARE_TOLERANCE=0`，验证与 `HEAD=dd71039` 相比：`acceptedCount / fallbackCount / rejectCounts` 与帧哈希逐像素一致，且 `batchRingV2_` 未分配。
   - 组合验证 `PS2X_DX11_SAME_STATE_BATCH=0/1`、`PS2X_DX11_CLUT_SAMPLE=0/1` 无回归。
2. **V2 路径单元测试与用例覆盖（`PS2X_DX11_BATCHER_V2=1`）**：
   - **拓扑与绕序**：连续三角形、非重叠 Sprite（`SPRITE_IB=0` vs `1` 逐像素一致）、退化/屏外裁剪图元。
   - **UAV 冲突拆批**：构造 A-B-C 三图元（A 与 B 不相交、A 与 C 相交），确认 `uavOverlapSplits == 1` 且 C 正确覆盖 A。
   - **跨 CLUT 隔离**：同一 VRAM epoch 下连续 `LoadClut` 切槽并画 T8/T4，确认 `stateChangeFlushes` 递增、零跨 CLUT 合批。
   - **Swizzle 逐 bit 自检**：用确定性 LCG 填充 4 MiB VRAM，遍历 `CT32/CT24/CT16/CT16S/T8/T4/T8H/T4HL/T4HH` × `tbw ∈ {0,1,2,4}` × `tbp0 ∈ {0,1,31,32,16383}`，逐像素比对 Host `GSMem` 与 HLSL `FetchTexelRaw`，要求 RGBA 误差 = 0。
   - **主环溢出与 DeviceLost**：将 `ringCap` 设小触发 `UploadSpill`，以及注入 `PS2X_GS_FAIL_TEST=shaders`，确认保序回退 CPU 无丢图元。

#### 已知未验证风险（V2 仍默认关闭）
- **V2 独立着色器尚未落地**：需先补齐匹配 `GSDx11BatchVertex`(48B) + `GSDx11BatchConstants`(80B) 的 `gs_v2_{vs,ps}.hlsl`，才能在运行期打开 `PS2X_DX11_BATCHER_V2=1`。
- **沿用 `gs_uav_ps.hlsl` 头注释未验项**：`INV_SRC_ALPHA` 与翻倍 alpha 非线性偏差；`ZTST` 反深度归一化未完成前严禁放行 `GEQUAL/GREATER`（且 UAV 路径 `g_zInfo.w` 写 Z 逻辑未验，不可开放）；`TEX1.mmin >= 2` 过滤与 `HIGHLIGHT (tfx >= 2)` 归一化仍由 `hwEvaluate` 拦截回退 CPU。
- **HD 4400（驱动 20.19.15.4531）实测风险**：`MAP_WRITE_NO_OVERWRITE` 在部分老 Intel 核显驱动上的隐式同步开销、以及 `StructuredBuffer<uint>` 4-tap swizzle 采样在 DDR3-1333 UMA 下的吞吐上限，需在开关=1 真机跑完后按实测帧时决定是否默认开启。
WebChannel 会话已建立并关闭 (SID=ZRqiYs...hdhg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_a86f339ff524c956 requestId=r_3fdba3df2ea34668 responseId=rc_3046b1ce3126bda9
生成遥测: 出 9.8K tok · 解码 53.3 t/s (峰值 240) · 端到端 35.7 t/s · 首字 84.5s · 总 275.9s
