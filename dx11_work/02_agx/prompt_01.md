# 角色与任务

你是一名资深 PS2 模拟器 / 图形后端工程师。请为一个 PS2 静态重编译项目（上游 PS2Recomp 干净克隆，HEAD a25c97a）设计一套 **Windows DX11 GS 光栅后端**方案。目标硬件是 Intel HD 4400（Haswell Gen7.5，仅原生 DX11.1，无 Vulkan ICD），同时照顾老电脑优化与全游戏通用适配。你需要给出可直接编译落地的 C++20 / MSVC 代码设计；本轮先出架构与接口设计，后续轮次我会按文件追要完整源码。

# 0. 项目真实现状（已逐字核实，禁止臆造类型/字段/函数）

## 0.1 前端 / 窗口 / 呈现

- 窗口与呈现由 **raylib 5.5** FetchContent 接管（GL 后端）。项目内**没有 SDL、没有 Vulkan、没有 D3D 交换链代码**，禁止照搬上游 SDL/Vulkan 交换链接线。
- 构建文件：`ps2xRuntime/CMakeLists.txt`；raylib 链接在 `ps2_host_backend`（`target_link_libraries(ps2_host_backend INTERFACE raylib)`，约 line 238）；GS 源文件列表约 line 378–399。
- 真实呈现链路：
  - `ps2_runtime.cpp:816–823`：`InitWindow(...)` → `InitAudioDevice()` → `SetTargetFPS(60)`。
  - `ps2_runtime.cpp:462–553`：`copyLatchedHostPresentationFrame(...)` 取帧 → `s_uploadBuffer` 逐行 `memcpy` → `UpdateTexture(tex, s_uploadBuffer.data())`；`:2561` `DrawTexturePro(frameTex, srcRect, dstRect, ...)`。
  - `gs_frontend.cpp:527–576` `latchHostPresentationFrame()`：先 `m_backend->Flush()`、`m_backend->Sync(GSSyncReason::Presentation)`，再 `frame = m_backend->Present(request)`；`PresentationFrame` 字段为 `pixels / width / height / displayFbp / sourceFbp / usedPreferred`。
  - 后端抽象：`include/runtime/gs/gs_backend.h`，`GSRasterBackend`，17 个纯虚方法（逐字见 0.2）。
- 已知约束：raylib 与 WinAPI 的 `CloseWindow` 符号冲突已用 `/FORCE:MULTIPLE` 处理（CMakeLists 577–580）；引入 Win32 / D3D11 头时不要再次制造符号冲突。

## 0.2 后端抽象接口（逐字，禁止改 17 个纯虚方法签名）

文件：`ps2xRuntime/include/runtime/gs/gs_backend.h`

```cpp
#pragma once

#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <vector>

class GSRasterBackend
{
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

## 0.3 相关数据结构（逐字，字段名 / 枚举值以此为准，不要臆造新字段）

文件：`ps2xRuntime/include/runtime/gs/gs_types.h`

```cpp
enum GSPrimType : uint8_t
{
    GS_PRIM_POINT = 0,
    GS_PRIM_LINE = 1,
    GS_PRIM_LINESTRIP = 2,
    GS_PRIM_TRIANGLE = 3,
    GS_PRIM_TRISTRIP = 4,
    GS_PRIM_TRIFAN = 5,
    GS_PRIM_SPRITE = 6,
};

enum GSPsm : uint8_t
{
    GS_PSM_CT32 = 0,
    GS_PSM_CT24 = 1,
    GS_PSM_CT16 = 2,
    GS_PSM_CT16S = 10,
    GS_PSM_T8 = 19,
    GS_PSM_T4 = 20,
    GS_PSM_T8H = 27,
    GS_PSM_T4HL = 36,
    GS_PSM_T4HH = 44,
    GS_PSM_Z32 = 48,
    GS_PSM_Z24 = 49,
    GS_PSM_Z16 = 50,
    GS_PSM_Z16S = 58,
};

