$ErrorActionPreference = 'Stop'
$w = 'C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience'

# 首轮已读独立文档的一句话要点（不引用分片 FINDING）
$manual = [ordered]@{
  '01-ideas.md' = '空白阶段模板（思路/候选思路表），无实质结论'
  '02-interpretation.md' = '空白理解模板（原话/翻译/歧义裁决），无实质结论'
  '03-risks.md' = '空白事前验尸模板（错误/触发条件/预案），无实质结论'
  '04-brief.md' = '空白任务书模板（背景/事实/方案/回滚/DoD），无实质结论'
  'ARQUITECTURA.md' = '架构说明：EE 静态重编译、VU1 预编译微码、GL 硬件后端、IOP IRX 预编译+HLE、SPU2/手柄/记忆卡/MPEG 原生服务；traces 默认 OFF'
  'MEMORY_CARD.md' = '记忆卡格式事实：8MB=16384 页、528B/页(512 数据+16 ECC)、簇 2 页；DBCMAN RPC 0x80001300、MC2 socket 0x8000131C；4 项 IOP 修复；回归 555/555'
  'adding-a-game.md' = '通用加游戏 8 步流水线；管线/工具/启动器与游戏无关；override 按游戏注册；playable 仅当脚本化流程在 AMD+NVIDIA 到达 gameplay 且画面正确'
  'architecture.md' = '上游分层：EE 静态重编译约 6.4k 函数、VU1 预编译微码+解释器兜底、GL 硬件后端、IOP IRX 预编译+HLE、SPU2/手柄/记忆卡/MPEG 原生服务'
  'audio-standalone-mods-2026-10-26.md' = 'patch24 主音量饱和(24 声×14bit 中间量回绕/极性反转)；patch25 gow-native.boot；重采样队列快 5% 同时抬高音调'
  'build-and-run.md' = '工具链 MSVC 14.51/VS18 2026+CMake 4.3；6482 函数；迭代用 RelWithDebInfo；PCH 头改动全量重建 20-40min，仅 .cpp 改动秒级~1min；勿叠加构建；runner 窗口 640x448'
  'detail.md' = 'SDK 库状态表(647 函数全 ok)；音频稳定落后画面约 0.1s；各硬件层 100% 状态'
  'diagnostics.md' = '全量诊断环境变量清单：PS2X_TRACE_*、GOW_IO_HIST、GOW_GS_HW_*、GOW_MPEG_DIAG、GOW_AUDIO_*、GOW_WARP、EE diff tester、PCSX2 参照'
  'disc.md' = 'PAL SCES-53133 双层 UDF；DiscSource::openImage/openExtracted；.disc_layout/.disc_meta；运行时不读 ISO'
  'elf-and-recompilation.md' = '函数发现并集(JAL/J/数据指针/代码构造地址)6482；已修 FPU SQRT/RSQRT/DIV 零/非规范、64 位分支 BLEZ 等翻译缺陷；73 条自修改 NOP 实为 .data 普通 sw'
  'fmv.md' = 'libmpeg2 0.5.1；序列结束 0x000001B7/程序结束 0x000001B9；TEST.ZTE=0=无深度测试(误判 ZTST NEVER 冻帧)；音频落后 PTS 约 90ms；640×480 取上 448 行；逐顶点 aUVClamp；环回绕归一化'
  'gemini-helper.md' = 'agy/Gemini 只读辅助代理分工：大日志/反汇编检索、第二意见；禁改运行时代码/构建/跑游戏；headless 无权限'
  'gpu-performance-2026-10-30.md' = '1280×720 20.6Hz vs 640×360 32.7Hz；119 批/445 图元/帧、约 6900 驱动调用；UBO 192B 槽距 256B；持久环 512KB；自适应梯子阈值 92%/97%、15s 锁；DISCARD_DRAWS=1 达 59.6'
  'iop-changes.md' = '单池 first-fit 0x10000-0x1F0000；模块 start 走 IOP 线程；sceSifGetOtherData 拷贝；sysclib printf 格式化；SIO2/DS2 模型；RPC 线程化'
  'jp-edition-port-2026-10-29.md' = '每版本独立 funcmap/template/overrides；6094/6258 同尺寸 97.4%；位移 +4288B；工具 build_edition/remap/port_overrides'
  'jp-widescreen-patch-desync-2026-10-29.md' = '再发射指令补丁须按目标构建重推；美版值照搬跳进浮点常量 0x45000000 死锁；audit_patches.py 分 equal/shifted/other'
  'memory-card.md' = '.ps2 8MB=16384 页=8,650,752B；页 528B(512 数据+16 ECC)、簇 2 页；DBCMAN RPC 0x80001300、MC2 0x8000131C；4 项 IOP 修复；测试 555/555'
  'native-port.md' = '去模拟分层清单；GSTextureStore 取代 2.2k 行 GSCpuBackend；LOCAL→HOST 不建模(ConsumeLocalToHostBytes 返回 0)；CLUT 自 RT 为安全路径；硬件访问清单'
  'ps2-ports-review-2026-10-25.md' = 'VU1 worker 12.6-14.3ms 关键路径；IOP 混音约 14% EE；cop0 Count 停滞；IOP 堆不复用 1.5MB；原生块约 7 指令对；超块省 1-2ms/帧；clang-cl 100s vs MSVC 45-60min；/fp:fast 无 FMA'
  'runtime-changes.md' = 'COP0 Count 接 EE 时钟；原生 EE 定时器/DMA 请求/GS 显示服务；scratchpad 快路径；GS 中断 SIGNAL/FINISH；VU1 PCSX2 移植桥；2x 采样点半宿主像素；共享边 UV 放开'
  'saves.md' = '静态重编译无法 savestate(宿主栈/worker 线程不可序列化)；存档=记忆卡副本；GOW_MC0/GOW_SAVES_DIR'
  'sound.md' = '989snd 经 LIBSD 原生；2MB 采样 RAM；ADMA 1KB 块 256L+256R 48kHz；输出延迟目标 100ms、超目标 +5% 快放；菜单 guest 钟快 3.7%；NAX 环半 abort'
  'switch.md' = 'raylib 5.5 PLATFORM=SDL；SSE→NEON sse2neon；Switch 无音频后端；桌面标题约 2.4% 实速；32MB guest+32MB 函数表'
  'translations.md' = 'text_sha1 门禁；代码相同民间翻译可接受；代码不同区域盘不支持；改 .text 的翻译不支持'
  'visual-audit.md' = '边缘条带(2x 边缘处理)；墙面楔形阴影根因 VU1 裁剪标志；调色板缓存键缺 cbp(游戏正常行为)；UV 条带竖条/缺口字'
  'vu1-native-flags.md' = 'VU1 标志 4 周期(kFmacLatency)跨块延迟；阴影体积两遍；旧模型 62.7ms→本模型 77-79ms；3.3-3.6ns/VU1 周期；失配率 Olympus 0.96%/Cliffs 0.016%/Desert 0.42%'
  'zhz3项目完整技术档案.md' = '21.7MB 总档案，内嵌 883 份文档全文(第2篇)+各轮报告/源码转储；本批结论散见 unit_08..45 各分片 FINDING'
}

