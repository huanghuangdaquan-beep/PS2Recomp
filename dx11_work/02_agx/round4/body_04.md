# Q4：DX11 tex_state + HLSL swizzle 与仓库 GSMem 逐 bit 对齐

## 待贴源码
### round3 取码的纹理状态/采样（拟合入对象）
<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.h>>>

<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/gs_dx11_tex_state.cpp>>>

<<<FILE:r3code/ps2xRuntime/src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl>>>

### 仓库 GSMem swizzle 口径（对齐基准）
<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_memory.h>>>

<<<FILE:ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct32.h>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmct16.h>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmt8.h>>>

<<<FILE:ps2xRuntime/include/runtime/gs/ps2_gs_psmt4.h>>>

## 现状问题
HLSL `FetchTexelRaw` 当前用线性 pitch 寻址（`baseBytes + (y*stridePixels+x)*bpp`），文件头注释明确"若 gpuBuf_ 存 PS2 swizzled pages，需替换为仓库精确 swizzle LUT"。仓库 host VRAM 经 `GSMem::TargetPixelOffset(psm)` / `PixelStorageTraits<psm>::Address(...)` 做列/块/页三级 swizzle；HLSL 侧无法直接调 C++ LUT，需要等价的闭式寻址或把 LUT 作为常量/纹理上传。

## 请给裁决与完整补丁

1. **逐 PSM 寻址对齐**：对照仓库 `TargetPixelOffset` / `BlockOffset` / `PageId` / `Address`，列出 CT32 / CT24 / CT16 / CT16S / Z32 / Z24 / T8 / T4 每种格式的：像素→块→页→字节地址闭式公式（位分解：x/y 各位如何映射列号、块号、页号、块内偏移）；CT24 字节打包、CT16/CT16S 5551/1555 位序、T8/T4 索引字节/半字节偏移与仓库 `ReadCT32/ReadCT16/ReadTexture` 完全一致。
2. **StructuredBuffer<uint> 镜像寻址**：只读镜像 SRV 为 `StructuredBuffer<uint>`（stride 4 字节）；给出"像素 (x,y) → word 索引 / 字内字节偏移 / 位偏移"的换算，与 host 端 `GSMem` 同一口径；说明镜像缓冲是否需要按 swizzle 布局上传，还是保持 host 线性布局由 HLSL 复刻 swizzle 公式（两方案带宽/精度取舍，HD4400 + DDR3-1333 口径）。
3. **CLUT 上传与寄存器语义**：256×1 CLUT 纹理的上传布局；`csa`（CLUT 入口偏移）、`cou`（CLUT 宽度/列数）、`cov`（CLUT 行号）、`cld`（CLUT 加载格式 16/32 位）、`csm`（1=CSM1 16×16 / 0=CSM2 线性）在 C++ 解码与 HLSL 索引查找中的语义；CSM1 块交换口径；CLUT 与目标页重叠拒绝规则。
4. **增量镜像刷新**：`SyncPagesFromWritableVram` 只 `CopySubresourceRegion` 脏页（8KiB 页）的落点：页→缓冲子区域偏移换算、连续脏页合并、neededPages 与 dirtyPages 求交；避免每批整块 4MiB CopyResource；TextureFlush / RT 复用为纹理 / CLUT 变更时的镜像失效口径。
5. **自检思路**：给出 host `GSMem::ReadCT32/ReadCT16/ReadTexture` 与 HLSL 取色逐像素等价性的核对用例（固定 swizzle 图案、各 PSM 边界坐标）。

输出：HLSL 补丁用 `=== FILE: ...hlsl ===` 围栏；C++ 用 `.h/.cpp` 围栏；公式与现有 `ps2_gs_memory.*` 字段名逐字对应；不引入游戏特化；索引纹理/CLUT 未验证路径保留默认关闭开关。
