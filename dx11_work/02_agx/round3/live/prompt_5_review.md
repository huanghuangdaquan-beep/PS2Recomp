# 二轮代码审查请求（commit 2b2814b，对照本地独立审查报告复核）

## 背景
- 仓库：PS2 重编译运行时，分支 feat/dx11-gs-backend，基线 HEAD ad1f68c；被审提交 2b2814b（19 文件，+1935/−42）。
- GS 光栅接口：`ps2xRuntime/include/runtime/gs/gs_backend.h`（16 个纯虚）。
- 本轮变更：① 新增 OpenGL GS 后端（默认 OFF，失败回退 GSCpuBackend）；② 修 DX11 后端 6 项根因；③ 纯 CPU 上传减少拷贝；④ 修 VIF1 DMA 卡死根因。
- 硬约束：不得删除既有实现；新行为全部 env/开关接入，默认值保守；旧代码原文保留。
- 目标硬件：Intel Core i3-4170（Haswell 2C4T 3.70GHz）+ HD4400 核显（GL 4.3，驱动 20.19.15.4531）+ 12GB DDR3-1333 UMA（约 20.8GB/s，无独显）；性能取舍以此为准。
- 通用性：后端与优化必须游戏无关、通用；禁止按游戏名/特定地址/特定图元序列写死捷径；保留能力探测与回退 CPU 路径。

## 本地独立审查已给出的结论（请你逐条复核：确认 / 反驳并给证据 / 补充遗漏；不要默认认同）

### P0（必须修）
1. **P0-1 GL GPU 图元不回写 host VRAM，Present 取 CPU 帧 → GPU 图元丢失**：`src/lib/gs/gl/gs_gl_backend.cpp` Submit 放行后只 AppendQuad，未 `cpu_->Submit`；FlushPendingGl 画到默认帧缓冲，无 FBO 纹理 / glReadPixels / PBO 回写；Present 直接 cpu_->Present。修法候选：FBO 离屏纹理读回，或 imageStore 直写 host 映射 buffer；闭环前双画兜底。
2. **P0-2 DX11 合批 TRIANGLESTRIP 跨图元跨接三角形**：准入只收 vertexCount==3 的 TRIANGLE/TRISTRIP/TRIFAN；打包每图元 4 槽（第 4 槽复制第 3 顶点）；合批路径仍绑 TRIANGLESTRIP，跨图元边界不产生退化连接，杂散跨接三角形落在重叠区。修法：改 TRIANGLELIST 按 3 顶点展开（或索引缓冲），或边界插退化连接点；合批与 legacy 路径顶点槽数/拓扑口径统一。
3. **P0-3 UAV 软路径合批未做 bbox 冲突拆批**：FlushPending 分组只比状态签名，无相邻 bbox 相交判断；HW_RT 才由 ROP/Early-Z 保序，UAV 软路径必须保留冲突拆批；同 Draw 内重叠图元写序不保证。修法：相邻 bbox 相交即拆批，保序合批留到 HW_RT。

### P1（功能缺口 / 口径风险）
4. **P1-1 纹理采样根因未修**：t0/t1 SRV 恒空，CLUT 未上传；PS 采样代码在位但无资源绑定；tme 图元继续回退 CPU。最小闭环：只读 StructuredBuffer SRV 镜像 + flush 前 CopyResource/双缓冲轮换；PS 改 StructuredBuffer<uint> 按 swizzle/线性地址读纹素；CLUT 256×1 单独上传；CT32/CT24/CT16/T8/T4 逐像素对比后再开门。缺口：tfx/tcc/texa(ta0/ta1)/线性过滤档位口径待与 CPU 核对。
5. **P1-2 混合门默认关**：abe 一律回退；mapBlend/双源映射既有；放开前需验双源混合、alpha>128、INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；禁止一刀切放混合。
6. **P1-3 合批状态签名不完备**：已入键 fbp/fbw/psm/zbp/zpsm/tex0(tbp0/tbw/psm/tw/th/csa)/tex1.mmin/alpha/prim/scissor/ztst/zmask/ate/atst/afail；缺 `frame.fbmsk`、tex0.tfx/tcc、CLUT 族 cbp/cpsm/cou/cld/csm、clamp(wms/wmt/minu/maxu/minv/maxv)、texa.ta0/ta1、date/pabe/fba/dthe/fge/aa1/scanmsk。当前这些在准入层被拒而掩盖，将来放宽准入门未同步扩签名会误并批。签名与 CB 打包应共用字段表。
7. **P1-4 合批开关接线不一致**：enableBatching 默认 false，每来一个图元先排空 pending_，队列恒为 1，默认仍一图元一 Draw；sameStateBatching 默认 true 但不累积。需明确层级并实测 avgBatch / Draw 数。
8. **P1-5 Present 回拷是脏页子集而非显示区域子集**：有写入时按 GPU 脏页集逐页 CopySubresourceRegion，未与显示矩形（fbp/fbw/psm + display1/display2）求交；Map(READ,0) 阻塞同步，无 PBO/Fence 异步收割；帧墙时间戳口径需在收割之后。
9. **P1-6 脏页公式沿用线性占位地址，未走 PS2 块 swizzle**：行内像素字节不连续；线性行区间是保守上界还是漏标取决于 swizzle 落点；漏标脏页=回拷缺块=画面错。需对照 GSCpuBackend swizzle 地址逐块求页交集，Z 页同理。
10. **P1-7 GL MakeCurrent/ReleaseCurrent 无线程互斥**：WGL 上下文同一时刻只能在一个线程 current；GS 异步线程与 raylib 主线程并发切换可能串线程保存/恢复。修法：GL 操作段加互斥锁，或固定单线程。
11. **P1-8 GL 准入未校验图元类型/顶点数**：只查 tme/abe/fge/aa1/pabe/fst/dthe/colclamp/PSM/scissor/ztst，未查 prim.type/vertexCount；POINT/LINE/SPRITE 会被按三角顶点取用。修法：拒非三角拓扑，或补齐各拓扑展开。

### P2（观察项）
- GLSL 330 与 checklist 430 口径偏差；GL 未应用 scissor/xyoffset/视口校正；部分读回路径未清 gpuWroteSinceSync_ 致重复回拷；GL VBO 每 flush BufferData 全量重传；UploadFrame 宽高切换残影待真机验；VIF1 多包截断/非法 tag 序列缺单测。

## 请输出
1. 逐条复核上述 P0-1…P1-8、P2 项：**确认 / 反驳（给文件:行证据）/ 修正表述**；指出独立报告误判或证据不足处。
2. 补充独立报告遗漏的问题（保序、状态一致性、UB/越界/悬垂、热路径反复 getenv、PS2 硬件口径矛盾：Z 反深度、PSM/swizzle、深度测试语义）。
3. 每条给可执行修改建议：文件 / 函数 / 改动方向；已通过的明确写"通过"。
4. 当前会话不可见源码的条目标「待实测 / 未验证」，不得编造行号、实测结果或 FPS；Fast VU 是语义近似非逐比特，对比基线必须 fallback+replay。