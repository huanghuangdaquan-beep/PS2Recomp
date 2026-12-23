# round11 优化方向与静态审计（子代理1，只读源码 + 增量报告）

- 工作区：`C:\Users\nb\Desktop\ps2recomp`；HEAD `0681ef2`；round6–10 工作树改动未提交，沿用不覆盖、不删文件。
- 纪律：结论带 file:line；未实跑项标「待实测」；默认 0 开关 + CPU/精确回退；禁止游戏名、特定地址特化；本报告不改源码。
- 本轮输入：`03_impl/round10_impl_report.md` §9.2/§9.5/§9.8、`02_agx/round10/live/reply_02_02r.md`、`code_q2/`。
- 结论先行：
  1. GL 三组“全帧像素差”的**首要共同嫌疑是 Present 输出 alpha 契约不一致**（CPU 单 CRT 强制 alpha=255，GL 直读 PBO 保留源 alpha），B1 另有非零 FBP 纹理失效/UV 采样嫌疑；B3 红色像素本身字节序正确，不能按“R 落到 B 通道”处理。
  2. MPEG 池当前**不是“零分配”主线**：sws 已缓存，每帧 `rgba` 仍分配；round10 q2 的 sink 重构与当前 `deque<MpegDecodedFrame>` 不匹配，最小可落地顺序应是“池化 AVFrame + 消费点转换”，RAW8 直通仍依赖未实现的 `sceMpegGetPictureRAW8`。
  3. 21.6ms 反馈尖峰**不能归因于 `RecordFrameAndTick` 排序/老化**：计时区间实际包含 16 次 Lookup/RecordHit；重计算仅每 60/300 帧发生，尖峰帧号也不落在边界。优先怀疑 2C4T 抢占/线程等待，但必须用帧内 QPC 与线程 CPU 时间证实。
  4. CT16/CT16S 默认关 DIFF 的直接原因是**线性地址占位与 CPU GSMem swizzle 并存，且准入层未按 C16 开关回退**；最小安全修法是 `PS2X_DX11_SWIZZLE_C16=0` 时拒绝 C16/C16S 并走 CPU，而不是改自检断言。

---

## 1. GL B1/B2、B3、B5/B8、B6：先分“显示 alpha”“纹理地址/缓存”“混合取整”三条线

### 1.1 夹具与最新数字

`dx11_work/03_impl/smoke/gl_b1_b8_selfcheck.cpp`

- `CompareFrames` `:79-118`：已按 `min(width,height)` 与宿主 stride 逐行比较；`w/h=0` 或字节不足返回 `0xFFFFFFFF`（`:86-94`），正常像素差为计数。当前 `round10q47_selfcheck_gl_b1_b8.txt:7,10,12,21,25`：
  - B1_B2：`diff=65536`，`readvram=(0xFFE04020 vs 0xFF112233)`。
  - B3：`diff=65536`，`redPx=0x802828FF`。
  - B6：`diff=98304`（=256×384×4 中逐像素比较计数，不是字节数）。
  - B5_B8：`diff=2500 dstAlpha=0x40 fixR=200 fallback=1`。
  - B7：`f2_fbp=0 f4_fbp=0`（round10 已另做跨源弃槽/阻塞开关，仍需单独闭环）。
- B1 用例：`Test_B1_B2...` `:123-235`；棋盘初始色 `0xFF20E040/0xFFE04020`（`:144`），改 texel(0,0) 为 `0xFF112233`（`:169-170`），两次 Submit 后在 FBP=32、坐标 (33,33) 读回（`:223-231`）。
- B3：`:240-287`；红三角 `(255,40,40,128)`（`:253-266`），蓝点 `0x80FF2020`（`:272-273`），绿三角 `(40,255,40,128)`（`:276`）；读红点 `(160,155)`（`:282-283`）。
- B6：`:292-337`；高 384，首批 TRISTRIP、第二批非零 xyoffset 精灵；`MakePresentReq(...,256,384)` `:332`。
- B5：`:342-404`；背景 alpha 0x80，混合源 alpha 0x40，FIX=0xC0 批次期望 CPU fallback（`:381-390`）；断言 `alphaCheck==0x40 && fixPx&R==200 && cpuFallbackPrims>=1`（`:397-399`）。
- 夹具没有显式 `ClearFramebuffer`（B1/B3/B6 仅 `Submit`，见 `:165-172`、`:267-278`、`:317-329`）；未覆盖区域初始为零。

### 1.2 首要候选：Present 显示 alpha 契约不一致（B1/B3/B6 全帧差）

CPU 单 CRT 显示路径：

- `GSCpuBackend::Present` `gs_cpu_backend.cpp:4370`；`PresentFromLocalMemory` `:4486`。
- 单 CRT 调用 `copySource(..., preserveAlpha=false, ...)`：`:4669`。
- `CopyFrameToHostRgba` 对 CT32 把 alpha 置 255：`:4336`；CT16 按 alpha 位转 `0x80/0`：`:4356`。
- 整帧解码后再次 `normalizePresentationAlpha`：`:4672-4673`；函数体 `:655-663` 把每行第 4 字节全部写成 255（按 `kHostFrameWidth` stride）。
- 双 CRT 合成同样在 `:4654` 归一化。

