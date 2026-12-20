# 续问：自审轮截断修复 + 以真实基类签名校正后端声明

上一轮修复片段在 A1 处截断。另：经人工核对仓库真实 `include/runtime/gs/gs_backend.h`，基类签名如下（**逐字为准，纠正早期回执里的形参/返回值口径**）。请先按此校正 `GSDx11Backend` 声明，再续完修复片段。

## 真实基类（gs_backend.h，16 纯虚 + 虚析构）

```cpp
class GSRasterBackend {
public:
    virtual ~GSRasterBackend() = default;
    virtual void Initialize(uint8_t *vram, uint32_t vramSize) = 0;
    virtual void Reset() = 0;
    virtual void Submit(const GSPrimitiveBatch &batch) = 0;
    virtual void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) = 0;
    virtual void BeginTransfer(const GSTransferCommand &command) = 0;
    virtual void UploadImage(const uint8_t *data, uint32_t sizeBytes) = 0;
    virtual void Flush() = 0;
    virtual void TextureFlush() = 0;
    virtual void Sync(GSSyncReason reason) = 0;
    virtual PresentationFrame Present(const GSPresentationRequest &request) = 0;
    virtual bool ClearFramebuffer(const GSContext &context, uint32_t rgba) = 0;
    virtual uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) = 0;
    virtual uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const = 0;
    virtual void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) = 0;
    virtual void SnapshotVram(std::vector<uint8_t> &out) const = 0;
    virtual GSTransferSnapshot GetTransferSnapshot() const = 0;
};
```

`PresentationFrame{std::vector<uint8_t> pixels; uint32_t width=0,height=0,displayFbp=0,sourceFbp=0; bool usedPreferred=false; explicit operator bool() const;}`。

## 交付 1：校正后的 `GSDx11Backend` 公有声明块

- 16 个方法签名与上面逐字一致（返回值/const/引用/形参个数），全部 `override`；析构 `~GSDx11Backend() override = default;`。
- 附带：`void SetDisplayRegisters(const GSRegisters *displayRegs);`；工厂声明 `std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config&);`、`std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters* = nullptr);`。
- 指出你前几轮后端头里与真实签名不符的具体位置（形参名/返回值/参数个数）。

## 交付 2：续完修复片段（A1、A2）

- **A1（vram.cpp）**：`gpuBuf_` 结构化缓冲 `StructureByteStride=4u`，`numElements=alignedSize/4u`，与 HLSL `RWStructuredBuffer<uint>` 一致；给出替换片段。
- **A2（eval.cpp / backend）**：纹理缓存落地前，`hwEvaluate` 对 `st.prim.tme==true` 暂拒绝、回退 CPU（新增拒绝理由枚举值 `TextureEnabled`）；给出 eval 判定片段与拒绝原因注释。

## 约束

- 完整片段不省略号；不改基类签名；不破坏 CPU 路径；缺口标 `【实现待定】`。
- 若截断标注「未完成: <交付项>」。