struct GSVertex
{
    float x = 0.0f;
    float y = 0.0f;
    double z = 0.0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;
    float q = 1.0f;
    float s = 0.0f;
    float t = 0.0f;
    uint16_t u = 0;
    uint16_t v = 0;
    uint8_t fog = 0;
};

struct GSFrameReg
{
    uint32_t fbp = 0;
    uint32_t fbw = 0;
    uint8_t psm = 0;
    uint32_t fbmsk = 0;
};

struct GSZbufReg
{
    uint32_t zbp = 0;
    uint8_t psm = 0;
    bool zmask = false;
};

struct GSScissorReg
{
    uint16_t x0 = 0;
    uint16_t y0 = 0;
    uint16_t x1 = 0;
    uint16_t y1 = 0;
};

struct GSTex0Reg
{
    uint32_t tbp0 = 0;
    uint8_t tbw = 0;
    uint8_t psm = 0;
    uint8_t tw = 0;
    uint8_t th = 0;
    uint8_t tcc = 0;
    uint8_t tfx = 0;
    uint32_t cbp = 0;
    uint8_t cpsm = 0;
    uint8_t csm = 0;
    uint8_t csa = 0;
    uint8_t cld = 0;
};

struct GSXYOffsetReg
{
    uint16_t ofx = 0;
    uint16_t ofy = 0;
};

struct GSTexaReg
{
    uint8_t ta0 = 0;
    bool aem = false;
    uint8_t ta1 = 0;
};

struct GSTexClutReg
{
    uint8_t cbw = 0;
    uint8_t cou = 0;
    uint16_t cov = 0;
};

struct GSContext
{
    GSFrameReg frame;
    GSScissorReg scissor;
    GSTex0Reg tex0;
    GSXYOffsetReg xyoffset;
    GSZbufReg zbuf;
    uint64_t tex1 = 0;
    uint64_t miptbp1 = 0;
    uint64_t miptbp2 = 0;
    uint64_t clamp = 0;
    uint64_t alpha = 0;
    uint64_t test = 0;
    uint64_t fba = 0;
};

struct GSPrimReg
{
    GSPrimType type = GS_PRIM_POINT;
    bool iip = false;
    bool tme = false;
    bool fge = false;
    bool abe = false;
    bool aa1 = false;
    bool fst = false;
    bool ctxt = false;
    bool fix = false;
};

struct GSBitBltBuf
{
    uint32_t sbp = 0;
    uint8_t sbw = 0;
    uint8_t spsm = 0;
    uint32_t dbp = 0;
    uint8_t dbw = 0;
    uint8_t dpsm = 0;
};

struct GSTrxPos
{
    uint16_t ssax = 0;
    uint16_t ssay = 0;
    uint16_t dsax = 0;
    uint16_t dsay = 0;
    uint8_t dir = 0;
};

struct GSTrxReg
{
    uint16_t rrw = 0;
    uint16_t rrh = 0;
};

struct GSDrawState
{
    GSContext context{};
    GSPrimReg prim{};
    GSTexaReg texa{};
    GSTexClutReg texclut{};
    bool pabe = false;
    uint64_t scanmsk = 0;
    uint64_t dimx = 0;
    uint64_t dthe = 0;
    uint64_t colclamp = 0;
    uint8_t fogR = 0;
    uint8_t fogG = 0;
    uint8_t fogB = 0;
    uint16_t textureWidth = 1;
    uint16_t textureHeight = 1;
    bool linearFilter = false;
};

struct GSPrimitiveBatch
{
    std::array<GSVertex, 3> vertices{};
    uint8_t vertexCount = 0;
    GSDrawState state{};
};

struct GSTransferCommand
{
    GSBitBltBuf bitbltbuf{};
    GSTrxPos trxpos{};
    GSTrxReg trxreg{};
    uint32_t direction = 3;
};

struct GSTransferSnapshot
{
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t totalPixels = 0;
    uint32_t copiedPixels = 0;
    uint32_t direction = 3;
    size_t localToHostPendingBytes = 0;
};