GL HW Present：

- `GSGlHwBackend::Present` `gs_gl_hw_backend.cpp:1059` 起；路径 A/B/C 在 round10 报告 §9.2 已列（GPU 脏页、host 同步/非 PBO、异步 PBO）。
- PBO 收割 `GSGlVram::TryHarvestPresentReadback` `gs_gl_vram.cpp:1028`；`ReadPixels(... RGBA/UNSIGNED_BYTE)` `:984-985`；帧宽高来自 RT/clamped 几何 `:989-991`。
- GL 后端未发现任何 Present 输出 alpha 归一化（`gs_gl_hw_backend.cpp` 中 alpha 仅用于清屏 `:1306-1317` 与混合 uniform `:830-832`）。
- RT 是 `RGBA8` 纹理（`gs_gl_vram.cpp:489-491`），清屏 alpha 对 CT32 确实为 1（`gs_gl_hw_backend.cpp:1316-1317`）；但夹具未 Clear 时，未覆盖区域保留纹理初值，且绘制 alpha 0x80 不会变成 CPU 显示路径的 0xFF。

**推断（待实测证实）**：B3 日志 `FIRSTDIFF (0,0) CPU=(00,00,00,FF) GL=(00,00,00,00)`（round10 §9.2）与 CPU Present alpha 归一化完全吻合；B6 `98304` 为全 256×384 像素计数，也符合“所有像素 alpha 通道不一致”的规模。B1 还可能叠加 RGB/纹理问题，不能只修 alpha 就宣布通过。

**最小生产落点（默认行为按显示契约，非改断言）**：

1. 在 GL 输出帧（路径 C 收割成功、或路径 B 经 host 解码后）按 `GSPresentationRequest`/PMODE 的单 CRT 显示口径做与 CPU 相同的 alpha 处理；CT32 显示缓冲可在最终 `PresentationFrame.pixels` 上把 A=255（仅 Present 副本，**不回写 host VRAM、不影响 `ReadVram` 的 0x40 断言**）。
2. 更稳妥是复用 CPU 的 `CopyFrameToHostRgba`/`normalizePresentationAlpha` 语义：GL 先保证目标页回读/host 同步，再走同一显示转换函数；避免在 PBO 紧矩形上用错误 stride 写。注意 CPU 归一化使用 `kHostFrameWidth=640` stride，而 GL 紧矩形 stride=width；应按 GL 帧自身 `width` 处理，不能照搬 640 行步长。
3. 若产品语义要求保留窗口 alpha，则应显式在请求/PMODE 增加 preserve-alpha 开关并由夹具传入；当前 `MakePresentReq` `:48-58` 未传 alpha 保留意图，CPU 实际行为是不保留，因此默认对齐 CPU 风险最低。该判断需 agx 确认（见 Q1）。

### 1.3 B1 额外候选：非零 FBP 纹理/页同步与采样坐标

即使 alpha 对齐，B1 的 RGB 读回仍有独立疑点：

- 初始棋盘是对 `texBp=64` 块号的直接 `WriteVram`（`:138-147`），FBP=32 页（`fbp*32=1024` 块）绘制（`:150-155`）。
- 第二次只改写纹理 (0,0)（`:169-170`），随后 Submit 两次（`:171-172`）；读回点是输出 FBP `(33,33)`（`:229-230`）。
- `GSGlHwBackend::WriteVram` 会把精确像素页转成 `ComputeGsPagesForRect`、必要时 `PullGpuPagesToHost`，再写 CPU host 并 `MarkHostDirtyPages`、递增 `vramWriteEpoch_`：`gs_gl_hw_backend.cpp:1398-1431`。
- 纹理上传 epoch/页集：`gs_gl_vram.cpp:737-760` 与 `:795-820`（`requiredEpoch=MaxPageWriteEpoch`、`uploadedEpoch`）；CLUT 单独 `UpdateClut` `:429-439`、上传 `:772-779`。
- RT 写回编码使用 `baseBlocks=rt.key.fbp*32` 与 GSMem `WriteCT32`：`EncodeRgba8RectToHostVram` `:1445-1491`（关键 `:1452-1454`、`:1468-1471`）；`ReadVram` 走 `PullGpuPagesToHost` 后由 CPU 解码：`gs_gl_hw_backend.cpp:1351-1382`。
- GL 的 CT32 纹理采样在 FBO/纹理页重叠时会先 resolve：`gs_gl_vram.cpp:657-670`、`:931-948`。

候选排序：