$shardMap = Get-Content "$w\_work\shard_doc_map.json" -Raw | ConvertFrom-Json
$placeholder = '详见档案第2篇内嵌全文'

function Sanitize([string]$s){
  if([string]::IsNullOrWhiteSpace($s)){ return '' }
  $s = $s -replace '\|','/'
  $s = $s.Trim()
  if($s.Length -gt 170){ $s = $s.Substring(0,167) + '…' }
  return $s
}

$targets = @('coverage_665.md','coverage_665_verified.md')
foreach($t in $targets){
  $path = Join-Path $w $t
  $lines = [System.IO.File]::ReadAllLines($path)
  $filled = 0; $still = @()
  for($i=0; $i -lt $lines.Count; $i++){
    if($lines[$i] -notmatch $placeholder){ continue }
    $p = $lines[$i] -split '\|'
    $name = $p[2].Trim()
    $note = ''
    if($manual.Contains($name)){ $note = Sanitize $manual[$name] }
    elseif($shardMap.PSObject.Properties.Name -contains $name){ $note = Sanitize $shardMap.$name }
    if([string]::IsNullOrWhiteSpace($note)){ $still += $name; continue }
    $p[8] = ' ' + $note + ' '
    $lines[$i] = ($p -join '|')
    $filled++
  }
  [System.IO.File]::WriteAllLines($path, $lines, (New-Object System.Text.UTF8Encoding($false)))
  "$t : filled=$filled stillPlaceholder=$($still.Count)"
  if($still.Count){ $still | ForEach-Object { "  未补: $_" } }
}
