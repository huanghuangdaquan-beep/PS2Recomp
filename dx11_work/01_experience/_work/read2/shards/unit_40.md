START	unit_40	2026-12-20 18:42:32
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	299232-302229	ok	rd_texture.cpp 源码区：GS VRAM 纹理解码、分层缓存、CLUT 处理、纹理替换与诊断探针（2991 行/125546 字节，SHA256 edde7f50…6c）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_texture.cpp	299232-302229	从 CPU VRAM 解码 GS 纹理并按内容哈希缓存；含 FNV1a64 内容键、两级 fast/quick/raw 缓存、CLUT note 与纹理替换（PNG/regions.txt），以及黑纹理/RT 同步/内存统计等诊断探针
FINDING	纹理命中分四级：2-way 组相联 fast cache（kFastSets=2048 共 4096 条目，置换位 g_fastRepl），再 quickKey（VRAM 页写世代 g_rdPageGen+CLUT 哈希），再 rawKey（CRC32 扫原始 VRAM 页），均未命中才全量解码；出处 rd_texture.cpp 300249-300257、301682-301790
FINDING	VRAM 写追踪粒度为 8KB 页：ps2xRdMarkVramWrite 递增 g_rdPageGen[p]（512 页）与全局 g_rdVramGen；FB 反馈环 3D/2D 分环（g_fbFeedbackRing3d/2d），开关 PS2X_RD_SPLITRING；出处 299276-299307、299324-299337
FINDING	支持的 GS PSM 为 CT32/CT24/CT16/CT16S/T8/T8H/T4/T4HL/T4HH；索引色要求 csm=0 且 cpsm∈{CT32,CT24,CT16,CT16S}；不支持的 PSM 在 ps2xRdGetTexture 直接返回 0；出处 300002-300022、301157-301161
FINDING	批量解码 bulkReadTextureRaw 按 PSM 选 GSMem::ExportPageTable 页表（idx 0=C32,2=C16,3=C16S,6=P8,7=P4）与 tile 块尺寸 64×32/64×64/128×64/128×128；PS2X_RD_BULKDECODE=0 回退旧逐像素 ReadTexture；PS2X_RD_VERIFYDECODE 双路径 memcmp 校验；出处 300078-300242
FINDING	纹理替换：PS2X_TEX_REPLACE_DIR（默认 mods/textures）按文件名前 16 位 hex 哈希匹配 PNG；regions.txt 按 宽 高 行数 hash 文件名 做区域替换，支持整数缩放 s、生成 mipmap、MipLinear/Linear 滤波；alpha 通道先 (a+1)/2 压暗；出处 299556-299795
FINDING	状态环 g_stateRing[kRdRingSize=2^19] 串行记录 prim/alpha/test/frame/zbuf/tex0/tex1/clamp/texa/fba/xyoff/scis，供批次渲染按 serial 回查；读写用 release/acquire 内存序；出处 299339-299355、302071-302150
FINDING	CLUT 内容哈希 getClutHashFast 用 _mm_crc32_u64 对 512 项（1024 字节）双 CRC 计算，并按 g_rdClutGen/指针缓存；CLUT note 键为 RdClutKey{tbp0,tbw,psm,tw,th}；CSM1 索引用 swizzleClutIndexCSM1 交换第 3/4 位；出处 299918-299939、300259-300282、299986-299989
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_view.cpp	302230-311086	VU1 场景几何的 GL/rlgl 渲染视图：帧/批次缓存、3D 2D 有序合成、混合/掩码/雾/状态去重、VBO/EBO 上传、帧插值、FB 反馈纹理复用与多种渲染诊断探针（8850 行/431375 字节，SHA256 360836d8…ce0）
FINDING	顶点结构 RdVert 固定 32 字节：pos[4] float 齐次坐标 + rgba[4] uint8 + uv[2] float + fog float；RdBatch 携带 first/count/baseVertex/alpha/test/frame/zbuf/prim/tex0/clamp/tex1/texa/kickSerial/vpS/vpO/camHash/fogcol/caster；2D 批次用独立 Rd2DBatch；出处 rd_view.cpp 302835-302883
FINDING	3D 帧环形槽 kRdSlotCount=24（含 pinned 槽与 evictedMaxSerial）；2D 帧走严格有序队列 g_rdOrderQueue（最多 3 帧）与待发队列 g_rdOrderPendingQueue，必须等 3D serial 范围覆盖后才发布；开关 PS2X_RD_ORDER 默认开，=0 回退旧行为；出处 302926-302990
FINDING	混合解码 computeRdBlend 把 GS ALPHA 寄存器 a/b/c/d 映射到 GL 因子，不支持组合计入 unsupBlend 并记录前 8 种 alpha；blendState=1+sk*128+dk*16+eqk；DATE 近似 applyRdDate：DATM0→sk=6、DATM1→sk=7；DATE+ABE 沿用批次自身混合；出处 303292-303366
FINDING	FBMSK 颜色掩码 applyRdFbmsk：frame>>32 逐通道判断，0xFF 为全写、非 0 且非 0xFF 记 partialMask；AFAIL 写规则 rdApplyAfailWrites 分 FB_ONLY/ZB_ONLY/RGB_ONLY 三档控制色写与深度写；出处 303563-303632
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	302230-311086	ok	rd_view.cpp 源码区：3D/2D 批次合成、有序提交、状态去重合并、FB 反馈纹理复用与镜头/投射体增强（8857 行/431576 字节，SHA256 360836d8…ce0）
FINDING	合成帧选取与保帧：FEAT-RD34 当候选 3D 批次为 0 而上一帧 >0 时沿用旧组合；FEAT-RD37 主 serial 数 <0.6×指数均值且连续未满 4 帧则拒绝部分合成；FIX-E8g 连续保帧上限 3 次，槽位按最后呈现组合 pinned；出处 rd_view.cpp 306236-306341
FINDING	FB 反馈纹理与快照：显示类批次走 rdFbTexSelectId 复用后台缓冲纹理；kRdSnapSlots 快照槽按 destFbp 复用、600 帧回收；PSM27 索引色走 uploadPaletteTexture 上传 CLUT 256 项，低亮度/单色 CLUT 回退 FB 模式；暂停场景先 takeScene 截取再替换；出处 307783-307853、310548-310710
FINDING	增强管线输入：按 camHash 票选主镜头（票数 ≥50% 最大票、取绘制序最后者），投射体批次按 vbo/ebo/baseVertex/相机矩阵合并为 RdCasterRange 提交 ps2xScenerySetCasters；再经 ps2xEnhanceApply 送 VP 矩阵/相机；出处 310205-310400
FINDING	涡旋遮罩三段式：先全目标 alpha-only 清 0 四边形（专用 s_rdSwirlVao/VBO，规避 Vulkan clear 抹 RGB），再按序画遮罩批次，最后全目标无纹理调制四边形 Dst.rgb×Dst.alpha；出处 310030-310203
SUMMARY	unit_40	557400/545469	19