1. **采样缓存未按页 epoch 失效**：第二次 WriteVram 后，纹理上传 epoch 或 RT→纹理 overlap resolve 未覆盖 tbp=64 页；表现为仍读到旧棋盘色 `0xFFE04020`（`:144`）。需打印 `hostWriteEpoch_`、`texFlushEpoch_`、纹理 `uploadedEpoch`、`PullGpuPagesToHost` 命中页。
2. **UV/ST/FST 半像素或整数纹素映射**：夹具用 16×16 纹理、UV 0→256 与 `fst=true`（`:155-163`），CPU/GL 对边纹素插值、clamp、偏移可能差 1 个 texel；但当前预期是特定 texel 更新，若坐标落在边界，需对比两侧 UV 到 texel 的整数化。
3. **非零 FBP 的 RT 脏矩形/页几何**：`MarkRtDirtyRect` 把坐标 clamp 到 `rt.width/height`（`gs_gl_vram.cpp:388-419`），FBP 页基址 `fbp*32`；若 RT 实际宽高或 page geom 对 fbw=4 的行跨度计算错误，回读坐标会偏。`gs_gl_vram.cpp:448-449` 宽=`max(64,fbw*64)=256`、高按 `minHeight` 32 对齐到 1024；B1/B3 为 256，B6 为 384→416。
4. **GL FBO 原点/行翻转**：`ReadPixels(x,y,w,h)` 未做 y 翻转（`:1245-1247`），而 `EncodeRgba8RectToHostVram` 按 PS2 顶左坐标写（`:1455-1461`）。简单对称用例可能掩盖；但 B1 非均匀棋盘与局部改写更易暴露。需用“整帧唯一标记色 + y 翻转探针”验证。

B3 红色通道误判要纠正：`0x802828FF` 小端字节序是 R=0xFF、G=0x28、B=0x28、A=0x80（夹具顶点色 `:259`），**R 并未落到 B**。B3 更像是：

- 未覆盖背景 alpha 契约（`:271-273` 蓝点之外的全帧 alpha）；
- 或蓝点 host 局部上传/绿三角前的 `SyncHostDirtyToRenderTarget` 页选择问题：`gs_gl_vram.cpp:1149-1210`，其中 CT32 按 8KB 页 `x0/y0/pageWidthPx/pageHeightPx` 上传（`:1174-1205`），`hostNewer_` 在 `:1209` 清除；
- 或第二次 GPU 绘制前 RT/host 同步顺序（`gs_gl_hw_backend.cpp:1099-1114` Path B、`gs_gl_vram.cpp:1212-1288` resolve）。

### 1.4 B6：动态 RT 高度扩容不是唯一嫌疑

- 首批高度 81→申请 `minHeight` 经 scissor y1+1 计算（`gs_gl_hw_backend.cpp:1236-1239`）；`AcquireRenderTarget` 对齐 32（`gs_gl_vram.cpp:441-449`）。
- 扩容前先 `ResolveRenderTargetToHost(existing)`、销毁旧纹理再重建（`:457-465`）。
- 新 RT 的 host 页回填依赖 `SyncHostDirtyToRenderTarget`（`:1149-1210`）；若 resolve 只写脏矩形但 `hostNewer_`/页集合与新高度页几何不完全一致，扩容区域或旧内容可能缺失。
- 但日志是全帧 98304 差异，且夹具未 Clear，alpha 不一致同样可造成全像素计数；应先做 alpha 归一化/通道分解，再判断是否存在几何丢失。

### 1.5 B5/B8：能力已确认，剩余是混合整数公式/双源 alpha parity

- HD4400 探针已在 round10 实跑：`MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)=1 dualSource=1`（`gs_gl_shaders.cpp:379-381`；round10 日志 §9.2）。默认 env `PS2X_GL_DUAL_SRC_BLEND=false`（`gs_gl_config.cpp:129`），夹具在 `:347` 显式置 true。
- 状态映射：`gs_gl_state.cpp:397` `MapGsAlphaBlend(..., enableDualSourceBlend)`；双源因子 `:159-160`；写 Alpha 且未开双源的保守回退 `:407`。
- CPU 精确整数公式：
  - 标量：`gs_cpu_backend.cpp:2743-2748`，`cAlpha` 取源/目的/FIX，`(A-B)*cAlpha >> 7`，再 `+D`。
  - SIMD：`:2906-2912`，同样是 `vshrq_n_s32(...,7)`（算术右移/向下取整）。
  - 目的 Alpha 在仅写 RGB 时保留：`:2758-2772`、`:2963-3020`；`preserveDestinationAlpha = writeRgb && !writeAlpha && CT32`（`:2969`）。
- DX M1 着色器当前是截断除法：`gs_uav_ps.hlsl:312-324`，`(ca-cb)*cf/128`；对**负差值**，C 整数除法向零截断，而 CPU 算术 `>>7` 向下取整，负奇数倍 alpha 时可能差 1。该差异在混合重叠边缘可形成大量 1-LSB 像素；round10 报告的“UNORM8 ±1 LSB 量化”与该机理一致，但还需排除 GL 固定管线浮点 blend、FIX alpha 缩放、目的 alpha 写掩码/双源 `Src1Alpha` 语义。
- B5 断言本身只校验目的 alpha、红色通道与至少一次 CPU fallback（`:397-399`）；`fallback=1` 主要对应 FIX=0xC0 批次（`:381-390`）。`diff=2500` 是其他批次的 RGB/alpha 差异计数，不能仅归因于 FIX>128 回退。