struct GSPresentationRequest
{
    uint64_t pmode = 0;
    uint64_t smode2 = 0;
    uint64_t dispfb1 = 0;
    uint64_t display1 = 0;
    uint64_t dispfb2 = 0;
    uint64_t display2 = 0;
    uint64_t bgcolor = 0;
    uint64_t vsyncTick = 0;
    GSFrameReg contextFrames[2]{};
    GSFrameReg preferredSource{};
    uint32_t preferredDestFbp = 0;
    bool hasPreferredSource = false;
};

struct PresentationFrame
{
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t displayFbp = 0;
    uint32_t sourceFbp = 0;
    bool usedPreferred = false;

    explicit operator bool() const
    {
        return !pixels.empty() && width != 0u && height != 0u;
    }
};

enum class GSSyncReason : uint8_t
{
    Finish,
    LocalToHost,
    Presentation,
    DebugReadback,
    Reset,
};
```

## 0.4 现有唯一实现 `GSCpuBackend`（逐字关键定义）

文件：`ps2xRuntime/include/runtime/gs/gs_cpu_backend.h`（节选；完整私有成员含异步队列、RasterWorkers 行带、TexturePageCache、CLUT 代际、undo 日志等）

```cpp
struct GSRegisters;

class GSCpuBackend final : public GSRasterBackend
{
public:
    GSCpuBackend();
    ~GSCpuBackend() override;

    // Threads (including the caller) that rasterize batched primitives; 0 picks the default
    // (PS2X_GS_THREADS, else all cores but two). 1 draws every primitive immediately.
    void SetRasterThreads(uint32_t participants);

    // Runs commands that only change local memory on a GS thread, in submission order...
    void SetAsync(bool enabled);

