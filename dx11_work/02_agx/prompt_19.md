# 取码阶段 · 批次 8 续 2：补完 `BindAndDrawBatch` 尾部 + `FlushPending` + `OnDeviceLost` + 工厂

上一轮 `BindAndDrawBatch` 在填 `cb.alphaState[2]` 处中断。请从断点继续，交付 `gs_dx11_backend.cpp` 剩余部分（可重复已给的局部，保持自洽）。

## 必须补完

1. **`BindAndDrawBatch` 尾部**：
   - 填完 cbuffer：`alphaState[2]=ta0|(ta1<<8)`、`alphaState[3]=tcc`；`flags[0]` 打包 `FLAG_ABE/IIP/TME/FGE/AEM/FST/LINEAR`；`bbox[0..3]=box.minX/minY/maxX/maxY`；`mask` 数组；三顶点 `vPos/vCol/vTex/vZBits[3]`（`vPos.z=q`、`vPos.w=fog`；`vTex.xy=st, zw=uv`；`vZBits` 由 `GSVertex.z` double 拆 lo32/hi32）。
   - `constRing_->Alloc(1)` 已取 `cSlice`；把 `cb` 拷入 `cSlice.mapped`；顶点按 `VsInputCpu`(56B) 填 `vSlice.mapped`。
   - 管线绑定：`ctx->IASetInputLayout(shaders_->Layout())`、`IASetVertexBuffers(0,1,&vSlice.buffer,stride,offset)`、`VSSetShader(shaders_->Vs())`、`PSSetShader(shaders_->Ps())`、`PSSetConstantBuffers(0,1,&cSlice.buffer)`、`PSSetSamplers(0,1,&point)/PSSetSamplers(1,1,&linear)`、`PSSetShaderResources(0,1,&clutSrv【实现待定】)`、`(1,1,&vram_->Srv())`；`PSSetUnorderedAccessViews(0,1,&vram_->Uav(),null)`；`OMSetBlendState(shaders_->GetBlendState(item.blend),null,0xFFFFFFFF)`；`OMSetDepthStencilState(shaders_->GetDepthState(mapDepthFunc(...), !zmask))`；`IASetPrimitiveTopology(TRIANGLESTRIP)`；`Draw(4,0)`。
   - 完成后 `UnmapSlice(vSlice/cSlice)`；任一步失败 → 清理映射、返回 false（由 `FlushPending` 回退 CPU）。
2. **`FlushPending()`**：遍历 `pending_` 调 `BindAndDrawBatch`；失败则该批 `cpu_->Submit(item.batch)` 保序回退；结束清空 `pending_/batchColorPages_/batchZPages_`；批级合批未验默认 OFF。
3. **`OnDeviceLost(const char *reason)`**：粘性 `deviceLost_=true, dxReady_=false`；设备/着色器/环 Shutdown；写 `lastError_`；后续提交全部 CPU。
4. **工厂实现**：
   - `CreateGSDx11Backend(const GSDx11Config &config)` → `make_unique<GSDx11Backend>(config)`；
   - `CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)`：取 `LoadGSDx11ConfigFromEnv()`；`backend==Dx11` 时构造 DX11 后端并 `SetDisplayRegisters`，否则构造默认 CPU 后端（`GSCpuBackend` 包装，`SetDisplayRegisters`）；返回 `unique_ptr<GSRasterBackend>`。

## 硬性约束

- 完整代码，不要省略号/伪代码；与 backend.h 声明一致；缺口注释 `【实现待定】`。
- 不改 `GSRasterBackend` 签名；不破坏 CPU 路径；DX11 类型不被 CPU 路径引用。
- 若本轮截断，结尾标注「未完成: <符号>」，下一轮 `-r` 续问补齐。
