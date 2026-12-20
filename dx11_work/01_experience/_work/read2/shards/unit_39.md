START	unit_39	2026-12-20 星期日 18:42 (Asia/Shanghai)
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	282225-288086	ok	rd_gfx_vk.cpp：Vulkan 版 rdgfx 后端主实现（管线/描述符/缓冲/纹理/帧循环/合成/调试探针与全局导出符号）
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_gfx_vk.cpp	282225-288086	rdgfx 接口的 Vulkan 实现：初始化、帧开始/结束、管线与描述符缓存、VAO/VBO/EBO/纹理/调色板/覆盖层合成、垃圾回收与纹理复用池、性能 HUD 与各类探针
FINDING	PushConstants 固定 128 字节（static_assert），顶点 stride 32 字节：pos 4f + rgba8u + uv 2f + fog；管线按 PipelineKey 打包哈希缓存，描述符集按 DescCacheKey 64 位哈希缓存	档案 282505-282563 / 284216-284223 / rd_gfx_vk.cpp
FINDING	环境开关：PS2X_RD_STATECACHE=1 开启状态/描述符缓存；PS2X_RD_DRAWPROF 开绘图剖面；PS2X_MSAA>=2 且设备支持 4x 则开 MSAA；PS2X_RENDER_SCALE 取值 25..400%；另有 PS2X_MEM_LOG、PS2X_PERFHUD、PS2X_RDVK_LOG、PS2X_RD_FLIP	档案 283331-283337 / 285163-285178 / 285214-285227 / rd_gfx_vk.cpp
FINDING	纹理复用池上限 256MB（MAX_POOL_BYTES=256*1024*1024），按 lastUsedSerial LRU 淘汰；垃圾回收 backlog 每 4 项查一次时钟、预算 1.0ms；每帧 staging ring 64MB、16 字节对齐	档案 284517 / 284566-284619 / 286786-286799 / rd_gfx_vk.cpp
FINDING	渲染目标：颜色 R8G8B8A8_UNORM、深度 D32_SFLOAT；MSAA 时另建 resolve 目标用 VK_RESOLVE_MODE_AVERAGE_BIT；render scale 受设备 maxImageDimension2D 与 8192*8192 像素预算双重钳制	档案 283961-283985 / 285316-285346 / rd_gfx_vk.cpp
FINDING	描述符池每帧 16384 个 set、COMBINED_IMAGE_SAMPLER 32768 个；帧开始 vkResetDescriptorPool 并清每帧缓存；管线创建慢于 2ms 且入场 10s 内会写 ready 日志	档案 284646-284658 / 285362-285371 / 282458-282503 / rd_gfx_vk.cpp
FINDING	切割阈值 cutout depth 0..96 默认 8（0=关），水面透视开启时对 SrcAlpha/OneMinusSrcAlpha、写深度的 3D 混合绘制把 uAtst 改为 5(GEQUAL)、uAref=阈值做 alpha 裁除	档案 282374 / 284929-284955 / 288030-288032 / rd_gfx_vk.cpp
FINDING	绘制分类探针把 3D 绘制分为 opaque/screen/additive/lowalpha/zwrite/included 六类；firstInstance 位携带 AtInvert（FIX-FG8）；HUD 时间戳查询池 kPerfTsCount=26 槽位、历史环形缓冲 512 帧	档案 286370-286381 / 286625 / 283390-283419 / rd_gfx_vk.cpp
FINDING	CPU 经典帧纵横比模式：0/1=4:3、2=16:9、3=1.6、4=native 源尺寸；合成背景纹理 UV 高度按 448/512 取	档案 287602-287625 / 287487-287489 / rd_gfx_vk.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	288087-288187	ok	rd_gfx_vk.h：rdgfx_vk 命名空间下 Vulkan 后端的纯头文件接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_gfx_vk.h	288087-288187	声明 init/beginFrame/endFrame、uniform/视口/裁剪/混合/深度/背面剔除、VAO/VBO/EBO、drawArrays/drawIndexed、纹理/调色板/覆盖层/回缓冲拷贝等接口
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	288188-289279	ok	rd_grass.cpp：草叶字段生成（笔画散布/造型工具/面积采样/纹理与颜色匹配/去重/批次分组）与人物推动格点弹簧模拟
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_grass.cpp	288188-289279	按场景三角形在笔画半径/面积内散布草叶，做坡度/高度/边缘/软边/堆叠剔除、预设造型与颜色匹配，按 300 单位格子分批次；并实现玩家推动草地的阻尼弹簧格点模拟
FINDING	草叶总数受 kRdMaxGrassBlades 上限；密度倍率 clamp 0..3；三角形出草数=面积*bladesPerUnit2 期望后按小数部分做 Monte Carlo 取舍；笔画密度原始范围 10..4000 再除以 10000	档案 288544 / 288440 / 288590 / 288727-288732 / rd_grass.cpp
FINDING	移动场景部件识别：每件取 0/中点/末点三个顶点，任一与上次记录偏差 >0.5f 即判 moving；moving 部件不撒草；静态部件哈希签名 s_curStaticSig 参与草字段缓存失效判定	档案 288293-288308 / 288408-288437 / 288441 / rd_grass.cpp
FINDING	草预设三档：meadow 宽 0.11/地光 0.92/混合 0.55，tallField 宽 0.045/地光 0.70/混合 0.75，第三档宽 0.08/地光 0.15/混合 0；clump 间隔 25 单位，批次归并间隔 300 单位	档案 288847-288850 / 288463 / 289048-289057 / rd_grass.cpp
FINDING	推动模拟固定步长 1/60s、每帧最多 4 步；阻尼弹簧 kSpring=omega²、damp=2·zeta·omega；推动器半径=radius*reach 且下限 6；网格按玩家(最近 isPlayer pusher)平移滚动，位移/倒伏/速度存格点	档案 289168-289178 / 289217 / 289245-289262 / rd_grass.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	289280-289355	ok	rd_grass.h：草叶/批次/字段/推动格点结构体与构建、推动接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_grass.h	289280-289355	定义 RdGrassBlade（posH/normYaw/colorBend/phase/groundRgba/presetRgba）、RdGrassBatch、RdGrassField 与推动格点 RdGrassPushCell，声明构建与步进接口
FINDING	草叶硬上限 800000（kRdMaxGrassBlades）；推动网格 128x128、格边长 3.0 米；Blade 含相位、地面色 RGBA8、预设打包 RGBA8（R=宽/0.1，G=地光，B=混合，A=预设/2）	档案 289293 / 289343-289344 / 289300-289303 / rd_grass.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	289356-291926	ok	rd_lamps.cpp：增强场景编辑状态中枢——灯具/附着灯/克隆/光束/雾团/草笔画的内存状态、INI 存取、撤销重做、面积填充与发射体表管理
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_lamps.cpp	289356-291926	用 g_lampsMutex 保护全部编辑集合；按舞台名从 enhanced/levels（或 PS2X_ENH_DIR）读写 .lights.ini/.clones.ini/emitters.ini/.emitted.ini，监听 mtime 热重载；提供 CRUD、撤销重做、草/雾笔刷、面积多边形与发射体记忆接口
FINDING	活动工具号 atomic g_rdActiveTool：0=None 1=Lamps 2=Fog 3=Grass 4=Beam 5=EmitterPick；切工具时联动清空雾/草/光束草稿，SDL3 下同步 ps2xEmitPickSet 拾取开关	档案 289381 / 290000-290009 / 290018-290029 / rd_lamps.cpp
FINDING	配置目录取环境变量 PS2X_ENH_DIR，缺省 enhanced/levels；每舞台 <stage>.lights.ini 与 <stage>.clones.ini，全局 emitters.ini、记忆 <stage>.emitted.ini；切换舞台或文件 mtime/存在性变化时自动重载	档案 289543-289549 / 290103-290127 / 291765-291771 / rd_lamps.cpp
FINDING	撤销/重做栈上限 64 步；变更前 recordUndoBeforeChangeLocked 快照灯具/光束/雾/草笔画；undo group 成对包裹，statesEqual 逐字段比对无变化不入栈；撤销重做后 g_grassGen++ 触发草字段重建	档案 289429-289443 / 289506-289541 / 290838-290889 / rd_lamps.cpp
FINDING	草笔画颜色网格后缀：64x3 颜色以 128 位 hex 编码，配 matchGround/matchStrength/skipOtherGround/refColor/skipTolerance(默认 0.25)；末尾再带 preset(0..2)；草面积种子=0x5A17C3E1 ^ 序号*2654435761 ^ round(cx*10)*73856093 ^ round(cz*10)*19349663	档案 289562-289606 / 291242-291245 / rd_lamps.cpp
FINDING	发射体表字段 clamp：intensity 0..16、radius 10..5000、glow 0..2、mergeDist 0..1000；模板缺省 steady；记忆静态发射体上限 128、10 秒节流落盘，同 hash 在 mergeDist 半径内不重复记录；舞台名经消毒（非法字符替换为 _）	档案 290085-290091 / 291675-291680 / 291736 / 291744-291762 / 291876-291901 / rd_lamps.cpp
FINDING	光束 fromSun：太阳方向归一化后仰角分量 <=0.05（低于地平线）拒绝开启；确认时若 fromSun，则从目标点沿反太阳方向外推 20000 单位、dir 取 -sunDir、length=20000；宽度 clamp 5..500、spread 0..3	档案 290606-290632 / 290666-290677 / 290590-290604 / rd_lamps.cpp
FINDING	草预设回写笔刷：Meadow 高 14/边高 11/密度 2000/匹配地面开；TallField 高 75/边高 55/密度 350/匹配开；第三档高 35/边高 21/密度 300/匹配关；雾 noStack 重叠判定：高度差 < hNew+hOld 且水平距离 < 0.8*max(rNew,rOld) 则拒绝新增	档案 291438-291458 / 290772-290788 / rd_lamps.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	291927-292469	ok	rd_lamps.h：灯具/雾/草/光束/克隆/面积选择器的结构体、枚举、内联几何与颜色工具及全部接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_lamps.h	291927-292469	定义容量上限、草工具/笔刷形状/草预设/灯类型/灯动画/面积用途枚举，RdGrassStroke/Brush、RdPuff/MistBrush、RdLamp/Attached/Clone/Beam/Draft/Snapshot 结构，及 rdBrushInside/rdPoly*/rdColorGroundDist/rdColorSampleGrid 内联函数
FINDING	容量上限：灯具 32、光束 16、雾团 128、草笔画 2048、面积顶点 32、克隆 64；草工具 1 Plant..7 Trim；笔刷形状 0 Circle/1 Square/2 Rectangle；草预设 0 Tuft/1 Meadow/2 TallField	档案 291938-291943 / 291945-291961 / 291989-291994 / rd_lamps.h
FINDING	灯类型 0 Point/1 Cone/2 Directional/3 Rect；动画 0 Steady/1 Candle/2 Broken/3 Pulse/4 Magic/5 Strobe；默认灯色 (1,0.75,0.45)、强度 1.5、半径 250、glow 0.4、glowSize 40、pitch -45°、cone 60°、softness 0.35、宽高 80、color2 (0.45,0.75,1)	档案 292083-292099 / 292101-292124 / rd_lamps.h
FINDING	笔刷命中判定 rdBrushInside：圆形按径向距离；方形/矩形先按角度旋转到局部坐标，矩形 aspect clamp 1..8，hz=r/aspect；可输出 edgeFrac(0..1) 供软边渐变	档案 291963-291987 / rd_lamps.h
FINDING	多边形 XZ 内联工具：rdPolyPointInXZ 射线翻转法判内、rdPolyDistToEdgeXZ 求到边最近距离、rdPolyAreaXZ 鞋带公式面积；颜色距离 rdColorGroundDist = 归一化色度距离 + 0.3*亮度差；rdColorSampleGrid 对 8x8 地面色网格双线性采样	档案 292350-292396 / 292418-292456 / rd_lamps.h
FINDING	草稿转光束 rdBeamFromDraft：距离 >1e-5 归一化方向，否则默认 +Z；stopAtTarget 时 length=实际距离，否则取草稿 length，长度下限 1；面积用途枚举 0 Grass/1 Fog/2 Copy	档案 292196-292228 / 292398-292403 / rd_lamps.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	292470-292773	ok	rd_memprobe.cpp：Win32 进程/虚拟内存探针与全局 new/delete 大块分配钩子
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_memprobe.cpp	292470-292773	PROBE-T94 用 PSAPI 取工作集/私有/峰值内存并按 VirtualQuery 遍历提交区分类汇总；PROBE-T95 挂钩全局 operator new/delete，对 >=16MB 分配抓 12 帧回溯并经 dbghelp 解析符号记录
FINDING	VM 探针 30 秒节流；VirtualQuery 逐提交区按 MEM_PRIVATE/MAPPED/IMAGE 归类字节，同 AllocationBase 合并私有块；>=16MB 的私有分配计入大表，降序取 top10 写入日志	档案 292522-292545 / 292546-292595 / rd_memprobe.cpp
FINDING	大分配钩子：阈值 kBigThresh=16MB，活跃槽位 kMaxBigLive=1024，SRWLOCK 保护；CaptureStackBackTrace(2,12) 取帧，SymFromAddr+SymGetLineFromAddr64 解析函数名/文件行号；thread_local t_inAllocHook 防止钩子递归；PS2X_MEM_LOG=1 才启用，开关结果缓存到 atomic	档案 292611-292621 / 292646-292705 / 292623-292634 / rd_memprobe.cpp
FINDING	allocImpl：对齐下限 sizeof(void*)，分配失败走 new_handler 循环重试，nothrow 版本返回 nullptr；delete 全套重载按是否对齐分别 free/_aligned_free，释放先查大表扣减活跃字节再交回 CRT	档案 292726-292746 / 292758-292769 / rd_memprobe.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	292774-293660	ok	rd_relief_vk.inc：表面浮雕（relief）Pass 的 Vulkan 内联实现——双颜色附件、高度图数组+mip、几何重建与退役资源管理
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_relief_vk.inc	292774-293660	被 rd_gfx_vk.cpp 包含；从场景片提取带 256x256 高度图的三角形构建浮雕顶点缓冲与 R8G8 高度图数组（CPU 9 级 mip），在目标/几何两张 RGBA8 渲染目标上绘制浮雕 Pass
FINDING	渲染目标双附件：target 与 geo 均为 R8G8B8A8_UNORM 全尺寸；高度图数组格式 R8G8_UNORM 256x256、9 级 mip、层数=用到的纹理数；另有 1x1 dummyHeight 作高度视图兜底；无深度测试/写入、背面剔除关	档案 292991-293008 / 292950-292987 / 293110-293121 / rd_relief_vk.inc
FINDING	几何过滤：noShadowCast 与移动部件跳过；只有 heightSize==256 且 heightMap 长度==65536 的纹理参与；triTex 三角形映射到层索引；layoutHash 未变则不重建顶点缓冲	档案 293236-293258 / 293224-293229 / rd_relief_vk.inc
FINDING	移动检测：每片取第 0/中点/末点三顶点共 9 分量，任一与上次记录偏差 >0.5f 即标 moving；pieceMem 已知条目不足半数时整体清空；缓存按 record+顶点数+索引数哈希成键	档案 293158-293207 / 292869-292891 / rd_relief_vk.inc
FINDING	CPU 生成 9 级 mip：2x2 四像素求和后 (sum+2)>>2 平均；gapMap 缺失时通道填 128；staging 缓冲按 mip 层打包，拷贝时每个 mip 一个 VkBufferImageCopy region；退役缓冲/图像按 framesInFlight 帧延迟销毁	档案 293299-293369 / 293517-293535 / 292893-292948 / rd_relief_vk.inc
FINDING	描述符绑定：0=ReliefUniforms UBO（clipFromWorld/camPos/reliefParam[depth,distance,smooth,flat]），1=高度图 repeat+MipLinear 采样，2=深度图 Nearest+Clamp 采样；着色器 relief.vert.spv，片元按 MSAA 选 relief_ms/relief.frag.spv	档案 293029-293032 / 293547-293577 / 293076-293078 / rd_relief_vk.inc
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	293661-295200	ok	rd_scenery.cpp：场景解码后台线程、发布缓存、水面/云片内存补丁、角色气泡/草推动器、空间哈希、相机环缓冲与关卡就绪 Hold 状态
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery.cpp	293661-295200	从 RD RAM(32MB) 按舞台名(0x649448) 后台解码场景并按 layoutHash/matrixHash 发布；补丁隐藏游戏水面/云片；维护角色气泡、草推动器、阴影模型表、空间哈希、相机矩阵环与关卡加载 Hold 状态
FINDING	后台线程节奏：非舞台慢节拍 1000ms、舞台内快节拍 100ms；新布局 300ms 防抖后发布，连续 5 秒无变化退回慢节拍；仅舞台名以 /stage/ 开头时解码发布，其余清空；worker 内复查 stageSeq/舞台名防止竞态覆盖	档案 293918-293977 / 294014-294069 / rd_scenery.cpp
FINDING	空间哈希：格子 kCellSize，坐标偏移 1048576 取 21 位打包成 uint64(ux<<42|uy<<21|uz)；链表式 next/head 邻接；containsNear 遍历匹配距离邻域格子后按 kMatchDistSq 距离判定	档案 293849-293888 / 294739-294767 / rd_scenery.cpp
FINDING	水面隐藏补丁：record+0x84 处平移 Ty 改为 -100000；陡峭水片保留——三角形法线 |ny|<0.85*len 计陡面，陡面面积占比 >15% 判瀑布/陡坡；泡沫片按 hideFoam 单独隐藏；备份原始 Ty（<-50000 视为已隐藏，还原时 +100000）	档案 294077-294125 / 294305-294346 / rd_scenery.cpp
FINDING	云片隐藏：record+0x32 标志==1 且名称命中逗号分隔忽略大小写子串表；天空片从 W[3] 取位置，y<-50000 判隐藏并还原；角色气泡世界半径=a.radius*2+5；草推动器按名字前缀 pl_/ape_/zak_ 识别，上限 64 个	档案 294193-294208 / 294411-294427 / 294482-294499 / rd_scenery.cpp
FINDING	相机环缓冲 kCamRingSize=128：逆世界矩阵环与 lean 相机环各自按 camHash 查找更新；GroundY 从 refY+500 向下射线，三角形 barycentric 判别取最近 t	档案 293802-293812 / 294791-294845 / 294689-294725 / rd_scenery.cpp
FINDING	关卡 Hold：PS2X_LEVEL_HOLD 非 0 启用；arm 20s 超时；连续 2 帧间隔 <100ms 判关卡开始；active 后无场景 1.5s 超时、缺组件 5s 超时，检查 scenery_gpu/shadows/water/bounce；解除后 overlay 0.2s 淡出；过滤统计 rejected/empty/noflag/nocam/held/inv 每秒汇总	档案 295029-295197 / 294595-294633 / rd_scenery.cpp
FINDING	环境开关：PS2X_ENH_KEEP_GAME_SHADOWS=1 保留游戏阴影；PS2X_ENH_CHAR_SHADOWS=0 关闭角色阴影；PS2X_ENH_SHADOW_BIAS 钳制 0.25..6（默认 1.0）；PS2X_ENH_SHADOW_HISTORY=0 关闭阴影历史；阴影模型表上限 64	档案 293781-293784 / 293834-293847 / 294899-294903 / 293778-293780 / rd_scenery.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	295201-295283	ok	rd_scenery.h：场景空间哈希、投影体范围、草推动器、相机环与 Flash 诊断输入结构及接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery.h	295201-295283	定义 RdScenerySpatialHash（0.5 米格子/0.35 匹配距离）、RdCasterRange（VBO/EBO/索引范围+相机矩阵）、RdGrassPusher、RdFlashInputs，声明 tick/发布/阴影/投影体/气泡/相机登记查找等接口
FINDING	空间哈希常量：kCellSize=0.5m，kMatchDist=0.35m（kMatchDistSq 派生）；head 为 unordered_map<uint64,int32> 格子头索引，next 串接同格顶点；CasterRange 携带 camHash 与 row-major 逆相机矩阵 worldFromClip	档案 295215-295224 / 295226-295235 / rd_scenery.h
FINDING	草推动器结构 x/y/z/radius/isPlayer；Flash 诊断输入含投影体总三角数/最大三角数/最大包围盒、最大气泡半径、不同相机数及相机 top1/top2 三角和	档案 295246-295253 / 295267-295278 / rd_scenery.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	295284-296553	ok	rd_scenery_decode.cpp：RD RAM 记录扫描、场景树遍历、DMA/VIF 解包、TIM2 纹理解码与浮雕高度/缝隙图生成
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_decode.cpp	295284-296553	遍历 0x700000..0x1200000 记录，走模型树收集批次/材质，DMA 链取顶点与索引流，VIF 解包到顶点区 0x1DC 起；解码 TIM2 为 <=64x64 RGB，并生成 256x256 高度图与缝隙图；输出 pieces/water/actors/shadowModels/textures 与布局/矩阵哈希
FINDING	地址与规模常量：记录段 0x700000..0x1200000，合法指针 0x100000..0x2000000；DMA 最多 64 tag/8 层递归/1MB；模型树 8192 节点；总三角上限 2,000,000；顶点索引仅限 80 以内、VU 顶点区 0x1DC..0x22C	档案 295301-295309 / 296401-296420 / rd_scenery_decode.cpp
FINDING	模型树节点类型：0x31 皮肤模型直接入 actors；0x25 材质节点按访问序入 mats；0x26 材质描述取 name@+24/texId@+28；0x4D 取 w12 低 16 位为当前材质索引；0x56 批次节点 p/ca/info/cb，要求 ca/cb 16 对齐、info 低字节非零、高 16 位为 0	档案 295466-295518 / rd_scenery_decode.cpp
FINDING	VIF 解包命令：0x01 设 cycle/offset，0x20 mask，0x30/0x31 行/列寄存器，0x50/0x51/0x4A 跳过；索引条带 vl16/vn2/imm=3 先挂 pendingUvTris，后续同形 0x2B 流按顶点索引回填 8 字节 UV；三角形去重三顶点互异	档案 295582-295668 / 295697-295753 / rd_scenery_decode.cpp
FINDING	TIM2 解码：imageType 3=RGBA8、4=4bit 低半字节优先、5=8bit 索引；CLUT 格式 1=16bit 555、2=3 字节、3=4 字节；5bit 通道按 (r5<<3)|(r5>>2) 升 8bit；8bit 索引在 clutType&0x80==0 时做位交换；宽高上限 2048	档案 295816-295905 / rd_scenery_decode.cpp
FINDING	浮雕高度图：亮度 0.299R+0.587G+0.114B；环绕 B 样条 256x256 上采样；半径 24 可分离盒模糊做大尺度相减；sigma=clamp(0.6*256/min(srcW,srcH),0.8,4) 双次高斯；按 std/(std+0.03) 衰减均匀纹理、幅度 48/std；缝隙图用 Hessian 脊响应（sigma 1.8/2.8），p93 选极性、p60/p95 拉伸、1.5 高斯模糊后映射 128+115*amp*(z-0.8)	档案 295907-296167 / rd_scenery_decode.cpp
FINDING	记录扫描：步长 16，cnt@0x40(1..6)、lod@0x3C、ptrFC@0xFC；LOD 项 0x80 步进，lo/hi@0x30/0x34、模型指针@0x04；flag32@0x32、localCenter@0xC0、radius@0xCC、世界矩阵 W@0x50；纯 kage 材质记入 shadowModels，全 water 材质标 noShadowCast；包围球半径*1.05+1，无顶点入球则丢弃模板模型	档案 296294-296329 / 296331-296340 / 296377-296388 / 296448-296470 / rd_scenery_decode.cpp
FINDING	水面名规则：小写后含 _sea+数字、nami、suimen、umi 判水；含 nami 标 foam；隐藏片 W[3][1]<-50000 时 +100000 还原；纹理按名+tim2Ptr 缓存，输出纹理数上限 32767；布局/矩阵哈希 FNV-1a（偏移 14695981039346656037），排除投影三角计入 excludedCastTriangles	档案 295423-295446 / 296374-296375 / 296261-296279 / 296504-296513 / rd_scenery_decode.cpp
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	296554-296615	ok	rd_scenery_decode.h：场景解码输出的数据结构与解码接口声明
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_decode.h	296554-296615	定义 RdSceneryTexture（RGB+heightMap+gapMap）、RdSceneryPiece（位置/索引/UV/triTex）、RdSceneryActor、RdWaterPiece、RdScenery 集合与 rdSceneryDecode 接口
FINDING	结构布局：Piece 每三角形 6 浮点 UV + int16 triTex（-1 无）；Texture rgb 为宽高*3 字节，heightMap/gapMap 256x256 R8、128=平面；RdScenery 含 pieces/water/shadowModels/actors/textures、missingTextures、excludedCastTriangles、layoutHash、matrixHash	档案 296567-296609 / rd_scenery_decode.h
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	296616-299231	ok	rd_scenery_vk.inc：场景线框调试、四套太阳深度阴影图（近景/远景/角色/角色远景）、投影体调试视图与克隆场景件 GPU 渲染
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/render/rd_scenery_vk.inc	296616-299231	被 rd_gfx_vk.cpp 包含；上传场景顶点/边索引/三角索引缓冲，按太阳方向更新近/远景静态阴影图与角色/角色远景阴影图，绘制投影体线框+填充调试视图，并把克隆件按 pivot/yaw/scale 烘焙成带 UV 法线的批次渲染
FINDING	四套深度图：近景 sun 4096² half=250 depth=4000；远景 far 4096² half 上限 4000、对齐步长 500；角色 char 2048² half=200 depth=4000；角色远景 charFar 2048² half=1000、居中 800 前方；另有 1x1 D32 兜底 dummy；比较采样器 LESS_OR_EQUAL	档案 297107-297116 / 297139-297191 / 297123-297137 / rd_scenery_vk.inc
FINDING	近景阴影图目标点=camPos+150*fwd，按 texelWorld 对齐；重绘条件：gen 变化/snap 偏移/沿太阳向 camLz 变化>500/方向变化；近景与角色近图深度偏置 0，远景与角色远景用 slope-scaled bias (constant 4, slope 1.5)	档案 297381-297400 / 297467 / 297687 / 298406 / 298519 / rd_scenery_vk.inc
FINDING	远景图包围盒拟合：遍历 CPU 顶点在太阳局部坐标求 min/max，fitHalf=0.5*max(宽,高)+10，超 4000 钳制后按 500 步 snap 对齐；depthSpan=max(zRange+40,100)；未钳制时中心取包围盒中点	档案 297605-297626 / rd_scenery_vk.inc
FINDING	线框索引由三角形三边 (min,max) 打包 64 位键排序去重生成；noShadowCast 三角不进 triIndexBuffer；每片记录 firstTriIdx/triIdxCount/pivot(包围盒 XZ 中点+最低 Y) 供克隆件复画	档案 296855-296870 / 296843-296845 / 297472-297501 / rd_scenery_vk.inc
FINDING	调试投影体：线框管线 POLYGON_MODE_LINE、无深度写，填充管线 FILL+深度测试；push 96 字节 mvp/color/depthShade；选距 camPos+120*fwd 最近气泡作 inset 中心；inset 边长 max(64, vp.height*0.25)、右下角留 16 边距；线框金色、填充青色	档案 297813 / 297862-297918 / 297992-298017 / 298126-298151 / rd_scenery_vk.inc
FINDING	角色阴影图空保持：caster 列表为空且已有有效图时 charEmptyHold 计数 <4 帧保持原图并 ps2xSceneryNoteCharHeld()，满 4 帧失效；gen 或太阳方向变化时清空角色/角色远景图	档案 298297-298309 / 298282-298287 / rd_scenery_vk.inc
FINDING	克隆件 GPU：CloneVert 32 字节 pos3/uv2/normal3（法线由三角形叉积归一化，退化面默认 +Y）；ClonePush 96 字节 std140（mvp16+tint4+localSun4）；模型矩阵按 pivot 平移+yaw+scale；localSun 把世界日照方向旋到模型局部；按 texIdx 分批，缺纹理用 1x1 白色兜底；描述符池 256 set；纹理/件缓存按 gen 整体清空	档案 298798-298818 / 299060-299117 / 299182-299209 / 298993-299000 / 299140-299144 / rd_scenery_vk.inc
SUMMARY	unit_39	entries=13	readBytes=696149	totalBytes=696149	unfinished=0	arcline=13	src=13	finding=57	note=UTF-8 实测字节（spec 估算 679129），13 个区间逐字读完，无抽样
END	unit_39	2026-12-20 星期日 18:49 (Asia/Shanghai)
