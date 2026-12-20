# 取码阶段 · 第 1 批：配置 / 寄存器解码 / 页集 / 阶梯状态机完整源码

设计已在本会话前 4 轮定稿。现在请按设计产出**可直接编译落地的完整 C++20 / MSVC 源码**。本轮只交付以下 5 个文件，逐个给出完整内容，代码块标注最终落点路径。

## 交付文件（建议落点）

1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`
2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`
3. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h`
4. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h`
5. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h`

## 真实接口约束（逐字，不得臆造）

- `GSRasterBackend` 与 `gs_types.h` 字段为准。`GSPrimitiveBatch{ std::array<GSVertex,3> vertices; uint8_t vertexCount; GSDrawState state; }`；`GSDrawState{ GSContext context; GSPrimReg prim; GSTexaReg texa; GSTexClutReg texclut; bool pabe; uint64_t scanmsk; uint64_t dimx; uint64_t dthe; uint64_t colclamp; uint8_t fogR/fogG/fogB; uint16_t textureWidth/textureHeight; bool linearFilter; }`；`GSContext{ GSFrameReg frame; GSScissorReg scissor; GSTex0Reg tex0; GSXYOffsetReg xyoffset; GSZbufReg zbuf; uint64_t tex1/miptbp1/miptbp2/clamp/alpha/test/fba; }`；`GSPrimReg{ GSPrimType type; bool iip/tme/fge/abe/aa1/fst/ctxt/fix; }`；`GSFrameReg{ uint32_t fbp,fbw; uint8_t psm; uint32_t fbmsk; }`；`GSZbufReg{ uint32_t zbp; uint8_t psm; bool zmask; }`。
- 本项目**没有** `ps2_sdl_platform`、`ps2_dx11_*` 等上游符号；不要引用不存在的类型/函数。

## 各文件要求

### `gs_dx11_config.h` / `.cpp`
- 结构 `GSDx11Config`，成员覆盖前几轮定稿的全部开关（环境变量与默认值见下）；工厂函数 `const GSDx11Config &LoadGSDx11ConfigFromEnv()`（进程内缓存，热路径零 `getenv`）。
- 环境变量表（变量名 / 默认值 / clamp）：
  - `PS2X_GS_BACKEND` 默认 `"cpu"`，合法值 `"cpu"|"dx11"`；
  - `PS2X_GS_COMPARE` 默认 `0`，`0..1`；`PS2X_GS_COMPARE_TOLERANCE` 默认 `0`，`0..255`；
  - `PS2X_GS_FAIL_TEST` 默认 `""`，`""|"context"|"shaders"`；
  - `PS2X_GS_DX11_HW_RT` 默认 `0`；`PS2X_GS_DX11_BATCH` 默认 `0`；`PS2X_GS_DX11_RING_REUSE` 默认 `0`；`PS2X_GS_DX11_D1D2` 默认 `0`；`PS2X_GS_DX11_GPU_TIMING` 默认 `0`（均 `0..1`，未验路径默认 OFF）；
  - `PS2X_GS_DX11_CLUT_SLOTS` 默认 `64`，clamp `8..256` 向上取 2 的幂；
  - `PS2X_GS_DX11_PERF_PROBE` 默认 `0`；`PS2X_GS_DX11_DIAG_INTERVAL` 默认 `60`，`1..3600`；`PS2X_GS_DX11_ERR_CHECK_BUDGET` 默认 `64`，`1..4096`；
  - `PS2X_GS_DX11_PERF_LADDER` 默认 `0`；`PS2X_GS_DX11_TARGET_FPS` 默认 `60`，`15..240`；`PS2X_GS_DX11_CPU_ASYNC` 默认 `0`；`PS2X_GS_DX11_WARP` 默认 `0`。
- 解析失败/非法值按默认值处理；数值 clamp 后保存；`bool` 接受 `1/true/yes/on`（不区分大小写）。
- `.h` 只放声明与内联读取；`.cpp` 放 `getenv` 解析与 clamp 实现。

### `gs_dx11_regs.h`
- 头文件内联的 PS2 打包 `uint64_t` 寄存器位域解码器：`TEST`（ATE bit0、DATE bit14、AFAIL bits12-13、ZTST bits17-18）、`ALPHA`（A bits0-1、B bits2-3、C bits4-5、D bits6-7、FIX bit32-39）、`FBA` bit0、`CLAMP`、`TEX1`（mmag bit5、mmin bits6-8）、`DTHE` bit0、`COLCLAMP` bit0、`SCANMSK` bits0-1。
- 每个解码函数给纯函数签名与注释位含义；不引入 D3D 头。

### `gs_dx11_pages.h`
- `GSDx11PageSet`：4 MiB VRAM 的 8 KB 页粒度位图（512 页 = `uint64_t[8]`）；方法：`set(page)`、`clear(page)`、`test(page)`、`setAll()`、`clearAll()`、`orWith(other)`、`unionWith(other)`、`intersects(other) const`、`isEmpty() const`、`pagesForRect(baseByte, sizeBytes)`（页区间闭集，含越界钳制）、`count() const`。
- 提供 `pageOfOffset(uint32_t offset) const` 静态辅助；页集运算按 512 bit 实现，不依赖 `std::bitset`（便于移植）。

### `gs_dx11_perf_ladder.h`
- header-only `GSDx11PerfLadder`：档位 `{0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f}`；状态机输入 `(fps, nowMs, targetFps)`；规则：降档 `<target−2`、升档 `>target+1`、3 帧死区；降档冷却 2s、升档冷却 6s；稳定 3 秒锁 10 秒；NaN/负值/0 fps 防护（非法输入保持当前档并计数）；输出当前缩放与日志字段（`old -> new (fps ...)`）。
- 无 D3D 依赖；不做热重建 RT/depth（那是后端职责）。

## 硬性约束

- **完整代码，不要省略号、不要伪代码、不要「此处略」**；每个文件自包含可编译（缺的标准库头显式 `#include`）。
- 代码与前几轮设计的类型/开关命名保持一致；发现设计缺口时在代码注释标 `【实现待定】`，不要臆造 API。
- 不修改 `GSRasterBackend` 纯虚签名；不破坏现有 CPU 路径；DX11 相关类型默认不被 CPU 路径引用。
- 若本轮输出被截断，请在结尾标注「未完成文件: <路径>」，下一轮我 `-r` 续问补齐。
