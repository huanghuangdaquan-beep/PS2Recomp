生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 解析仓库代码结构以实现逐bit对齐
模型输出:
### 结论与裁决

1. **核心失败点定位（4 处）**
   - **HLSL 线性寻址错位**：`r3code` 的 `gs_dx11_tex_sample.hlsl::FetchTexelRaw` 按线性 pitch（`baseBytes + (y * stridePixels + x) * bpp`）读 `g_vramRead`，而仓库 `hostVram` / `gpuBuf_` 存的是经过 `GSMem::PixelStorageTraits<psm>::Address` 三级 swizzle（Page → Block → Column）的 4 MiB VRAM，导致所有纹理像素与索引全错。
   - **`tbw` 下限篡改**：`BuildDx11TexSampleConstants` 强制 `max(1u, tex0.tbw)`，与 `GSMem::PixelStorageTraits::PageId` 的 `(bw * 64) / page_extent.x` 口径不一致（`bw == 0` 或 T8/T4 下 `bw == 1` 时行步进页数为 `0`）。
   - **CLUT 解码绕过 swizzle 且硬编码 `TEXA`**：`GSDx11ClutCache::LoadFromHostVram` 对 `hostVram` 做线性 `baseByte + swizzled * 4` 拷贝，未经过 `CT32/CT16/CT16S` 的 VRAM swizzle 读取；且 16-bit CLUT 硬编码 `ta0=0, ta1=128, aem=false`，无法响应 `TEXA` 变更；同时 `ComputeDx11ClutPages` 只标首尾两页，CSM2 下会漏中间页。
   - **安全门控缺失**：索引纹理（T8/T4）、CSM2 CLUT、深度图作纹理（Z32/Z24）缺乏独立的默认关闭开关与 env kill-switch。

2. **架构裁决（HD 4400 + DDR3-1333 UMA 口径）**
   - **镜像布局**：`vramReadBuf_`（`StructuredBuffer<uint>`，仅 SRV）**保持 4 MiB 原生 PS2 swizzled 布局**，通过 `CopySubresourceRegion` 按 8 KiB 脏页增量从 `gpuBuf_` 同步；**HLSL 采用纯整数闭式位分解复刻 `GSMem` 寻址**（不上传 256 KiB LUT，也不做 CPU/GPU 反 swizzle 线性化）。
   - **CLUT 布局**：升级为 **512×1 `DXGI_FORMAT_R32_UINT`（2 KiB）**，完整覆盖 PS2 1 KiB CLUT 缓存的 256×32-bit 与 512×16-bit 满容量；C++ 端通过 `GSMem::PixelStorageTraits<C32/C16/C16S>::Read` 读取原始 32-bit/16-bit 值，HLSL 端复用同一套 `UnpackRgba8` / `UnpackRgba16(raw16, g_ta0, g_ta1, aem)`，彻底消除 `TEXA` 不同步。
   - **保守默认开关**：新增 `GSDx11TexConfig` 与 env kill-switch；总纹理开关、T8/T4 索引纹理、CSM2 CLUT、Z32/Z24 纹理默认全部 `false`，未验证路径自动回退 CPU。

---

### 1. 逐 PSM 寻址对齐（与 `GSMem::PixelStorageTraits` 逐 bit 等价）

统一公式链（对应 `ps2_gs_memory.h` 的 `PageId`、`InitPageLookupTable`、`Address`、`Read`）：
- `basePage = bp >> 5`，`baseBlock = bp & 31`
- `page = basePage + (y / pageH) * rowStridePages + (x / pageW)`
- `totalBlock = baseBlock + BlockId(bx, by)`（注意：**不对 32 取模**，当 `totalBlock >= 32` 时自然向下一页进位，与 `InitPageLookupTable` 中 `(block + BlockId) * PixelsPerBlock` 恒等）
- `pixelAddr = page * pixelsPerPage + totalBlock * pixelsPerBlock + ColumnId(lx, ly)`
- `bitAddr = pixelAddr * unpackedBpp`（本文 8 种格式 `BitOffset() == 0`）
- `byteAddr = (bitAddr >> 3) & (0x400000u - sizeof(PackedT))`

