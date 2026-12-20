# 续问 2：后端头剩余声明 + A1/A2 修复片段

上一轮在 `ConsumeLocalToHostBytes` 声明处截断。请只补剩余部分，不重复已给内容。

## 1. 后端头剩余公有声明（接 `uint32_t ConsumeLocalToHostBytes` 之后）

按真实基类逐字补齐：
- `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;`
- `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;`
- `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;`
- `void SnapshotVram(std::vector<uint8_t> &out) const override;`
- `GSTransferSnapshot GetTransferSnapshot() const override;`
- 工厂声明：
  - `std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config);`
  - `std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs = nullptr);`

## 2. A1 修复片段（gs_dx11_vram.cpp）

结构化缓冲 `gpuBuf_` 创建参数改为与 HLSL `RWStructuredBuffer<uint>` 一致：`StructureByteStride=4u`、`numElements=alignedSize/4u`；给出完整替换片段（含 D3D11_BUFFER_DESC 字段）。

## 3. A2 修复片段（gs_dx11_eval.cpp）

- 拒绝原因枚举新增 `TextureEnabled`（tme==1 一期回退 CPU）；
- 在 `hwEvaluate` 判定中：`if (st.prim.tme) return Reject(RejectReason::TextureEnabled, ...)`，注释说明纹理缓存落地前不带纹理路径、CLUT/纹理 SRV 暂 null；
- 给出 eval 判定片段与枚举块。

## 约束

完整片段不省略号；不改基类签名；不破坏 CPU 路径；缺口标 `【实现待定】`。若截断标注「未完成: <项>」。
