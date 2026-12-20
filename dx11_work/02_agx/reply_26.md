生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补齐后端接口声明并修复 VRAM 缓冲与评估逻辑
[Agent 状态] 补充 GSDx11 后端缺失的公有声明
模型输出:
### 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`（剩余公有声明 + 工厂）

```cpp
// 接在 ClearFramebuffer 声明之后：
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;
    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;
};

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);
std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);
```

### 2. A1：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp`（4B 步长对齐 `RWStructuredBuffer<uint>`）

```cpp
// 替换 Init() 中 gpuBuf_ 与 gpuUav_ 创建段：
const uint32_t numElements = alignedSize / 4u;

D3D11_BUFFER_DESC bd{};
bd.ByteWidth = alignedSize;
bd.Usage = D3D11_USAGE_DEFAULT;
bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
bd.CPUAccessFlags = 0u;
bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
bd.StructureByteStride = 4u; // 对齐 HLSL RWStructuredBuffer<uint> g_vram

if (FAILED(dev->CreateBuffer(&bd, nullptr, gpuBuf_.ReleaseAndGetAddressOf()))) {
    return false;
}

D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
ud.Format = DXGI_FORMAT_UNKNOWN;
ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
ud.Buffer.FirstElement = 0u;
ud.Buffer.NumElements = numElements;
ud.Buffer.Flags = 0u;

if (FAILED(dev->CreateUnorderedAccessView(gpuBuf_.Get(), &ud, gpuUav_.ReleaseAndGetAddressOf()))) {
    gpuBuf_.Reset();
    return false;
}
```

### 3. A2：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h` & `gs_dx11_eval.cpp`（暂拒 `tme`）

```cpp
// ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
enum class GSDx11RejectReason : uint8_t {
    None = 0,
    DeviceNotReady,
    UnsupportedPrim,
    UnsupportedPsm,
    UnsupportedBlend,
    UnsupportedAlphaTest,
    UnsupportedZTest,
    TextureEnabled, // t0/t1 纹理与 CLUT 缓存【实现待定】，一期暂拒回退 CPU
    ScissorEmpty,
    HwRtDisabled
};
```

```cpp
// ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp（置于 hwEvaluate 靠前短路处）
if (st.prim.tme) {
    // 纹理缓存未落地【实现待定】，BindAndDrawBatch 当前 t0/t1 SRV 为 nullptr；
    // 暂拒带纹理图元并完整回退 GSCpuBackend，避免采样黑块。
    GSDx11EvalResult r{};
    r.hwEligible = false;
    r.rejectReason = GSDx11RejectReason::TextureEnabled;
    return r;
}
```
WebChannel 会话已建立并关闭 (SID=ML3mHO...XB3Q)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_30a72e870a7b4206 responseId=rc_f9db10f56011582b
生成遥测: 出 816 tok · 解码 163.5 t/s (峰值 193) · 端到端 20.7 t/s · 首字 24.7s · 总 35.3s