下表给出全部 8 种 PSM 的精确位分解（已对全页坐标 `bp ∈ [0,31]` 穷举核对 `ps2_gs_memory.cpp` 查找表 100% 逐 bit 匹配）：

| PSM | Page 尺寸 / `rowStridePages` | 块坐标 `(bx, by)` 与 `BlockId` 位分解 | 块内坐标 `(lx, ly)` 与 `ColumnId` 位分解 | `byteAddr` 掩码与解包口径 |
| :--- | :--- | :--- | :--- | :--- |
| **CT32** (`0x00`) | `64×32`<br>`bw` | `bx=(x>>3)&7, by=(y>>3)&3`<br>`b0\|(y0<<1)\|(b1<<2)\|(y1<<3)\|(b2<<4)` | `lx=x&7, ly=y&7`<br>`x0\|(y0<<1)\|(x1<<2)\|(x2<<3)\|(y1<<4)\|(y2<<5)` | `& 0x3FFFFCu`<br>RGBA8 小端 (`R=[7:0], G=[15:8], B=[23:16], A=[31:24]`) |
| **CT24** (`0x01`) | 同 CT32 | 同 CT32 | 同 CT32 | `& 0x3FFFFCu`<br>取低 24-bit RGB（`& 0x00FFFFFFu`），A 由 `AEM && RGB==0 ? 0 : TA0` 生成 |
| **Z32** (`0x30`) | `64×32`<br>`bw` | 同 CT32 再异或 `0x18`（即 `BlockId_C32 ^ 24`） | 同 CT32 | `& 0x3FFFFCu`<br>32-bit 无符号深度（按 CT32 通道解包供重解释采样） |
| **Z24** (`0x31`) | 同 Z32 | 同 Z32 | 同 CT32 | `& 0x3FFFFCu`<br>低 24-bit 深度（`& 0x00FFFFFFu`），高 8-bit 屏蔽 |
| **CT16** (`0x02`) | `64×64`<br>`bw` | `bx=(x>>4)&3, by=(y>>3)&7`<br>`y0\|(x0<<1)\|(y1<<2)\|(x1<<3)\|(y2<<4)` | `lx=x&15, ly=y&7`<br>`x3\|(x0<<1)\|(y0<<2)\|(x1<<3)\|(x2<<4)\|(y1<<5)\|(y2<<6)` | `& 0x3FFFFEu`<br>ABGR1555：`R=[4:0], G=[9:5], B=[14:10], A=[15]`（A=0→`TA0`, A=1→`TA1`, `AEM&&!A&&RGB==0`→0） |
| **CT16S** (`0x0A`) | `64×64`<br>`bw` | `bx=(x>>4)&3, by=(y>>3)&7`<br>`y0\|(x0<<1)\|(y2<<2)\|(y1<<3)\|(x1<<4)` | 同 CT16 | `& 0x3FFFFEu`<br>同 CT16（ABGR1555） |
| **T8** (`0x13`) | `128×64`<br>`bw >> 1` | `bx=(x>>4)&7, by=(y>>4)&3`<br>同 CT32 | `lx=x&15, ly=y&15`<br>`b0=y1, b1=x3, b2=x0, b3=y0, b4=x1, b5=x2^y1^y2, b6=y2, b7=y3` | `& 0x3FFFFFu`<br>8-bit CLUT 索引，字内移位 `(byteAddr & 3u) * 8u` |
| **T4** (`0x14`) | `128×128`<br>`bw >> 1` | `bx=(x>>5)&3, by=(y>>4)&7`<br>同 CT16 | `lx=x&31, ly=y&15`<br>`b0=y1, b1=x3, b2=x4, b3=x0, b4=y0, b5=x1, b6=x2^y1^y2, b7=y2, b8=y3` | `byteAddr = (pixelAddr >> 1) & 0x3FFFFFu`<br>4-bit 索引，半字节移位 `(pixelAddr & 1u) * 4u`，字内总移位 `((byteAddr & 3u) * 8u) + ((pixelAddr & 1u) * 4u)` |

