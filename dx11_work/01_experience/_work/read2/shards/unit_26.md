START	unit_26	2026-12-20 18:24:16
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	151504-151872	ok	dev_console.cpp：开发者控制台，命令文件 warp/mc/where 指令，独立命令线程+互斥量挂起跳转，挂钩区域更新函数两阶段 DCALL 切场景
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/dev/dev_console.cpp	151504-151872	开发者控制台 v1：读 PS2X_DEV_CMD 命令文件，warp <stage> [spawn] 切场景、mc boy/girl 选主角、where 查当前场景；命令线程 200ms 轮询；s_warpMutex 保护 PendingWarp；挂到 0x004DE1A4 areaUpdate，先 DCALL 0x0020C378 新场景再 DCALL 0x00208BF4 过渡；shutdown 先置停标志再 join
FINDING	dev_console 命令线程默认禁用：仅当环境变量 PS2X_DEV_CMD 非空才启用命令文件轮询，否则日志提示 command file disabled（151684-151693）；命令线程 200ms sleep 轮询文件偏移增量（151739）
FINDING	warp 跳转经两阶段伪调用完成：s_warpState 枚举 Idle/CallingC378/Calling8BF4，保存 entry ra/sp，sp 减 0x80 写 stage/spawn 字符串入栈，$a0=sp、$a1=sp+0x20，依次 DCALL 0x0020C378 与 0x00208BF4，恢复 sp/ra 后返回（151790-151842）
FINDING	防重复安装与线程回收：s_consoleInstalled exchange 守卫防重复 install；ps2xDevConsoleShutdown 先置 s_devConsoleStop 再 joinable() 守卫 join，不再 detach（151847-151869）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	151873-152184	ok	free_cam.cpp：自由相机，挂钩相机函数匹配返回地址与矩阵地址，右键鼠标视角+WASD/QE 平移，滚轮调速，互斥量保护状态
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/dev/free_cam.cpp	151873-152184	自由相机：env PS2X_FREECAM 非 0 即启用；hook 0x00406558，要求 RA=0x00359F30 且 a0 掩码 0x1FFFFFF==0x00785B70 主矩阵；读取 eye/fwd/up 向量；右键拖动改 yaw/pitch（最大俯仰 ±89°），WASD+QE 平移，Shift 4 倍速；滚轮 ×1.25 调速钳制 50-20000；s_fcMutex 保护；日志 1 秒节流
FINDING	freecam 默认开启：PS2X_FREECAM 环境变量未设或非 "0" 即启用，仅 "0" 关闭（152066-152073）；相机未被识别（cameraSeen=false）时 toggle 拒绝开启并记日志（152094-152098）
FINDING	dt 钳制防卡顿跳变：帧间隔 dt 钳在 [0, 0.1s]，避免暂停/卡顿后相机瞬移；默认速度 600，Shift 加速 4 倍，滚轮速度倍率 1.25^steps（152004-152026）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	152185-152217	ok	free_cam.h：自由相机公共头文件，声明 Ps2FreeCamInfo 结构与 install/enabled/active/toggle/输入/查询接口
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/dev/free_cam.h	152185-152217	自由相机头文件：Ps2FreeCamInfo{enabled,active,cameraSeen,pos[3],fwd[3],speed=600}；前向声明 PS2Runtime；导出 ps2xFreeCamInstall/Enabled/Active/Toggle/SetKeys/SetRmb/AddMouseDelta/AddWheel/WantsRelativeMouse/GetInfo
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	152218-152676	ok	DiagSampler.h：诊断采样器，帧转储/统计/线程内存 IO 采样，环境变量开关，FNV-1a 帧哈希与非黑像素比例
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/diag/DiagSampler.h	152218-152676	DiagSampler::onFrame 逐帧诊断：PS2X_FRAME_DUMP 目录按 PS2X_FRAME_DUMP_EVERY(默认60)/MAX(默认20) 转储窗口帧与 frame1/frame2/dispfb1/dispfb2 原始 FB（FBP 去重，ReadVram 按 baseBlock=fbp*32、rawW=fbw*64、rawH=448）；PS2X_STATS 每秒记 fps/vblank/gif 包/每 FBP 图元/PMODE/DISPLAY 参数/非黑比；PS2X_SAMPLER 每秒记线程快照、padBuf(0x784D40/0x784DC0)、IO 速率(sg2/dbc/cid1/mc)；PS2X_GS_VRAM_DUMP 支持 tick:/mc/cid1:/cross(25s) 触发一次性转储
FINDING	帧转储按 FBP 去重：unordered_set<uint32_t> dumpedFbps 跳过重复帧缓冲；非 PSMCT32(0) 的 FB 会记日志警告 PSM 编号（152453-152467）
FINDING	统计计数器用 exchange(0) 每秒清零：gif 包/图元/mscal/sg2/dbc/cid1/mc 均为原子计数，采样时取差值并复位；stats 输出含 DISPLAY1/2 的宽(dw)、高(dh)、magh 缩放位（152525-152580）
FINDING	硬编码嘉宾内存探针：采样器读 0x635544、0x649DB0+0x19、padBufA/B、guestPadStruct 指针(0x649728 处)与按钮字(+0x0C)，地址均带 PS2_RAM_SIZE 边界检查（152627-152653）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	152677-152866	ok	game_overrides.cpp：游戏覆盖注册表，描述符按 elf 名/入口/CRC32 匹配后回调应用，名字解析 syscall/stub
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/game_overrides.cpp	152677-152866	游戏覆盖注册表：AutoRegister 注册 Descriptor；registryMutex 保护 vector 注册表；bindAddressHandler 经 PS2_SYSCALL_LIST/PS2_STUB_LIST 宏按名解析 syscall/stub 并 replaceFunction；applyMatching 按 elfName(ASCII 大小写不敏感)、entry、crc32(需 fileCrcValid) 过滤后执行 apply 回调并计数
FINDING	覆盖描述符匹配三级条件：elfName 非空才比对（忽略大小写），entry 非 0 才比对，crc32 非 0 才比对且要求 CRC 校验有效；任一不满足跳过（152829-152848）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	152867-153677	ok	games_database.cpp：PS2 游戏 ID→标题静态映射表（数百款，多地区），getGameName 查表返回 nullptr
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/games_database.cpp	152867-153677	static unordered_map<string,string> gameDatabase 收录数百款 PS2 游戏（USA/Europe/Japan/Korea/Asia），key 为游戏编号（SLUS/SLES/SLPS/SLPM/SCUS/SCES/SCKS 等），value 为带地区后缀的标题；getGameName(gameId) 查表，未命中返回 nullptr；表内含占位编号条目（"?"、SLPS-99999、SLPM-99999、SLUS-00000、SCPS-12345、SLKA-00000 等）
FINDING	同一 ID 可映射多版本：如 SCUS-97104 同时挂 v1.00/v3.01、SCUS-97265 挂 v1.00/v2.01、SLES-50210 挂 v1.02/v2.00，说明映射表不区分版本号（152894-152895、153172-153173、153653-153654）
ARCLINE	C:\Users\nb\Desktop\新建文件夹 (2)\zhz3项目完整技术档案.md	153678-159383	ok	gs_cpu_backend.cpp：CPU 后端 GS 软件光栅化器，PSM 读写分发、CLUT 加载去重、上传日志、精灵/三角形快速路径、L2H 批量读取、呈现快照锁粒度优化
SRC	ApeEscape3_Recomp/PS2Recomp/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp	153678-159383	GS CPU 后端（全文已读完）：构造期按 PSM 注册 Read/Write 函数表；Initialize 要求 ≥4MiB VRAM 否则 throw；Submit 加锁后 DrawPrimitive 并统计 gsUs/prims/pixels；LoadClut 按 cld 状态机去重（cld4/5 cbp 相同跳过、effectiveCbp=0 跳过、不支持 cpsm 跳过），TN1 8 槽环形历史记录每次 CLUT 加载；4bit 16 项/8bit 256 项；CSM0 交换地址位 3/4；环境开关 PS2X_VERBOSE_LOG/PS2X_PROBE_GS/PS2X_GS_HO2/PS2X_GS_CLUT32_SWIZZLE/PS2X_VK_SELFTEST/PS2X_UPLOAD_LOG/PS2X_GS_UPLOAD_DUMP/PS2X_GS_L2H_FAST/PS2X_GS_L2H_VERIFY/PS2X_GS_PRESENT_FALLBACK
FINDING	CLUT 加载去重与诊断：cld=0/6/7 直接跳过；cld=2/3 记录 cbp；cld=4/5 若 cbp 与已存相同则跳过并记 "skipped(cld=4,cbp same)"；TN1 环形缓冲 8 条记录含 seq/cld/cbp/cpsm/csm/csa/psm/entryCount/首项写入/首项颜色/状态，ps2xTn1DumpClutHistory 逐条日志（154691-154735、154629-154689）
FINDING	性能热点内联优化：gsRoundClamped 用 (int)x+(frac≥0.5) 替代 libm lround（双线性路径约占 GS 时间 6%）；lerpChannel 强制内联（4 个 out-of-line 调用约占 GS 时间 11%）；thread_local 256 项按图元纪元失效的纹素缓存，反馈绘制（贴图基址别名帧/Z 缓冲）时绕过（154018-154025、154302-154326）
FINDING	显示尺寸解码：outWidth=(dw+1)/(magh+1)，outHeight=dh+1；896 内隔行高度折半；宽/高 <64 回退默认 640x448；上限钳制 640x512（154343-154362）
FINDING	精灵多条快速路径（老机优化）：CX 页对齐直填（矩形 64x32 页对齐、CT32、无雾/DATE/ABE/FBA，按页 2048 字 fill_n/memcpy，越界回退通用路径）；CM 1:1 CT32 纹素直拷；CQ/CV 1:1 双线性 blit（恒等混合或通用混合+深度测试+Z 写，预计算列 tap 表，fy=0 只做一维插值）；开关 PS2X_GS_PAGE_FAST / PS2X_GS_SPRITE_FAST 默认开（注释称 446 精灵验证像素 0 不符），PS2X_GS_SPRITE_VERIFY 可选开启预绘快照核对（156179-156205、156270-156446、156607-156671、156693-157034）
FINDING	大精灵失败位直方图：spanX*spanY≥20000 的精灵按 14 个失败条件（1:1、UV 整数、源在贴图内、wrap0/1、tex CT32、dest CT32、颜色恒等、ABE、ATE、深度、Z 写、雾、fbmsk、其他）分别计数并每秒日志（156520-156586）
FINDING	CT 签名耗时表：按精灵/三角形签名（桶尺寸、贴图 PSM/尺寸、lin、tfx、abe、alpha、ate/zte/ztst/zmsk/fbmsk/frame）汇总 calls/px/us，每 5 秒输出 Top10 与精灵/三角形 ms 合计后清零（156078-156150）
FINDING	主机上传日志（PS2X_UPLOAD_LOG=1|2）：direction=0 HOST→LOCAL 逐批累加字节和/非零标志；模式 2 按 dbp/psm/w/h 类键统计跳过项，仅打印预览区间(0x2e40-0x3040/0x3240-0x3440/0x3640-0x3740)或 ≥128x128 大块，排除 16x16/8x2 小块；行数上限 3000(模式2)/800(模式1)，每 2 秒输出汇总(总数/总字节/全零上传数/跳过类直方图)（158107-158305、158333-158343）
FINDING	上传转储与固定地址：PS2X_GS_UPLOAD_DUMP=1 时累积上传 payload（上限 8MiB、最多 64 份）落盘 logs/gs/upload_NNN_dbp…bin 并记 CRC32；dbp=10752/10784 首份固定上传一次性 dump；UploadImage 批量路径按 PSM kind 调 GSMem::UploadStream，IU 探针 ps2_iu_rec 记录字节与 rdtsc 周期（158107-158137、158355-158486）
FINDING	L2H 批量平铺读取（FIX-RD74）：l2hReadRowTiled 按导出页表（C32/C16/C16S/P8）整行 memcpy，env PS2X_GS_L2H_FAST 关则回退逐像素旧路径，PS2X_GS_L2H_VERIFY 开启时新旧缓冲 memcmp 核对、5 秒输出 ok/bad 计数、不符最多记 20 条并回退旧缓冲（158608-158903）
FINDING	提交/呈现锁粒度优化：Present 先在后端锁内 SnapshotVram，再用 thread_local 快照后端做显示转换，不持生产者光栅锁；CopyFrameToHostRgba 优先走 PERF-GR 逐行 ReadRow 批量读，避免每像素一次间接 ReadVramUnlocked（旧路径 640x448 约 5ms/帧）（158900-159050、159123-159146）
FINDING	无显示/不支持 PSM 错误通知：无有效 DISPFB/DISPLAY 时边沿触发 ps2xRendererFailureNotice，寄存器转储限流为每 60 空帧一行；不支持的显示 PSM 按编号去重通知一次；Present 失败恢复后 ps2xRendererFailureRecovered 解除闭锁（159102-159117、159171-159209）
FINDING	呈现回退与双 CRT 合成：PS2X_GS_PRESENT_FALLBACK=1 时当前帧非黑像素 ≤256 则从 contextFrames 候选中换一张非黑帧；双 CRT 按 PMODE mmod/amod/alp 合成，SLBG 决定背景，隔行按 oddField 取场；ps2xDumpVramAndState 落盘 VRAM bin + 256 项 CLUT txt（159211-159317、159320-159373）
FINDING	三角形遍历双精度行跨度：边缘函数 w0/w1/w2 在 double 下求解每行 xs/xe 区间，误差裕度 4e-6*|kd|*(|a|rx+|b|ry)+1e-4，区间外像素直接排除；PS2X_GS_HO2=0 关闭该跨度优化回退逐像素浮点测试（157866-157926）
FINDING	gs_cpu_backend 内无持久异步 worker 线程：并发仅靠 thread_local 临时缓冲（纹素缓存/旧 L2H 缓冲/行缓冲/VRAM 快照/快照后端）；本分片唯一独立线程是 dev_console 的命令线程（join 回收，非 detach）（154325-154326、158862、159017、159128-159134、151847-151869）
SUMMARY	unit_26	355400	355393	7	0
