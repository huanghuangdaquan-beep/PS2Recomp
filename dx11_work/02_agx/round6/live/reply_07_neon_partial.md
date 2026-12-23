生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 实现 AVX2 栅格化分支并复核帧上传边界
[Agent 状态] 设置 AVX2 独立编译与运行时分派
[Agent 状态] 核对 UploadFrame 寄存器偏移与边界
[思考] 审阅你的光栅化内核源代码文件
模型输出:
# ① AVX2 独立编译单元与 CMake 分派（R6-D8）

## 结论与裁决

1. **编译隔离与现状冲突定位**：
   - `gs_cpu_opt_helpers.h:172-191` 原 `FillCt32Span32` 将 `_mm256_*` 放在头文件中并依赖 `#if defined(PS2X_COMPILED_WITH_AVX2) && defined(__AVX2__)`。在基线 `x86-64-v2`（禁止全局 `/arch:AVX2` / `-march=native`）下该分支永远是死代码；且 `gs_cpu_backend.cpp:1875-1877` 默认开启 `PS2X_CPU_AVX2=true`，与新内核保守默认 `0` 的口径不一致。
   - **裁决**：新增独立编译单元 `ps2xRuntime/src/lib/gs/gs_cpu_opt_avx2.cpp`，仅对该单文件施加 per-file `/arch:AVX2`（MSVC/Clang-CL）或 `-mavx2`（GCC/Clang）与 `SKIP_UNITY_BUILD_INCLUSION TRUE`；基线 TU 仅持有函数指针表 `GSCpuAvx2KernelTable` 与标量实现，绝不把任何 AVX2 intrinsic 或 VEX 指令编进基线 TU，确保无 AVX2 CPU 绝不 `SIGILL`。
2. **新配置项与门控口径**：
   - 结构体 `GSCpuOptConfig`（`src/lib/gs/gs_cpu_opt_helpers.h`）：
     - `bool enableAvx2Master = true;` —— 对应 env `PS2X_CPU_AVX2`（默认 `1`，设 `0` 强制总闸关闭，兼容既有 `gs_cpu_backend.cpp:1875-1877`）。
     - `bool enableAvx2Kernel = false;` —— 对应 env `PS2X_CPU_AVX2_KERNEL`（默认 `0`，新 AVX2 内核显式 opt-in 门控）。
     - `bool enableAvx2SpanFill = false;` —— 派生只读结果：`enableAvx2Master && enableAvx2Kernel && ProbeCpuAvx2Support()`（默认 `false`）。
   - 读取落点：`LoadCpuOptConfigFromEnvOnce()`，仅在 `GSCpuBackend::InitializeNow`（`gs_cpu_backend.cpp:1875-1877`）调用一次，热路径零 `getenv`。
3. **首批 AVX2 热路径落点与必须留标量/解释器的边界**：
   - **首选热路径 #1（填充类 — `FillCt32Span32`）**：
     - `GSCpuBackend::ClearFramebufferNow`（`gs_cpu_backend.cpp`）：仅当 `context.frame.psm == GS_PSM_CT32 && mask == 0u` 时，PS2 CT32 每个 **8×8 像素块（64 个 `uint32_t` = 256 字节）在 VRAM 中严格连续**；对 8×8 对齐块直接调用 `m_avx2Kernels.fillCt32Span32(dst, 64u, source)`，非 8 对齐边缘走标量。
     - `GSCpuBackend::PresentFromLocalMemory`（`gs_cpu_backend.cpp`，双 CRT 合成路径）：宿主线性 RGBA32 背景行填充直接调用 `m_avx2Kernels.fillCt32Span32`。
   - **首选热路径 #2（混合 span 类 — `BlendLinearRgba8Span32`）**：
     - `GSCpuBackend::PresentFromLocalMemory`（`gs_cpu_backend.cpp`，双 CRT 线性 RGBA32 合成循环）：对连续线性 RGBA32 扫描线做定点数精确 `/ 255` alpha 混合（`((x + 1 + (x >> 8)) >> 8)` 与标量 `uint32_t / 255u` 逐位一致），尾部 `< 8` 像素自动回退标量。
   - **必须留在标量/解释器的边界（禁止进 AVX2）**：
     - Swizzled VRAM 单条扫描线直接线性写（CT32 列内水平相邻像素跨行交错，直接 `_mm256_storeu_si256` 会破坏 `y+1` 行）。
     - `fbmsk != 0` 掩码写、CT24（须保留高字节）、CT16/CT16S（16-bit 布局）、带逐像素深度/Alpha 测试/抖动/雾化的通用光栅主循环。
     - VU0/VU1 微程序执行与状态更新：`CLIP` 标志（仅 SSE 标量实现，AVX2 不算 CLIP）、`VI`/`Q`/`R`/`MAC`/`STATUS` 状态位、分支延迟槽与 `XGKICK` 必须留在标量/解释器（且 AVX2 堆砌到 VU1 无收益）。