**最小安全方案（建议二选一，需 agx 拍板）**：

- 方案 A（推荐先落地，默认关、可回退）：GL 对“非精确整数 parity”的 ABE 组合（FIX 常量 alpha、负差值/反向减法、双源或目的 alpha 保留相关状态）继续 CPU 精确路径；在 GL eval/提交前拒绝并增加 `cpuFallbackPrims` 计数。这样不改断言、不引入浮点精度赌博，且 B5 本来就要求 fallback 计数 ≥1。
- 方案 B（性能优先，后置）：实现与 CPU 完全同序的整数混合：先做 `(src-dst)*alpha` 有符号乘法，再算术右移 7，最后 clamp；并单独验证 CT32 目的 alpha 保留、FIX=0x80/0xC0、双源 `SRC1` 因子。DX/GL 两套都要补逐像素 A/B；未闭环前保持默认 0。
- 不建议通过放宽 `CompareFrames` 容差让 2500 差异“PASS”：任务明确要求不改断言凑数；若最终决定允许 1-LSB，必须有 agx 书面口径与 PS2 硬件/CPU 对照证据，并把容差限制在混合边缘。

### 1.6 B7 仍需独立修的点

- 跨 FBP 时 `TryHarvestPresentReadback` 因 `slot.sourceFbp != requestFbp` 弃槽：`gs_gl_vram.cpp:1052-1058`；槽初值 `0xFFFFFFFF`（`gs_gl_vram.h:247-256`）。
- 阻塞收割与跨源同步：`gs_gl_hw_backend.cpp:1139-1155`；round10 新增 `PS2X_GL_PBO_CROSS_SOURCE_SYNC`（`gs_gl_config.cpp`，默认 0）仍未让 f2/f4 sourceFbp=16/0，需实测 `PS2X_GL_PBO_CROSS_SOURCE_SYNC=1` 与 `PS2X_GL_PBO_NONBLOCK=0` 组合。
- 若生产口径要求“PBO 槽记录当前 RT fbp，即使跨源也能在本帧收割”，应在提交/`AcquireRenderTarget` 时把 fbp 写入当前槽，并区分“旧 fbp 帧”与“新 fbp 帧”；不能简单忽略 sourceFbp 校验，否则可能把旧 RT 像素当新 FBP 输出。

### 1.7 GL 回归约束

修复后至少跑：`gl3`、`gl1`、`gl2`、`gl_hw`、`gs_compare`、`cpu_present`、`dx11_compare`、`gl_b1_b8`。已知 `round10_reg_gl_selfcheck_hw.txt` 中 case1/case2 PASS、PBO waits=1，说明常规单 FBP 路径未整体损坏；B1/B3/B6 应优先用“alpha 通道分解 + 逐页/fbp 日志”缩小范围，而不是直接重写 GL 后端。

---

## 2. FFmpeg MPEG：池化的真实接入边界、最小分步与逐像素自检

### 2.1 当前主线与 round10 q2 补丁差异

`Kernel/Stubs/MPEG.cpp`：

- `MpegDecodedFrame{width,height,repeatPict,pts90k,dts90k,rgba}` `:28-35`。
- 真实 FFmpeg 解码器 `MpegFfmpegDecoder`：`feed` `:74`、`flush` `:160`、`reset` `:200`；`receiveFrames` `:335`；`convertFrame` `:365`。
- 已有 sws 缓存：`m_swsCtx/m_swsWidth/m_swsHeight/m_swsFormat` `:437-442`；重建条件与 `sws_getContext` 在 `:375-403`，`sws_scale` 在 `:418-421`；输出 `decoded.rgba`（`resize` 见 `:367-371` 附近），PTS 写入 `:409-412`。
- 消费/写回：`sceMpegGetPicture` `:2283`；等待/递归重入 `:2303-2357`；FRAME 日志 `:2375`；`writeDecodedFrameToGuest` 调用约 `:2411`；`sceMpegGetPictureRAW8` 仍是 TODO `:2421-2428`，RAW8xy 同为 TODO `:2426-2428`。
- 队列生命周期：clear `:1086`、Flush `:1852`、ClearRefBuff `:1950`、Delete `:2065`、Reset `:2502`（行号沿 round9/10 报告，若工作树微调以编译器错误/符号搜索为准）。
- 当前 `MPEG.cpp` 未 include `ps2_mpeg_frame_pool.h`，无 `PS2X_MPEG_ZERO_COPY` 引用（本轮 grep 为空）。

池接口 `include/runtime/ps2_mpeg_frame_pool.h`：