    // The guest's privileged GS registers.
    void SetDisplayRegisters(const GSRegisters *regs);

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
    struct Command
    {
        enum class Kind : uint8_t
        {
            Submit, LoadClut, BeginTransfer, UploadImage,
            TextureFlush, ClearFramebuffer, WriteVram, CaptureFrame,
        };
        Kind kind = Kind::Submit;
        GSPrimitiveBatch batch{};
        GSTex0Reg tex0{};
        GSTexClutReg texclut{};
        GSTransferCommand transfer{};
        GSContext context{};
        uint32_t args[6]{};
        GSPresentationRequest display{};
        std::vector<uint8_t> data;
    };
    // ...私有：Enqueue/WaitForQueue/RunQueue/Execute + 光栅行带/纹理缓存/CLUT 代际/undo 日志...
};
```

**前端接线点（真实行号）**：

- `gs_frontend.cpp:108–112`：`GS::GS()` 构造 `m_backend(std::make_unique<GSCpuBackend>())`。
- `gs_frontend.cpp:114–123`：`init(...)`：空指针回退 `GSCpuBackend`，然后 `m_backend->Initialize(vram, vramSize)`。
- `gs_frontend.cpp:1636–1663`：`setRasterBackend(std::unique_ptr<GSRasterBackend> backend)`：空参回退 CPU；切换前 `Flush()` + `Sync(GSSyncReason::Reset)` + `SnapshotVram` 把外部 4 MiB 分配拷回；新后端 `Initialize(m_localMemoryStorage, m_localMemorySize)`。
- 后端持有：`std::unique_ptr<GSRasterBackend> m_backend`；生命周期锁 `m_backendLifetimeMutex`；状态锁 `m_stateMutex`（recursive_mutex）。

# 1. 经验纪要已确认的关键结论（设计前提，不要推翻）

## 1.1 DX11 后端定位

- 目标机 HD 4400 官方无 Vulkan ICD（Vulkan 驱动从 Gen9/Skylake 起步），只有完整 DX11.1；这是把 GS 光栅后端放到 D3D11 的原因。
- 包装模式：`GSDx11Backend` 包装一个 `GSCpuBackend`（`cpu_`）：传输 / CLUT / 线 / 点 / 精灵 / 不支持格式全部回落 CPU；可选挂第二个 CPU 实例做逐帧参考比对（`PS2X_GS_COMPARE=1`）。CPU 后端同时承担"硬件路径逐像素对照基准"职责。
- D3D11 只有一条图形时间线：Draw 之间 UAV 写有序可见，**无需** fragment barrier。

## 1.2 VRAM 双副本 / 页表同步

- GPU↔host 双副本，8KB 页粒度 PageSet：`gpuColor_/gpuZ_`（GPU 写过待下载）、`hostNewer_`（CPU 写过待上传）。
- `pushGpu()`：GPU 光栅前把 hostNewer 页 `UpdateSubresource` 上传；`pullGpu()`：CPU 访问前脏页回拷到 host。
- `vramBuf` 被 UAV 绑定时先解绑 GPU 状态，再做 `UpdateSubresource/CopyResource`，之后懒重绑。
- 纹理反馈页 / VRAM 一致性：纹理页与 hwOwned 页 / 批内 color / z 页集相交即拒；FBP/ZBP 切换时把旧 RTV 写回 VRAM UAV。

## 1.3 HLSL / SM5 限制与替代方案

- **无 fragment shader interlock**（DX11 无 `GL_ARB_fragment_shader_interlock` 等价物）：解法是每次 `Draw(4,1)` 只画一个图元（bbox 四边形 TRIANGLESTRIP），单图元光栅化每像素至多一个 fragment，普通 32-bit 读改写天然无竞争；16-bit PSM(2/10/50/58) 继续用 `InterlockedAnd/Or` 原子半字 RMW；跨 Draw 顺序由 D3D11 单队列串行语义保证。
- **无 fp64 shader 硬件**：Haswell FL11.0 无 `DoublePrecisionFloatShaderOps`；Z 重心插值移植为 double-single（双 float，48-bit 尾数）：`dsFromDoubleBits` + Knuth two-sum / Dekker two-product；`zd = z0 + (z1−z0)·w1 + (z2−z0)·w2`，`zv = uint(float(zd + 0.5))`。
- HLSL 移植踩坑（必须遵守）：`RWStructuredBuffer<uint> vram : register(u0)`；`atomicAnd/atomicOr` → `InterlockedAnd/InterlockedOr`（带 out 原值参数）；`gl_FragCoord` → `SV_Position` 的 `pos.xy`；`gl_VertexIndex` → `SV_VertexID`；顶点 Y：**NDC = 1 − y/1024**（D3D11 视口 y 向下）；HLSL 无构造式数组初始化；`linear`、`pass` 是保留字需改名；全局 `const uint` 必须 `static const uint`；单条字符串字面量 >24KB 拆段拼接；`#define NOMINMAX`。
- cbuffer 对齐：数组元素必须按 16 字节步长；`uint g_mask[16]` 这类布局非法，应改 `uint4[4]`。
- 待实测口径风险（一期保持回退，不默认开启）：INV_SRC_ALPHA 与翻倍 alpha 共存的非线性偏差；ZTST→D3D11 比较方向依赖反深度前提；VS 是否需齐次除法；TEX1 线性过滤遗漏 mmin；HIGHLIGHT 叠加归一化口径；深度管线缺口（上游 VS z=0.0、PS 不写 SV_Depth、DepthEnable=FALSE/ALWAYS、整数 Z 比较）。

## 1.4 准入谓词（hwEvaluate）与回退规则

