生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 根据补篇结论核对并调整 DX11 渲染后端实现
[Agent 状态] 核对上游环境变量并补全配置加载器别名
[思考] 整理内容以符合字数要求
模型输出:
以下按 **A–I** 逐条核对前 9 轮已产出代码，严格区分「已一致 / 需补丁 / 一期不做」，并给出最小可落地补丁。

---

### A. 上游环境变量全集与别名同步

- **核对结论**：`PS2X_GS_COMPARE` / `PS2X_GS_FAIL_TEST` / `PS2X_GS_DX11_HW_RT` / `BATCH` / `RING_REUSE` / `GPU_TIMING` **已一致**；缺上游别名与 `BATCH_MAX` / `SKIP_EMPTY` / `DYNAMIC_RING` / 3 态 `PERF_PROBE` / 诊断开关位 → **需补丁**；`PS2X_DX11_INST_SLOT` 与 `PS2X_DX11_PRESENT_INTERVAL` **一期不做**（Present 仍走 raylib）。

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h（在 GSDx11Config 结构体末尾追加）
    uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX: clamp [1, 256]（BATCH=0 时不生效）
    uint32_t skipEmptyMask = 0u;       // PS2X_DX11_SKIP_EMPTY: 0..15 (b0:sprOut b1:sprEmp b2:triDeg b3:triBox; 一期默认0只计数)
    bool enableDynamicRing = false;    // PS2X_DX11_DYNAMIC_RING: primsBuf DYNAMIC+DISCARD 替代 UpdateSubresource
    uint8_t perfProbeMode = 0u;        // PS2X_DX11_PERF_PROBE(0|1|2) / PS2X_DX11_NULL_PS=1(=1); 1/2态【实现待定】
    // 一期诊断开关（默认 OFF，关闭时零 QPC；具体采样字段【实现待定】）
    bool enableFrameDiag = false;      // PS2X_DX11_FRAME_DIAG（增 prims/draws/coveredPx/area/kicks/64哈希/>500ms尖刺）
    bool enablePrimDiag = false;       // PS2X_DX11_PRIM_DIAG（每60帧 Top-3(type,fb,zb,tex)与邻帧顶点哈希）
    bool enableCoveredPx = false;      // PS2X_DX11_COVERED_PX（CPU 几何覆盖估计计入 coveredPx_）
    bool enableHwRtSurvey = false;     // PS2X_DX11_HW_RT_SURVEY（纯计数调研：ZTST/zmask/ABE/ALPHA/ATST/AFAIL/PSM/页重叠）
    uint32_t surveyEvery = 60u;        // PS2X_DX11_SURVEY_EVERY: [1, 3600]
    bool enableUpdDiag = false;        // PS2X_DX11_UPD_DIAG（上传路径 QPC 分解）
    uint32_t updEvery = 60u;           // PS2X_DX11_UPD_EVERY: [1, 3600]
    // PS2X_DX11_INST_SLOT：一期不做；PS2X_DX11_PRESENT_INTERVAL：二期交换链【实现待定】
```

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp（在 ParseAllConfigFromEnv() 末尾追加别名与新项）
    if (ParseBoolEnv("PS2X_GS_DX11", false)) cfg.backend = GSDx11BackendChoice::Dx11;
    if (!ReadEnvRaw("PS2X_DX11_BATCH").empty()) cfg.enableBatching = ParseBoolEnv("PS2X_DX11_BATCH", cfg.enableBatching);
    cfg.batchMaxPrims = ParseUintClampedEnv("PS2X_DX11_BATCH_MAX", 256u, 1u, 256u);
    if (!ReadEnvRaw("PS2X_DX11_STAT_EVERY").empty())
    {
        const uint32_t statN = ParseUintClampedEnv("PS2X_DX11_STAT_EVERY", 10u, 0u, 3600u);
        cfg.diagIntervalFrames = (statN == 0u) ? 1u : statN;
    }
    cfg.skipEmptyMask = ParseUintClampedEnv("PS2X_DX11_SKIP_EMPTY", 0u, 0u, 15u);
    cfg.enableDynamicRing = ParseBoolEnv("PS2X_DX11_DYNAMIC_RING", false);

    uint32_t probe = ParseUintClampedEnv("PS2X_DX11_PERF_PROBE", cfg.enablePerfProbe ? 1u : 0u, 0u, 2u);
    if (probe == 0u && ParseBoolEnv("PS2X_DX11_NULL_PS", false)) probe = 1u;
    cfg.perfProbeMode = static_cast<uint8_t>(probe);
    cfg.enablePerfProbe = (cfg.perfProbeMode > 0u);

    cfg.enableFrameDiag = ParseBoolEnv("PS2X_DX11_FRAME_DIAG", false);
    cfg.enablePrimDiag = ParseBoolEnv("PS2X_DX11_PRIM_DIAG", false);
    cfg.enableCoveredPx = ParseBoolEnv("PS2X_DX11_COVERED_PX", false);
    cfg.enableHwRtSurvey = ParseBoolEnv("PS2X_DX11_HW_RT_SURVEY", false);
    cfg.surveyEvery = ParseUintClampedEnv("PS2X_DX11_SURVEY_EVERY", 60u, 1u, 3600u);
    cfg.enableUpdDiag = ParseBoolEnv("PS2X_DX11_UPD_DIAG", false);
    cfg.updEvery = ParseUintClampedEnv("PS2X_DX11_UPD_EVERY", 60u, 1u, 3600u);
```

