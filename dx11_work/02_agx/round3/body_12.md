# 本轮交付：DX11 修复 #3 —— 纹理/采样路径：UAV 与只读 SRV 分离，打开 tme 纹理采样

对照当前 `gs_dx11_vram.cpp` 与 `gs_dx11_eval.cpp`，给出可落地补丁（完整替换或逐文件 diff）。

## 现状（逐字引用，作为修改基线）

`vram.cpp` 初始化时同一 `gpuBuf_` 同时带 SRV 与 UAV 绑定标志并创建两个视图：

```cpp
bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
...
hr = dev->CreateShaderResourceView(gpuBuf_.Get(), &srvd, srv_.ReleaseAndGetAddressOf());
...
hr = dev->CreateUnorderedAccessView(gpuBuf_.Get(), &uavd, uav_.ReleaseAndGetAddressOf());
```

`eval.cpp` 对带纹理图元一律早拒（192-193）：

```cpp
if (st.prim.tme)
    return Reject(GSDx11RejectReason::TextureEnabled);
```

`BindAndDrawBatch` t0/t1 SRV 置空（backend.cpp 511-513）：

```cpp
ID3D11ShaderResourceView *nullSrv = nullptr;
ctx->PSSetShaderResources(0u, 1u, &nullSrv);
ctx->PSSetShaderResources(1u, 1u, &nullSrv);
```

## 修复要求

1. **分离可写 UAV 缓冲与只读采样副本**：D3D11 禁止同一资源同时绑 SRV 与 UAV（第 E.4）；为 VRAM 采样建只读副本——每批 `CopyResource`（或按脏区间 `CopySubresourceRegion`）到只读 StructuredBuffer / Texture2D，t0/t1 绑该只读 SRV；UAV 写入阶段不绑 VRAM SRV。
2. **打开纹理路径**：解除 tme 一律回退；支持 CT32/CT24/CT16/CT16S/T8/T4 与 CLUT；CLUT 槽/失效序号并入 texCacheKey（对照 R2-16），CLUT 变化不重解码索引纹理但要使错误合批失效；纹理区间 `[texBase,texEnd)` 与 FBP/ZBP 或 `hwOwned_/batchColor_/batchZ_` 相交仍回退。
3. **跨路径解绑泄漏修复**：切回 legacy UAV 批次前检查 `hwBound_.valid`；全清 t0..t3 与 u0..u3 并复位 `hwBound_.valid=false`（对照 R2-71）；`bindGpuState()` 入口显式 `if (hwBound_.valid) unbindGpuState();`。
4. **HW 渲染目标读回边界**：需要主机读回的点（ReadVram/Snapshot/Present 前）插 GPU fence，做 RTV→staging→host resolve；禁止只靠 `hostNewer_` 页集推断 RTV 脏页（第 E.4 / R2-25）。
5. 给文件级补丁；不能落地的纹理子路径（如某 PSM/reinterpret）标「待实测 / 未验证」并说明回退条件。

## 约束复述

- 不破坏 DX11 ON/OFF 双配置构建；不改纯虚接口；新路径默认 OFF；诊断开关默认关；不破坏 CPU 路径。
- 代码块内不要省略，不要写 `...`/`TODO`；每文件 `=== FILE: <相对路径> ===`；不编造实测结果或 FPS。