- 图元进入硬件路径前逐项短路判定，典型 reason：非三角形族、帧缓冲 PSM 不合法、ZMSK=0 或 ZTST 非常规、DATE、ABE、PABE、FBA、ATE、FGE(FOG)、DTHE、COLCLAMP=MASK、FBMSK、非法 scissor、纹理 PSM 非法、纹理页与已占用 / 批内 FB/Z 页相交。
- 批级二次校验：同一 HW Draw 只能共享一个 FBP/FBW/PSM 与一个 scissor，混合即拒（`HW_R_MIXED_STATE`）。
- 必须回退 CPU/UAV 的图元 / 格式：PABE、FBA、FGE、DTHE、非常规帧缓冲 PSM、Z PSM 非 {48,49}、TEX-FB/TEX-Z 页重叠、texCfgBad、非法 scissor、DATE、ATE、atstAfail 非 KEEP、COLCLAMP=MASK、FBMSK、ZMSK=0；混合中 `As>128`、`FIX>0x80`、`Ad`（DestAlpha）、选择子 3、双源混合设备不支持时回退；线 / 点 / 精灵在 M1 漏斗不进硬件路径。
- 运行时回退触发：图元字段填充失败（退化 / culled）、设备丢失（`!dxReady_`）、shader 编译失败、设备能力不足、`PS2X_GS_FAIL_TEST=context|shaders` 探测失败。
- 未证安全的状态组合一律保序回退 CPU；回退前后顺序语义（writeSeq / 目标版本 / CLUT 代际）不变；回退绘制前 `flushPending()` 保证 GPU 图元先落地；CLUT 槽上传前先 flush，杜绝排队批次引用被覆盖槽位。

## 1.5 动态缓冲环红线

- 上游未建 `ID3D11Fence`/GPU fence；未实现 fence 前保守做法：**每帧 `D3D11_MAP_WRITE_DISCARD` 重置，不跨帧复用**；`MapNoOverwriteOnDynamicBufferSRV` 能力与 `MISC_BUFFER_STRUCTURED+DYNAMIC` 兼容性必须设备实测，不支持则干净回退 DISCARD。
- 缓冲对齐 16B；非 2 的幂对齐回退 16B。

## 1.6 老电脑优化（按 ROI，一期只做可落地部分）

- P0：Release 关闭运行时日志 / 激进日志 / 函数追踪 / 调试 UI 默认值；诊断探针时钟读按 N 帧聚合；诊断开关默认关。
- P1：GS 提交 / 驱动 CPU 开销——错误检查预算制（不要每批 `GetDeviceRemovedReason`）；上传日志 / 页集查询按序号有序、可提前终止、可裁剪；CLUT 重载备忘录（TEX0/TEX2 相同且无传输时跳过 flush 与 256 项重读）；全透明 / 零贡献批次跳过（未证安全只计数，不收收益）。
- P2：前端热路径重复计算 / 冗余清零 / 状态拷贝削减；同状态 run 合并；硬件合批必须保留 bbox 相交检查。
- P3：Present 路径削减整缓冲 fill / 逐行 memcpy / 整张 UpdateTexture；GS worker 线程开关（老机器允许关掉异步）；`GS_REG_FINISH` 只做一次往返。
- 构建基线：保持 x86-64-v2（SSE4.2/POPCNT）；不开 fast-math（破坏 VU1 浮点 bit-exact 校验）；AVX/AVX2 路径走运行时 CPUID 探测，探测失败回退 SSE4.2。
- 工作点阶梯（可选 header-only 状态机）：档位 `{0.35, 0.45, 0.55, 0.70, 0.85, 1.00}`，降档 `<target−2`、升档 `>target+1`、3 帧死区；降档冷却 2s、升档冷却 6s；稳定 3 秒锁 10 秒；NaN/负值 / 0 fps 防护；只在安全点（Present 边界、GPU 队列已同步）调 scale；热重建 RT/depth 不能丢当前画面或用已释放纹理。

## 1.7 全游戏适配通用回退

- 双通道架构：DX11 硬件后端 + 包装的 CPU 后端；准入谓词短路；未证安全状态一律回退；设备能力分级干净回退；降级不丢顺序语义；分辨率 / 性能降级走阶梯；对比验证闸门（`COMPARE=1` 逐 present diff，零新增不一致帧）。
- **禁止**按单个游戏硬编码 hack；**禁止**静默降级、删除已有功能、写死假数据、跳过异常捕获、注释掉测试；语义近似快路径不得默认开启；未验功能（HW_RT、批处理、环复用、D1D2、GPU 时间戳 / 重叠历史）环境变量默认 0。