- `MpegZeroCopyPipeline` `:26-85`；容量 4 `:29`；`enabled/resetQueue/isEmpty/isFull` `:38-45`；`pushDecodedFrame(AVFrame*,pts,dts)` `:49`；`peekFront` `:52`；`extractFrontRaw8` `:56-58`；`convertFrontToRgba32(dst,stride,w,h,fixedAlpha=0x80)` `:61-62`；`popFront` `:65`；`perfSample` `:67`。
- 实现 `src/lib/ps2_mpeg_frame_pool.cpp` 已在 CMake 显式列出（`CMakeLists.txt:387`）。
- round10 agx q2 给出的是 `MpegDecodeSink`/`frameOrder` 新结构与约 49KB 函数级补丁（`code_q2/patches/q_01..q_05`），但当前 HEAD 仍是 `std::deque<MpegDecodedFrame>` 与 `feed(...,frames)` 签名；**不能机械整包 apply**，否则大概率产生签名/队列语义冲突。

### 2.2 最小可落子集（默认关，失败回退旧路径）

阶段 0：**等价性与埋点，不改解码顺序**

- 增加离线/可注入自检：对同一合成 YUV420P（建议覆盖 16×16、17×17、非 16 对齐宽高、边界 alpha、PTS/DTS 透传）分别走：
  1. 旧 `sws_scale`→`MpegDecodedFrame.rgba`；
  2. 池 `convertFrontToRgba32`；
  3. 若启用 RAW8，再比较宏块打包字节（当前 RAW8 主路径未实现，本阶段可不做）。
- 逐像素比较 RGBA、stride、PTS/DTS、repeatPict、宽高；输出帧数、sws 重建次数、分配/拷贝次数（若可观测）。没有真实 FFmpeg 运行环境时，标记“待实测”，不得声称已 PASS。

阶段 1：**仅池化解码帧的生命周期，不改变消费者**

- 在 `MpegFfmpegDecoder` 内增加 `std::unique_ptr<MpegZeroCopyPipeline> m_pool`（仅 `PS2X_MPEG_ZERO_COPY=1` 且 `probe.hasCoreVideo()` 时创建；配置键已由 `ps2_ffmpeg_config.cpp` 解析，`mpegZeroCopy` 默认 false）。
- `receiveFrames` 中：
  - 旧路径：`convertFrame(frames)` 完全保留；
  - 新路径：`av_frame_move_ref` 到池槽（`pushDecodedFrame`），保留 PTS/DTS；池满/格式不支持/`push` 失败时，立即用当前 `m_frame` 走旧 `convertFrame` 并增加 `legacyFallback`，不丢帧、不改变顺序。
- 但因为现有 `frames` 是 RGBA deque，若消费者仍立即需要 RGBA，就不能在 `receiveFrames` 直接 pop。最小做法是新增“元数据 + 池句柄”的帧记录，或保留一个轻量 `MpegDecodedFrame` 头（width/height/pts/repeat、`rgba` 为空），在 `sceMpegGetPicture` 真正取帧时调用 `convertFrontToRgba32` 写入现有 Guest 目标缓冲区。注意 Guest 写回函数当前接收的是连续 RGBA/宏块数据，需核对 `writeDecodedFrameToGuest` 的 stride 与目标缓冲区容量；不匹配时回退旧路径。
- `popFront` 必须在 Guest 消费完成且该帧不再被引用后调用；若 `writeDecodedFrameToGuest` 是同步拷贝（当前报告显示是逐像素/块写 Guest），可在其返回后 pop。若存在异步 DMA/延迟引用，需要引用计数或在 `ClearRefBuff/Reset/Delete/Flush` 时统一 `resetQueue`，不能提前 unref。

阶段 2：**Flush/Reset/Clear/Delete 生命周期**

- `flush`（`:160`）成功后、`reset`（`:200`）与 `sceMpegReset`、`sceMpegDelete`、`sceMpegClearRefBuff` 等清队列点调用 `resetQueue()`；但要保留“尚未被 Guest 消费的帧”的 PS2 ref-buffer 背压语义，`resetQueue` 只在协议允许丢弃/重置时使用。
- 性能计数对齐 agx 建议字段：`zcQueued/poolPush/poolPop/convFallback/legacyFallback/swsRebuild`；默认关时无日志、无分配（引擎配置解析已有 env，运行时探针 `PS2X_FFMPEG_FORCE_MISSING_DLL` 可验证缺库自动关）。

阶段 3（后置，不阻塞本期）：**RAW8 直通与音频**

- `extractFrontRaw8` 只有在 `sceMpegGetPictureRAW8`/`RAW8xy` 真正实现后才有主消费者；当前两个入口是 TODO（`:2421-2428`）。不要把它描述成已接通的零拷贝收益。
- 音频 `swresample` 真实重采样仍需在 `submit` 或宿主拉取点按采样率/声道转换；`ps2_audio_resampler.h:23-36` 与 round10 q2 已给出 A/B 框架。本轮不展开为 MPEG 阻塞项。
- `CopyFfmpegDlls.cmake` 的 `source_dir/dest_dir` 与权威 `FFMPEG_BIN_DIR/OUTPUT_DIR` 差异仍按 round9/10 结论处理：只做变量兼容，不直接改 POST_BUILD 拷贝语义。