4. **A/B 对照与 i3-4170 耗时采样口径**：
   - **逐位等价性**：`FillCt32Span32Avx2` 与 `FillCt32Span32Scalar`、`BlendLinearRgba8Span32Avx2` 与 `BlendLinearRgba8Span32Scalar` 在所有对齐/非对齐长度（`count = 0, 1, 7, 8, 9, 15, 16, 63, 64, 65, 512, 640`）和全值域边界输入下要求 **0 字节差异（`memcmp == 0`）**。
   - **i3-4170 单函数耗时采样**：固定工作集（L1 驻留 `64` 像素单块、L2 驻留 `4096` 像素、DDR3-1333 UMA 帧级 `640×448` 块清屏与线性混合），预热 200 轮后用 `std::chrono::steady_clock`（Windows 下对应 QPC）连续采 2000 轮取中位数与 P95 微秒耗时，对比 `PS2X_CPU_AVX2=0`（标量）与 `PS2X_CPU_AVX2=1 PS2X_CPU_AVX2_KERNEL=1`（AVX2）；不预设加速比数字。

---

## 完整文件与补丁（D8）

### 1. 独立 AVX2 编译单元（完整新建文件）

=== FILE: src/lib/gs/gs_cpu_opt_avx2.cpp ===
```cpp
#include <cstdint>

#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
#include <immintrin.h>
#endif

namespace ps2x::gs::cpu
{

// 独立 /arch:AVX2 (-mavx2) 编译单元：
// 1) 仅在运行时 ProbeCpuAvx2Support() && PS2X_CPU_AVX2!=0 && PS2X_CPU_AVX2_KERNEL=1 通过后经函数指针调用。
// 2) 不更新任何 VU/GS 架构状态位（CLIP/VI/Q/R/MAC），纯数据 span 内核，尾部不足 8 像素回退标量。
// 3) CMake 必须设置 SKIP_UNITY_BUILD_INCLUSION TRUE，防止 VEX 指令污染基线 x86-64-v2 TU。

void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (count >= 8u)
    {
        const __m256i v = _mm256_set1_epi32(static_cast<int>(rgba));
        // 每次写 8 个 uint32_t（32 字节）；PS2 CT32 8x8 连续块（64 像素）恰好 8 轮无尾部。
        for (; i + 8u <= count; i += 8u)
        {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }
#endif
    for (; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

// 线性 RGBA32 固定因子 Alpha 混合内核（用于双 CRT 合成或宿主线性帧缓冲混合）：
// 公式与标量版逐位一致：out_c = (src_c * factor + dst_c * (255 - factor)) / 255
// Alpha 通道：preserveDstAlpha==true 保留 dst[3]，否则取 src[3]（对应 PMODE.AMOD）。
void BlendLinearRgba8Span32Avx2(uint8_t *dstRgba,
                                const uint8_
WebChannel 会话已建立并关闭 (SID=p4bdYd...SILA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_4899df9d970d21ff requestId=r_9a7cbb3b362494db responseId=rc_05a7533a460ed890
生成遥测: 出 1.7K tok · 解码 15.9 t/s (峰值 128) · 端到端 6.6 t/s · 首字 88.5s · 总 259.0s