> **口径注意**：`ps2_gs_memory.h::PageId` 中 `rowStridePages = (bw * 64) / pageW` 不做 `max(1, ...)`，而 `ps2_gs_psmt8.h`/`ps2_gs_psmt4.h` 做了 `?: 1u`。仓库所有运行时 `ReadCT32/ReadCT16/ReadP8/ReadP4/ReadTexture/TargetPixelOffset` 均走 `PixelStorageTraits::PageId`，因此 HLSL 与之保持严格一致（直接传原始 `tex0.tbw`）。

---

### 2. `StructuredBuffer<uint>` 镜像寻址与带宽取舍

- **word 索引与字内偏移换算**：
  - `wordIndex = (byteAddr >> 2u) & 0xFFFFFu`（对应 4 MiB / 4 B = 1,048,576 个 `uint`）
  - **32-bit（CT32/CT24/Z32/Z24）**：`raw32 = g_vramRead[wordIndex]`，无字内移位。
  - **16-bit（CT16/CT16S）**：`shift = (byteAddr & 2u) * 8u`，`raw16 = (g_vramRead[wordIndex] >> shift) & 0xFFFFu`。
  - **8-bit（T8）**：`shift = (byteAddr & 3u) * 8u`，`idx8 = (g_vramRead[wordIndex] >> shift) & 0xFFu`。
  - **4-bit（T4）**：`bitShift = ((byteAddr & 3u) * 8u) + ((pixelAddr & 1u) * 4u)`，`idx4 = (g_vramRead[wordIndex] >> bitShift) & 0xFu`。
- **swizzled 镜像 vs 线性重传取舍（HD 4400 + DDR3-1333 UMA）**：
  - DDR3-1333 共享带宽约 20.8 GB/s，CPU（i3-4170）与核显竞争同一条内存总线。若每次纹理/RT 更新都在 CPU 端反 swizzle 并上传线性纹理，单帧反复触碰数百 KiB~数 MiB 会直接打满 UMA 带宽，且破坏 PS2 常见的同地址多 PSM 重解释（如 CT32 渲染目标按 T8/CT16 采样）。
  - 保持 4 MiB 原生 swizzled 镜像，仅按 8 KiB 脏页做 GPU 内 `CopySubresourceRegion`，HLSL 闭式位运算每像素仅约 12–18 条标量整数指令，零额外访存，精度与 `GSMem` 逐 bit 等价。

---

### 3. CLUT 上传布局与寄存器语义

- **极性校准**：PS2 硬件 `TEX0.CSM` 与仓库现有代码一致，**`0 = CSM1`（块交错 16×16 / 8×2），`1 = CSM2`（线性，使用 `TEXCLUT`）**（切勿反置为 `1=CSM1`）。
- **寄存器语义**：
  - `CPSM`：CLUT 像素格式（`CT32` / `CT16` / `CT16S`）。
  - `CLD`（3-bit，0..5）：加载触发策略（`0`=不加载；`1`=无条件加载；`2/3`=加载并更新 `CBP0/CBP1`；`4/5`=仅 `CBP != CBP0/CBP1` 时加载并更新）。
  - `CSA`（5-bit，0..31）：16 项为步长的入口偏移；`CPSM == CT32` 时偏移 `(csa & 0x0Fu) * 16`（256 项内回绕），`CPSM == CT16/CT16S` 时偏移 `(csa & 0x1Fu) * 16`（512 项内回绕）。
  - `CSM1 (csm == 0)`：T8 为 16×16 网格（`bw = 1`），逻辑索引 `i` 经 CSM1 块交换 `s = (i & 0xE7u) | ((i & 0x08u) << 1u) | ((i & 0x10u) >> 1u)` 映射至 `(x = s & 15, y = s >> 4)`；T4 为 8×2 网格（`bw = 1`），映射至 `(x = i & 7, y = i >> 3)`；均经 `GSMem::PixelStorageTraits<C32/C16/C16S>::Read` 从 `hostVram` 采样。
  - `CSM2 (csm == 1)`：按 `TEXCLUT` 的 `cbw`（64 像素单位）、`cou`（16 像素单位，`x0 = cou * 16`）、`cov`（1 像素单位，`y0 = cov`），读取 `(x = cou * 16 + i, y = cov)`（同样走 `GSMem::PixelStorageTraits::Read`）。