---

## 3. 反馈引擎 21.6ms 尖峰：代码开销嫌疑不足，先做归因实验

### 3.1 计时边界与热路径

`src/lib/recomp_feedback.cpp`

- 配置默认全关：`PS2X_FEEDBACK_ENABLE/PROMOTION/ADAPTIVE/...` 均 false（`:106-110`）；阈值默认值在 `:112-138`（window 60、decay 300、maxOverhead 200µs、hot 256 hits/500k cycles 等）。
- 运行时初始化：`ps2_runtime.cpp:1703-1732`；总开关关时不创建引擎、EE/VU 指针置空（`:1706-1712`）；开启时 `Initialize(..., builder=nullptr)`（`:1714-1720`）。
- `Initialize` 中后台线程还要求 `enableHotPromotion && builder_`（`recomp_feedback.cpp:179-196`）；真实 Runtime 当前 builder 为 null，因此即使 promotion env 开，也不会启动 worker。
- `RecordFrameAndTick` `:269-358`：
  - 关闭立即返回，零 QPC/零写缓冲（`:271-272`）；
  - 每帧只做环形缓冲写入和计数（`:274-283`）；
  - `CommitReadyPromotionsOnMainThread` 每帧调用，但真实运行时无 builder/队列提升，commit 应接近 no-op；
  - 每 300 帧 `applyAgingDecay`（`:292-296`），全表 4096 项（`:523-539`，容量 `kHotTableCapacity=4096`，`recomp_feedback.h:289-290`）；
  - 每 60 帧聚合：拷贝最多 60 个 float、`std::sort`（`:303-323`），随后 `evaluateHotCandidates` 与 `evaluateAdaptivePolicy`（`:341-348`）。
- `evaluateHotCandidates` 最坏扫描 4096，但每批最多 `maxWorkerBatchPerTick=4` 个分发（`:543-578`）；`evaluateAdaptivePolicy` 另在 `:1067`，其复杂度需实现阶段补逐函数 QPC（本轮未逐行展开，标“待实测”）。
- 热点记录 `RecordBlockHit` `:425-447`：固定开放寻址表、无堆分配、无锁（原子仅在查询/epoch/发布处）；`RecordBlockFallback` `:449-492` 最坏探测 16 次；`LookupPromoted` `:494-519` 同样最多 16 次。

### 3.2 对“21649.60µs 全落在 tick”的修正

长 trace 计时 `smoke/recomp_feedback_profiling_long.cpp`：

- 循环在 `:167` 开始，`t0` 位于所有 Lookup/Record 之前（`:169`）；
- 每块 8 次 `LookupPromoted + RecordBlockHit`，另有冷块/退化 churn（`:171-200`）；
- 然后构造 telemetry、`RecordFrameAndTick`（`:203-217`）；
- `tTick` 在 `:218`，`t1` 在 `CommitReady...` 后 `:219-220`；
- `FrameRec.tickUs` 记录的是 `tTick-t0`（`:224-226`），**包含块查询/记录，不只引擎聚合**。

round10 报告的 top10 帧号（#28604、#31017、#22244、#08820 等）与 60/300 边界并不全部重合：例如 28604 mod60=44、mod300=104；31017 mod60=57。因而“每 60/300 帧排序或老化”不能解释这些尖峰。无 committed、无退化帧、`commit_us` 很小（round10 §9.8.1）也削弱了提升提交/后台 builder 假设。

在 2C4T 目标机上，更可能的是：

1. 主线程被 OS 调度抢占、定时器/线程切换、GS/EE/VU/音频等线程争用（wall-clock 增大但线程 CPU 时间未必增加）；
2. 合成 harness 自身在帧循环外的日志/容器/`std::set` 或首次缺页/堆分配（当前帧内未见明显分配，但 `frameRecs.reserve` 后 push 不分配；仍需分段证实）；
3. 若开启 worker（合成 trace 明确 `enableHotPromotion=true` 且提供 fake builder，`recomp_feedback_profiling_long.cpp:113-145`），后台线程唤醒/优先级或锁竞争；worker 已设 `THREAD_PRIORITY_BELOW_NORMAL`（`recomp_feedback.cpp:597-602`），但低优先级不保证不影响主线程的调度延迟。

### 3.3 隔离复测方案（建议子代理2 实现，默认关诊断）

- 分段 QPC（均在同一主线程，避免只测总墙钟）：
  - `LookupPromoted` 合计；
  - `RecordBlockHit/Fallback` 合计；
  - `RecordFrameAndTick` 内部再分 ring write、commit、aging、window sort、hot eval、adaptive eval；
  - 帧内其他模拟/渲染工作（若接入真实 runtime）。