# 2. 本轮（第 1 轮）交付要求

请按以下结构给出**架构与设计方案**（完整 C++20 / MSVC 可编译代码在后续轮次追要；本轮设计中涉及的类名、方法签名、成员变量、常量、环境变量名必须与第 0 节真实接口一致）：

1. **完整文件清单**：建议路径 `include/runtime/gs/dx11/...` 与 `src/lib/gs/dx11/...`，每个文件职责、相互依赖关系。
2. **DX11 GS 光栅后端总体架构**：类关系（`GSDx11Backend final : public GSRasterBackend`，包装一个 `GSCpuBackend` 做回退；可选参考 CPU 实例）、设备 / 上下文单例、VRAM 双副本页集、CLUT 槽环、批聚合、动态缓冲环、HLSL 着色器组织；与 `GS` 前端的接线方式（`setRasterBackend` 分支、环境变量选择、失败回退）。
3. **17 个虚方法逐个职责映射**：每个方法在 DX11 后端内的职责、调用顺序、先 `flushPending()` 还是先判准入、回退条件（哪些直接转 `cpu_->...`）、与 CPU 路径的顺序语义保证。
4. **环境变量 / 配置开关完整清单**：名称、默认值、clamp 范围、解析时机、诊断输出格式（如 `[gsq2]/[wait]/[dx11cmp]/[prof]` 类前缀）；明确列出哪些未验路径必须默认 OFF；补充 `PS2X_GS_FAIL_TEST=context|shaders`、`PS2X_GS_COMPARE` 的行为。
5. **呈现边界明确取舍**：一期 DX11 只做 GS 光栅与 GPU VRAM 簿记，最终帧仍走现有 CPU Present 路径产出 `PresentationFrame` RGBA 交回 raylib 纹理；二期再议 D3D11 独立交换链。请说明：一期 / 二期边界、为什么不照搬上游 SDL/Vulkan 交换链、一期 Present 前 `pullGpu()` 一致性保证、设备丢失时 Present 如何回退到 CPU 帧。
6. **准入谓词 `hwEvaluate` 设计**：reason 清单（`HW_R_*`）、判定顺序、每条对应的寄存器 / 位域条件、批级二次校验（FBP/FBW/PSM/scissor 一致性）；混合 / 深度状态映射表（可精确映射到 D3D11 BlendOp/BlendFactor/比较函数的组合与回退条件；双源混合用法与设备能力探测）。
7. **与真实接口的对接点清单**：哪些方法直接实现 17 个纯虚；任何需要的接口扩展（优先非虚辅助方法 / 工厂返回值 / 后端能力探测，**不动 17 个纯虚签名**）；列出你发现的真实接口与上游设计之间的差距。

# 3. 硬性约束（必须遵守）

- 完整 C++20 / MSVC 可编译；**不要省略号、不要伪代码、不要"此处略"**。本轮设计中的签名 / 常量 / 环境变量必须可直接落到第 0 节真实接口上。
- DX11 编译默认 OFF（CMake option `PS2X_ENABLE_DX11` 默认 OFF，仅 WIN32 编 DX11 源）；未验证路径默认 OFF。
- 设备创建 / 特性探测 / 着色器编译失败 → 自动完整回退 `GSCpuBackend`，不静默错渲染；设备丢失粘性标记并回退 CPU。
- 禁止按单个游戏硬编码 hack；不改 17 个纯虚方法签名；不破坏现有 CPU 路径；存档 / 输入 / 渲染 / ABI 不变。
- 不引用本项目不存在的类型 / 函数（如 `ps2_sdl_platform`、`ps2_dx11_*` 上游符号）；若设计需要，明确标注为"新增"。
- HLSL SM5.0：无 fp64、无 fragment shader interlock；给出替代方案（每图元一次 Draw / 双单精度 Z 插值 ds / 16-bit 原子 RMW）。
- 输出按文件 / 章节组织；代码块标注文件名；不确定的实现细节如实标注【待后续轮次补全】，不要编造实测结果、FPS 或文件变更。