*(注：`PS2X_GS_COMPARE=1` 时在 `GSDx11Backend` 挂第二 `refCpu_` 逐 Present 对比 VRAM/帧的接线点标记 `【实现待定】`。)*

---

### B. 合批（Instanced Batch）口径

- **核对结论**：**已一致**（一期逐图元 `Draw(4,1)`，`enableBatching=false` 默认 OFF）。
- **标注补丁**（追加至 `gs_dx11_backend.h` `PendingBatch` 注释）：
  - 未来合批路径【一期不做】：图元块改多槽 `StructuredBuffer`（`kMaxBatchPrims=256`），每槽含完整状态与 CLUT 槽号（状态切换不拆批），屏幕 bbox 两两闭区间不相交的连续图元合入一次 `DrawInstanced(4, N)` 并由 VS `SV_InstanceID` 选槽；bbox 相交 / 槽满 / 影响 VRAM 调用先 `FlushPending()`。

---

### C. GPU 路径图元类型（Sprite）

- **核对结论**：**已一致（一期 Sprite 回退 CPU）**。`gs_dx11_eval.cpp` 仅放行 `TRIANGLE/TRISTRIP/TRIFAN`，`GS_PRIM_SPRITE` 返回 `PrimType` 回退 `cpu_`。
- **补注释**（`gs_dx11_eval.cpp` 第 2 步）：一期 M1 漏斗将 `GS_PRIM_SPRITE` 回退 CPU；未来上 GPU 需补 2 顶点展开 4 角、矩形 UV/ST 插值与 `FST=1` 像素中心口径实测验证。

---

### D. Present / 设备生命周期状态机

- **核对结论**：**需补丁**。当前 `deviceLost_` 为一次性锁存，瞬态故障会整进程锁死 DX11。

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_device.h（新增状态枚举与字段）
enum class GSDx11LifecycleState : uint8_t
{
    Never = 0,
    Ok = 1,
    TransientFail = 2, // DEVICE_REMOVED/HUNG/RESET 等，允许有界退避重试
    PermanentFail = 3, // shader/驱动拒绝/坏描述符/重试耗尽，不再重试
};
// 在 GSDx11Device 私有成员补充：
//   GSDx11LifecycleState state_ = GSDx11LifecycleState::Never;
//   uint32_t transientRetries_ = 0u;
//   static constexpr uint32_t kMaxTransientRetries = 3u;
//   uint64_t nextRetryMs_ = 0ull; // 一期不建 DXGI 交换链，失败窗口内 Present 持续回退 raylib CPU 帧
```

---

### E. VRAM 模型与读取口径

- **核对结论**：**已一致**。`ReadVram/WriteVram/SnapshotVram` 均经 `GSDx11Vram`（先 `PullGpu`）直达 host 4 MiB store，满足调试面板与 GS recorder 需求；`ConsumeLocalToHostBytes` 委派 `cpu_->ConsumeLocalToHostBytes`（因本项目 `GSCpuBackend` 原生支持 Local→Host，保留行为不破坏 CPU 路径，区别于上游硬返回 0）。

---

### F. CLUT 自渲染目标取回退路径

- **核对结论**：**一期不做 / 标注 `【实现待定】`**。当前 `LoadClut` 仅比对 `cbp/cpsm/csm/csa/cld`，未比对 `tbp0/tbw/psm`。一期由 `LoadClut` 前置 `FlushPending()+PullGpu()` 交 `cpu_->LoadClut` 兜底；未来 RT-CLUT 快路径触发条件与字段留档：`TEX0.CBP` 落入活动 RT 且期间无上传覆盖 → GPU 取 CSM1/CSM2 源像素重解释至 `256×1` 目标返回 1 KB 原始字，按 `rtVersion` 缓存。

---

### G. 自适应分辨率梯子口径冲突

- **核对结论**：**需补丁注释**（`gs_dx11_perf_ladder.h` 顶部集中并列两份口径，`PERF_LADDER=0` 默认关）：
  - 口径 A（当前文件）：6 档 `{0.35, 0.45, 0.55, 0.70, 0.85, 1.00}`，降 `<target-2` / 升 `>target+1`，2s/6s 冷却，稳 3s 锁 10s。
  - 口径 B（上游补篇）：13 档 `{0.35, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.
WebChannel 会话已建立并关闭 (SID=wfKc8J...GG2A)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_fb9772423daa866e responseId=rc_7ad6b01671118d6a
生成遥测: 出 2.1K tok · 解码 133.2 t/s (峰值 166) · 端到端 44.1 t/s · 首字 31.2s · 总 47.8s
