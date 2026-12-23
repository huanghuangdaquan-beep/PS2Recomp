# unit_31 · entries 095-095 · 1 entries · 665622 bytes
FINDING	Vulkan 后端 per-frame 描述符池：maxSets=16384，combined-image-sampler 描述符 32768 个；分配失败时自动扩容新池（FIX-RDG3C）	unit_31 行1171-1221
FINDING	渲染缩放 PS2X_RENDER_SCALE 钳制 25%–400%；目标分辨率受 maxImageDimension2D 与 8192×8192 像素预算双重限制，低于 64px 保底（FIX-R2）	unit_31 行1732-1871
FINDING	MSAA：环境变量 PS2X_MSAA≥2 时启用 4x，需设备同时支持 color/depth 4x，否则回退 1x；色缓冲 R8G8B8A8_UNORM、深度 D32_SFLOAT（RDG2B）	unit_31 行1688-1703
FINDING	垃圾回收分帧：buffer/tex 垃圾进 backlog，FIFO 释放预算 1.0ms，每处理 4 项查一次时钟；纹理图像池上限 256MB，LRU 淘汰入 backlog（FIX-V3M/V3E/V3D）	unit_31 行1019-1145
FINDING	纹理上传 staging ring：每帧 64MB ring buffer，16 字节对齐，放不下时退回一次性 host buffer；256×1 调色板纹理按帧缓存，内容相同跳过上传（FIX-V3D/V3G）	unit_31 行3300-3341、3578-3669
FINDING	顶点布局固定 32 字节 stride：pos[4] float（0）、col RGBA8（16）、uv float2（20）、fog float（28）；管线状态（混合/深度/剔除/MSAA 采样数）打包进 PipelineKey 走缓存，命中后跳过 vkCmdBindPipeline（FIX-E1b/PERF-RDG4R）	unit_31 行739-755、1287-1323
FINDING	每帧统计输出 [rdvk]：draws、pipelines 数、bufMB、desc 命中/未命中、tex 池 hit/miss、backlog 峰值，以及 wait/rec/draw/tex/end 各阶段平均与最大耗时（PROBE-RDG4P/FIX-V3M）	unit_31 行2318-2373
FINDING	草地：CPU 端最大草叶数 kRdMaxGrassBlades=800000；按 300 单位 XY 格子排序合批，批次球体包围盒供裁剪；密度系数钳制 0–3，单笔触密度 10–4000；推草模拟网格 128×128、单元格 3.0m，半隐式弹簧（FEAT-GRASS/GRASSPUSH）	unit_31 行5115、5473-5500、5571-5801
FINDING	灯光/光束/雾团/草地笔触持久化为 ini（PS2X_ENH_DIR 或 enhanced/levels）：lamp/attach/beam/puff/grass/gmod/garea 键，undo/redo 栈上限 64；发射体条目从 emitters.ini 加载，含 hash/color/intensity/radius/mergeDist/template 字段（FEAT-LAMP/T4/T5/T115）	unit_31 行6068-6131、6556-6653
FINDING	容量常量：灯 32、光束 16、雾团 128、草地笔触 2048、多边形点 32、克隆 64；草工具枚举种植/增高/变矮/变粗/变细/改色/修剪；笔刷形状圆/方/矩形（FEAT-LAMP/T1/T2/GRASS2/SHAPE）	unit_31 行8463-8486
FINDING	内存探针（Win32）：PS2X_MEM_LOG=1 时 hook 全局 new/delete，≥16MB 分配记录存活表（上限 1024 条）+ CaptureStackBackTrace 12 帧符号化；另每 30 秒 VirtualQuery 汇总 priv/mapped/image 内存及 ≥16MB 大块 top10（PROBE-T94/T95）	unit_31 行9029-9295
FINDING	浮雕（relief）后处理：高度图 256×256 R8G8_UNORM 数组层 + 9 级 CPU mip；按 record/顶点数/索引数建 piece key，三顶点位移 >0.5 判为运动件并跳过其几何；资源退役按 framesInFlight 延迟销毁（FEAT-RELIEF/RELIEF2/RELIEF2d）	unit_31 行9308-9512、9683-9914
FINDING	场景解码在后台 worker 线程：从 RDRAM 32MB（阶段名地址 0x649448）读 stage 名，非 /stage/ 前缀不下发；layoutHash/matrixHash 双哈希比对，变化才重建空间哈希并发布；空闲 5 秒降速到 1 秒轮询，活跃时 100ms（FEAT-SCN1/SCN2/SCN10）	unit_31 行10286-10597
FINDING	隐藏游戏水体/云层：把记录 +0x84 的 Y 平移量改写为 -100000 并备份原值恢复；瀑布等陡峭水体（陡面占比 >15%）保留；云层按名称不区分大小写子串匹配隐藏列表过滤（FEAT-WATER1/WATER4c/T9）	unit_31 行10600-10922
FINDING	相机矩阵缓存：128 槽环形表，按 camHash 存 worldFromClip 与 lean camera 矩阵；角色包围球半径=radius*2+5；草推挤者仅识别 pl_/ape_/zak_ 前缀记录，上限 64（FIX-SCN12/SCN13/SCN14/GRASSPUSH）	unit_31 行11007-11025、11316-11370
FINDING	场景过滤诊断计数器：rejected/empty/noflag/nocam/held/inv 帧数与耗时每秒汇总到 [caster] 日志；投影面 GroundY 用射线三角形 Möller–Trumbore 求交点；空间哈希 cell 键 21bit/轴打包（FEAT-SCN9/SCN10/T5）	unit_31 行11106-11250、11264-11292
FINDING	场景影子贴图共四层 D32 深度图：近景 sun map、far map（半幅超 kFarMaxHalfExtent 时按 snap step 钳制）、char near map（目标点前方 150）与 char far map（前方 800）；远图启用 slope-scaled 深度偏移 4.0/1.5，近图 0；投射体调试分 LINE 管线（金色描边）与 FILL 管线（青色小窗）（FEAT-SCN4/SCN7/SCN10、FIX-SCN14/SCN16/SCN18）	unit_31 行13700-15100
FINDING	克隆件 FEAT-T5：CloneVert 含 pos/uv/normal，按纹理分 CloneBatch，pivot 取包围盒中心；pieceCache/texCache 在场景 gen 变化时整体清空；1x1 白色兜底纹理；PushConstant 96 字节装 mvp+tint+localSun；缺失 source 按 stage|source 去重记日志	unit_31 行15322-15751
FINDING	纹理解码缓存：VRAM 8KB 页写代 g_rdPageGen[512] + 粗粒度 g_rdVramGen；serial ring 大小 2^19，3D/2D 分环（PS2X_RD_SPLITRING=0 关闭）；状态环原子打包 prim/alpha/test/frame/zbuf/tex0/tex1/clamp/texa/fba/xyoff/scissor 十二组状态（FEAT-RD5b/RD17/RD21/RD22、FIX-RD72）	unit_31 行15801-15880
FINDING	贴图替换：PS2X_TEX_REPLACE_DIR（默认 mods/textures）扫描文件名前 16 位十六进制 PNG；regions.txt 做区域替换（w h rows hash 文件），按尺寸分组 + cid 缓存命中，共享 GL id 并生成 mipmap；加载失败 cid 入 g_replaceFailed 不再重试（FEAT-RD6/T70、FIX-T84）	unit_31 行16081-16320
FINDING	贴图使用统计与导出：s_texUses 按使用计数排序，每 10 秒 flush 前 300 条到 logs/rdtex/uses.txt；PS2X_RD_TEXDUMP_MAX 默认 200、AFTER_MS 延迟开始；转储彩色图与 _a.png 单色 alpha 图；内容哈希缓存预算 PS2X_RD_CONTENT_MB 默认 256MB，淘汰走 erase epoch 回填列表（PROBE-E3c/FIX-T95）	unit_31 行15892-15906、15982-16071
FINDING	CLUT 缓存 g_clutNotes 键为 tbp0/tbw/psm/tw/th，存 512 项 CLUT 与 clutHash；纹理缓存 g_texCache 键 tex0+texa，存 contentHash+clutHash；含 5551→8888 颜色转换与 texa/AEM alpha 处理（FEAT-RD3/RD3c）	unit_31 行16443-16490
ROW	095	zhz3项目完整技术档案.md	665622	yes	第27段：Vulkan 后端收尾（描述符池/渲染缩放/MSAA/分帧回收/纹理 staging/管线状态缓存/帧统计）、草地合批与推草模拟、灯束雾团笔触 ini 持久化、内存探针与浮雕高度图后处理、场景后台解码与近/远/角色四层阴影贴图、投射体调试与克隆件、纹理按页代哈希解码缓存与 CLUT 缓存、贴图及区域替换、贴图使用导出
SUMMARY	unit_31	665622/665622	1	16489/16489