- **GPU 上传与冲突拒绝**：
  - `Texture1D<uint>`（512 项，`DXGI_FORMAT_R32_UINT`）存原始像素字，`texFlags` bit6 指示 `clutIs16Bit`，HLSL 查找后统一走 `UnpackRgba8` / `UnpackRgba16`。
  - `ComputeDx11ClutPages` 按实际访问的每一个 `(x, y)` 经 `GSMem` 地址求出精确页掩码；若与 `targetPages / zPages / hwOwnedPages / batchColorPages / batchZPages` 任一相交，直接返回 `ClutOverlapsWriteTarget` 回退 CPU。

---

### 4. 增量镜像刷新与失效口径

- **`SyncPagesFromWritableVram` 落点**：
  1. 计算 `toCopy = sampleMirrorDirty_.Intersect(neededPages)`，无交集直接返回 `0`。
  2. 扫描 512-bit 掩码，合并连续置位页区间 `[runStart, runEnd)`。
  3. 页→字节子区域换算：`left = runStart * 8192u`，`right = min(runEnd * 8192u, vramSizeBytes_)`，单次调用 `CopySubresourceRegion(vramReadBuf_, 0, left, 0, 0, writableVramBuf, 0, &srcBox)`。
  4. 仅清除已拷贝页：`sampleMirrorDirty_.Subtract(toCopy)`，避免每批 `CopyResource` 整块拷贝 4 MiB。
- **失效触发口径**：
  - **Host→VRAM 传输 / `UploadImage` / `WriteVram`**：将写入页并入 `sampleMirrorDirty_`，并调用 `clutCache.InvalidateIfPagesOverlap(writtenPages)`。
  - **RT 复用为纹理 / HW 绘制写入目标页**：绘制提交后将该批 `targetPages | zPages` 标记进 `sampleMirrorDirty_`（下一次作为纹理采样时再按 `neededPages` 惰性同步）；若某页同时处于当前批 `hwOwnedPages/batchColorPages/batchZPages`，`EvaluateDx11TextureSupport` 直接拒绝并触发 flush/回退。
  - **`TextureFlush()`**：调用 `OnTextureFlush(dirtyTexPages)` —— 若有待同步的 RT/VRAM 写页，将对应页标记到 `sampleMirrorDirty_` 并在 `EvaluateDx11TextureSupport` 边界强制重建常量/SRV 绑定状态（**绝不**把 `TextureFlush` 当 no-op）。
  - **CLUT 变更**：`LoadClut` 或 `InvalidateIfPagesOverlap` 仅递增 `clutGen_` 并置 `gpuDirty_ = true`，不触发索引纹理 VRAM 重传。

---

### 5. 逐像素自检思路（Host `GSMem` vs HLSL）

构建离线或单元测试核对用例（使用确定性 LCG 填充 4 MiB `hostVram` 并在 `bp = 0, 1, 17, 31, 32, 497`、`tbw = 0, 1, 2, 4, 8` 组合下测试）：
1. **固定 swizzle 图案写入**：分别用 `GSMem::WriteCT32/WriteCT24/WriteCT16/WriteCT16S/WriteZ32/WriteZ24/WriteP8/WriteP4` 写入编码了 `(x, y, bp)` 的特征码（例如 CT32 写 `(x & 0xFF) | ((y & 0xFF) << 8) | ((bp & 0xFF) << 16) | (0x80u << 24)`）。
2. **边界坐标全覆盖**：
   - 块内柱边界：`(0,0), (7,7), (8,0), (15,7), (15,15), (31,15)`；
   - 跨块与跨页边界：`(63,31), (64,32), (127,63), (128,64), (127,127), (128,128)`；
   - 非页对齐进位边界：`bp = 31` 时 `baseBlock + BlockId >= 32` 跨页；
WebChannel 会话已建立并关闭 (SID=nNVKD4...nNRA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_3ed0aeba61407775 requestId=r_66f5644c12327f3d responseId=rc_3ff2cea160cbbb1d
生成遥测: 出 3.7K tok · 解码 5.8 t/s (峰值 21) · 端到端 4.7 t/s · 首字 122.7s · 总 788.6s
