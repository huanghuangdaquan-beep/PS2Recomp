# unit_32 · entries 095-095 · 1 entries · 665623 bytes

FINDING	纹理快缓存：kFastSets=2048 组 × 2 路共 4096 条目，按 tex0Key/texa 哈希选路，CLUT hash 与 VRAM pageGen 校验；缓存条目 600 帧未用即淘汰，contentMap 另有 g_contentBudgetBytes 容量预算按最久未用淘汰	unit_32:285-353,958-1049
FINDING	纹理解码提供批量路径 bulkReadPageTiled（按 PSM 用 64×32/64×64/128×64/128×128 块分页表读 VRAM），可用环境变量 PS2X_RD_BULKDECODE=0 退回逐像素 ReadTexture；PS2X_RD_VERIFYDECODE=1 时双路径 memcmp 校验，不匹配回退旧路径	unit_32:100-278
FINDING	RT/帧缓冲回读：ps2xVkSyncPagesForCpu 同步纹理页范围(fpFirst..fpLast)与 CLUT 页 fpCp，统计 rtSyncs/rtBytes/rtAsyncSkips/rtForced；Rtt0bKey 记录 tbp0/tbw/psm/尺寸/cbp/clut 及 min/max 页号	unit_32:1500-1561,521-563
FINDING	GL 状态缓存消除冗余调用：g_rdc 缓存绑定纹理/depthTest/depthMask/64 个 uniform/雾色；纹理参数直查数组 kFastTexCap=16384，超出走 unordered_map；每 600 帧清一次纹理缓存；跳过的 state/uniform 计入 fg5 性能统计	unit_32:3404-3595
FINDING	3D 帧环形槽 kRdSlotCount=24，槽内存 verts/indices/batches；索引默认 16 位，顶点数超 65536 时按三角形拆批并减 baseVertex，可由 PS2X_RD_IDX32 切 32 位索引；VBO/EBO 容量倍增重建	unit_32:2962-2965,3720-3865
FINDING	帧间插值(interp)：PS2X_RD_INTERP 开启，RATE 2~4、插值系数 t=0.5；按批次 k1/k2 哈希两级匹配上一帧顶点，位移超 64px 判 teleport 跳过；插值结果写回 pendingVerts，额外上传顶点/耗时由 fg4 统计	unit_32:3184-3325,5833-5952
FINDING	rd_view.cpp 帧提交主循环：按 kickSerial 先画帧首 2D，再遍历 drawBatches；每批先经 GS 线程状态查找(ps2xRdLookupState/LookupXyoff/LookupScissor)，缺失或 RT 非显示帧即跳过；按 atst/ztstNever/scissor/ABE/TEX 调试过滤，FB feedback 与 copybuf 批次跳过；兼容批次在 pending3d 内合并，状态/纹理/投影/雾色变更才下发	unit_32:2265-11103
FINDING	2D 批合并与延迟：相邻 2D 批 prim/tex0/texa/clamp/tex1/alpha/test/frame/zbuf/scissor 一致才合并；shouldDefer2d 判定的晚到 2D 进 deferred2d 尾部补画；末尾整屏清屏四边形(>90% 面积、ABE 关或 alpha=0x44)可丢弃，PS2X_RD_KEEPFADE=1 保留淡入淡出 quad	unit_32:8216-8247,10035-10065,9980-10027
FINDING	漩涡蒙版(swirl)三阶段：先全目标 alpha-only 清 0 四边形，再按序画各蒙版批，最后 Zero×DstAlpha 调制 RGB；自带专用 VAO/VBO 避免清屏抹掉 RGB(Vulkan 下)；统计 masks/sprites/tris 并支持 PS2X_RD_SWIRLLOG 逐帧探针	unit_32:10067-10240,10440-10512
FINDING	相机投票与阴影投射体：按 camHash 累加顶点数，≥50% 最大票仓的为主相机，取最后出现者；caster=1 批次按主相机过滤后合并成 RdCasterRange 传给 ps2xScenerySetCasters；同时统计独立相机数/Top1/Top2 三角量与最大投射体包围盒	unit_32:10241-10408,10418-10435
FINDING	FB 纹理快照(snap)：kRdSnapSlots 缓存纹理，600 帧未用淘汰；backbuffer→texture 拷贝按请求尺寸缩放，无 3D 几何时跳过；上一帧 FB 可按显示混合系数 alpha 叠加回显；snapshot 槽位/请求尺寸经 PS2X_RD_SNAPSHOW 调试显示	unit_32:10574-10710
FINDING	性能探针 FG5/FG7/FG8/FG9/FG10：分阶段计时(upload/prep/texLookup/stateBind/uniforms/drawCalls/other2D/submit)，记录状态字段变更次数与 Top3 旧→新值、PushConstants 字偏移直方图；FG10 可录制/回放整批绘制记录；AFail 批走双遍(NEVER 单遍)处理 alpha 测试失败写回	unit_32:8337-8408,10834-10955,9144-9202,9907-9935
FINDING	水面 CPU 地图构建(后台线程)：2048×2048 海底高度/岸线距离/水面高度/沿岸旅行时四张图；空洞 BFS 填充+两遍平滑；岸线用 Felzenszwalb-Huttenlocher 可分离 2D 欧氏距离变换，近岸窄带再做点到线段精确距离；旅行时按深度乘浅滩因子并 6 遍 5-tap 模糊至 C2 平滑	unit_32:11610-12044
FINDING	水面地图文件缓存：128 位 FNV 风格哈希喂入版本/网格尺寸/关卡名/边界/泡沫包围盒/布局与矩阵哈希/全部顶点索引；cache/enh/water_<lo><hi>.bin，头 magic WAT1 v2，体积校验+四图 payload 哈希复核；命中直接复用，未命中构建后 .tmp 原子改名写回	unit_32:12046-12107,12316-12463,12588-12643
FINDING	海洋 FFT(Tessendorf)：3 级 N=128、patch 400/1700/7000 单位；Phillips 谱+高斯随机生成 h0 与负共轭，背景 worker 按时间/风速/风向/浪高/浪速/wild 重构高度与坡度，双缓冲乒乓；高度/坡度/雅各布泡沫打包成 half-float RGBA16F 暂存，屏障后拷入 VkImage	unit_32:12955-13367
FINDING	障碍物/浪花后台 worker：自动礁石(海底探出水面)叠加用户多边形(岩石/平静/沙滩三类，≤16 点射线法)；沿风向做能量衍射扫描+侧向扩散；岩石圈 4 遍模糊；512×512 Eikonal 快速行进法算到达时间/方向/遮蔽，连通分量+BFS 判定沙滩/岩石岸线；反射波到达图按障碍物距离指数衰减；收集最多 256 个朝向撞击点；统计浅滩/边缘浪花源格与泡沫蒙版 128×128	unit_32:13369-14262
FINDING	水面 Vulkan 资源池：调试视口管线、表面 pass 管线、泡沫蒙版/场景深度/水面深度/透视穿透图与深度、1024 涟漪乒乓场(≤16 角色 actor)、1024 泡沫密度模拟乒乓、最多 512 实例浪花告示板、3 级海洋图、1024 障碍物/能量图；退役资源按飞行帧数延迟销毁，灭流程按 pipeline/layout/pool/image 逐层释放	unit_32:11190-11319,11819-12953,11347-11500

SUMMARY	unit_32	665623/665623	1	14262/14262
ROW	095	zhz3项目完整技术档案.md	665623	yes	第28段：前段纹理 PSM 解码/快缓存与 RT 回读尾接；主体为 rd_view.cpp 帧提交调度(2D/3D 批合并、GS 状态查找、状态缓存去重、延迟 2D、漩涡蒙版三阶段、主相机投票与阴影投射体、FB 纹理快照、FG5/7/8/9/10 性能探针与 AFail 双遍)，以及 rd_water_vk.inc 水面渲染(2048 海底/岸线/水面高度/旅行时四图后台构建+WAT1 文件缓存、Felzenszwalb 距离变换、3 级 Tessendorf 海洋 FFT 乒乓、障碍物衍射/Eikonal 到达场/沙滩连通分量/反射波与浪花粒子模拟及整套 Vulkan 资源生命周期)