- 同时记录线程 CPU 时间（`GetThreadTimes` 或等价）与墙钟：若 wall 很大而 kernel/user CPU 增量接近 0，指向抢占/等待；若 CPU 同步增长，才是真实代码开销。
- 变量矩阵（每格至少 3 次、36000 帧）：
  1. 单线程/无 GS 渲染/无音频（headless）；
  2. 主线程绑一个逻辑核（`SetThreadAffinityMask`，仅诊断脚本，不改产品默认）与不绑核；
  3. `PS2X_FEEDBACK_ENABLE=1` 但 `PROMOTION=0/ADAPTIVE=0`；再分别开 promotion、adaptive；
  4. 合成 trace 与真实 trace（无游戏名/地址特化，只使用通用帧遥测和块命中）；
  5. 关闭 worker、降低/提高 `windowFrames/decayWindowFrames`，验证排序/扫描复杂度敏感性。
- 统计 min/median/p95/p99/max、>1ms、>5ms、>20ms 帧数与帧号；报告 avg 不能替代 p99/max。
- 验收建议（需 agx 确认阈值）：
  - 纯引擎在 headless、绑核、无 worker 的稳定运行中，p99 建议 ≤200µs、max ≤2ms（沿用 round9 目标）；
  - 真实多线程负载下，帧预算内额外开销 p95 不超过约定预算（当前 round10 用 `<200µs/帧`，但 max 21.6ms 未达标），worker CPU ≤ 一核 10%，缓存 ≤2MB，收敛帧数稳定且双跑哈希一致；
  - 若尖峰只在系统抢占/真实 GS 负载下出现，应通过线程优先级/亲和性/帧预算调度解决，而不是误改反馈算法。
- 默认开结论：**当前证据不足以让 `PS2X_FEEDBACK_ENABLE/PROMOTION/ADAPTIVE` 默认开**。真实 runtime 的 JIT builder 仍为空（`ps2_runtime.cpp:1719-1720`），S2/S3 分派与 VU native 尚未闭环；建议继续保持默认 0，待隔离复测、真实 trace、Q3 四项接线的真机占用全部达标后再评估。

---

## 4. CT16/CT16S 默认关 DIFF：线性占位与 CPU swizzle 不一致，最小回退而非改断言

### 4.1 精确机理

CPU/GSMem：

- C16/C16S 块表与列表：`ps2_gs_memory.cpp:61-73`；初始化 `:211-212`。
- 写：`WriteCT16/WriteCT16S` `:459-466`；读：`ReadCT16/ReadCT16S` `:528-535`。

DX11 着色器：

- `AddrColorBufferBytes` 对 CT16/CT16S 按 `FLAG_SWIZZLE_C16` 分派 `AddrC16Swizzle/AddrC16SSwizzle`，否则 `AddrLinearBytes(...,2)`：`shaders/gs_uav_common.hlsl:364-380`。
- 16 位 RMW：`ReadVram16` `:357-362`、`WriteVram16Atomic` `:394-402`；PS 中按 2 字节读取/打包/原子写回：`gs_uav_ps.hlsl:304-331`。
- 标志位 bit9 由 `enableSwizzleC16` 生成：`gs_dx11_backend.cpp:258`、`:1186`；CB 填充参数 `:226`、`:1369-1370`、`:1405`；VRAM 同步开关 `SetSwizzleFlags` `:340`。
- VRAM host 侧同样：CT32/CT24 始终走 GSMem；CT16/CT16S 仅 `enableSwizzleC16_` 为真时走 `TargetPixelOffset`，否则线性占位：`gs_dx11_vram.cpp:688-709`。

配置：

- `PS2X_DX11_SWIZZLE_C16` 默认 false：`gs_dx11_config.cpp:157`。

准入：

- `IsSupportedFbPsm` 把 CT16/CT16S 视为支持：`gs_dx11_eval.cpp:28-30`、`:42`。
- `EffectiveFbMask` 对 C16 用 `0x80F8F8F8`，G 用例 fbmsk=`0x00070707` 被掩为 0：`gs_dx11_eval.cpp:67-70`；因此不会触发 `FbMskNonzero`（`gs_dx11_eval.cpp:226`）。
- eval 目前没有“CT16/CT16S 且 C16 swizzle 关闭则回退”的门。`GSDx11EvalContext` 也没有 `enableSwizzleC16` 字段（`gs_dx11_eval.h:92-124`）；`PrepareEvalContext` 只透传了 mirror/nonIndexed/Z32 等（`gs_dx11_backend.cpp:455-490`）。
- 自检 G/H：`dx11_compare_selfcheck.cpp:352-368`；G 用 fbmsk `0x00070707`，H 用 CT16S；读取与比较使用 `GSMem::ReadCT16/ReadCT16S`（`:44-55`）、掩码 `:58-63`；主流程 CPU/DX 同 initial VRAM、Submit、Flush、Present、Snapshot/ReadVram（`:165-209`）。

### 4.2 为什么默认关下会出现 1154/1198

- CPU 后端始终按 GSMem C16/C16S 块布局写入和读取；DX UAV 在开关关时按线性地址写，host snapshot/ReadVram 又按 GSMem 解码，坐标映射整体错位。纯色三角形只在部分扫描线/块边界产生差异，因此表现为 G `colorDiff=1154`、H `edgeDiff=1198`（round10 报告 §9.8.2；最新回归日志 `round10_reg_dx11_compare_selfcheck.txt` 尾部 H=1168，数值随用例/编译器轻微变化，以本轮实跑为准）。
- 这不是自检“预期错误”或编译器随机优化；自检的 GSMem oracle 是对的，问题是 GPU 路径在该开关组合下没有等价地址实现，却被准入接受。

### 4.3 最小修复与回归影响

推荐：**默认关时显式 CPU 回退，而不是把线性地址伪装成正确实现。**

1. `GSDx11EvalContext` 增加 `bool enableSwizzleC16=false;`（`gs_dx11_eval.h:92-124`）。
2. `PrepareEvalContext` 赋值 `ctx.enableSwizzleC16 = config_.enableSwizzleC16;`（`gs_dx11_backend.cpp:464-469` 附近）。
3. 在 `hwEvaluate` 的 PSM/fbmsk 检查附近增加：
   - 若 `psm==CT16||psm==CT16S` 且 `!ctx.enableSwizzleC16`，返回新原因（如 `C16SwizzleDisabled`）；
   - 若未来 C16 开关打开但仍有未闭合的 alpha/原子写/fbmsk 子条件，应继续按已有 `FbMskNonzero/AbeUnsupported` 等原因拒绝，而不是一并放行。
4. 新增 enum 项并更新 `RejectReasonName`：`gs_dx11_eval.h:48-79`、`gs_dx11_eval.cpp:89` 起的名字表；注意 reason 是 `uint8_t`，当前值数量仍远小于 255。
5. 回退计数/日志会变化：G/H 从 GPU accepted 变为 CPU fallback（或被现有 fallback 机制记为非 accepted），`dx11_compare` 的 diff 应降为 0；`gpuAccepted` 总数下降。自检当前只打印总和、不把 accepted 数作为 PASS 硬断言（`dx11_compare_selfcheck.cpp:396-404`），但任何外部 golden/CI 基线若记录了旧 accepted 数，需要同步更新并在报告中说明“默认关正确性优先于 GPU 覆盖率”。

打开 `PS2X_DX11_SWIZZLE_C16=1` 后的遗留风险（不在“默认关清零”范围内，但要记录）：

- C16S 的 16 位原子 RMW、半字 alpha/颜色打包、目的 alpha 保留与 CPU `preserveDestinationAlpha` 语义仍需逐像素验证；
- fbmsk 对 C16 的有效位掩码 `0x80F8F8F8`（`gs_dx11_eval.cpp:70`）与硬件写掩码/原子 clear mask 的一致性；
- `gs_dx11_vram.cpp:688-709` 的 host offset 与 HLSL `AddrC16Swizzle/AddrC16SSwizzle` 必须用同一组块/列 LUT；
- 若开关开后仍有 diff，不能通过关开关或容差掩盖，应继续定位。

### 4.4 与 R6-D2 非索引纹理的边界

R6-D2 的 `gs_dx11_non_indexed_tex` 解决的是**纹理采样/解码槽**（CT32 等非索引格式），本项是**颜色帧缓冲写入地址与写回**；二者可能同时作用于 CT16 采样+CT16 渲染，但不能用纹理镜像开关替代 C16 framebuffer 门控。

---

## 5. 建议的实施顺序与验收（供子代理2）

1. **GL 显示 alpha 契约 + 逐通道日志**：先让 B1/B3/B6 的未覆盖像素 alpha 与 CPU Present 对齐；只改最终显示副本，不动 ReadVram。若 RGB 仍差，再分别查 B1 纹理 epoch/UV、B3 host 页上传、B6 RT 扩容/页几何。
2. **CT16 默认关回退门**：改动小、风险低，可独立合入并跑 `dx11_compare`、`gs_compare`、`cpu_present`。
3. **B5 混合精确性**：短期对未闭合 ABE/FIX/双源组合 CPU fallback；长期整数公式 A/B。HD4400 能力已证明，默认仍关。
4. **MPEG 阶段 0/1**：先等价自检与池生命周期，再接 Guest 写回；RAW8 不作为本期收益。
5. **反馈归因**：先加帧内 QPC/线程 CPU 与隔离矩阵；未证伪调度抢占前，不扩大引擎默认开范围。
6. 每阶段默认开关 0、独立提交/日志、逐阶段编译；回归至少包含 `vu_headless`、`ee_table`、`recomp_feedback_selfcheck`、`gl3/gl1/gl2/gl_hw/gs_compare/cpu_present/dx11_compare/gl_b1_b8`。
