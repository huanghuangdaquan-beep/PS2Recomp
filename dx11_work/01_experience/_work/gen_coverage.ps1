$ErrorActionPreference = 'Stop'
$w = 'C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience'
$wk = "$w\_work"

# 本轮确已通读全文（或合并文件内全文）的文件名；其余一律标否
$readFull = @(
  'architecture.md','ARQUITECTURA.md','memory-card.md','MEMORY_CARD.md','sound.md','fmv.md','saves.md',
  'switch.md','disc.md','ps2-ports-review-2026-10-25.md','jp-edition-port-2026-10-29.md',
  'jp-widescreen-patch-desync-2026-10-29.md','gpu-performance-2026-10-30.md','audio-standalone-mods-2026-10-26.md',
  'elf-and-recompilation.md','runtime-changes.md','iop-changes.md','visual-audit.md','diagnostics.md','native-port.md',
  'adding-a-game.md','vu1-native-flags.md','r5_summary.md','build-and-run.md','translations.md','gemini-helper.md',
  '2026-12-17.md','detail.md','01-ideas.md','02-interpretation.md','03-risks.md','04-brief.md'
)
# 仅读头部注释/部分，不计入通读
$partial = @('sec_4.1.txt','sec_4.2.txt')

function Get-Cat($n){
  if($n -match 'reply|回执|ack|receipt'){return '蜂群回执'}
  if($n -match 'prompt|任务书|brief'){return '提示词/任务书'}
  if($n -match 'evidence'){return '证据记录'}
  if($n -match 'audit|critic|review|attempt'){return '审计/复核'}
  if($n -match 'report|summary|handoff'){return '报告'}
  if($n -match 'ledger|state|status'){return '台账/状态'}
  if($n -match 'q\d+|part'){return '过程分段'}
  return '其他过程件'
}

$rows = Import-Csv "$wk\skeleton_md.csv"
# hash -> rep (first occurrence in order)
$rep = @{}
foreach($r in $rows){ if(-not $rep.ContainsKey($r.Hash)){ $rep[$r.Hash] = $r.Name } }

$sb = New-Object System.Text.StringBuilder
[void]$sb.AppendLine('# 全量覆盖清单（665 个 .md + r15_md_extract 20 文件）')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('> 口径：“已读=是”表示该文件全文已用工具完整读取并理解；“否”表示本轮未通读，未据此下结论。')
[void]$sb.AppendLine('> 字节级完全相同的副本：要点与其组代表一致，行内“重复组”列注明。')
[void]$sb.AppendLine('> 本清单由 _work\gen_coverage.ps1 依据磁盘元数据生成；要点列对未通读件仅标类别，不编造结论。')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('## 一、资料目录 665 个 .md')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('| 序号 | 文件名（与磁盘一致） | 字节数 | SHA256前12 | 重复组 | 已读 | 一句话要点 |')
[void]$sb.AppendLine('|---:|---|---:|---|---|:---:|---|')

$idx = 0; $readCount = 0; $unread = 0; $partCount = 0
foreach($r in $rows){
  $idx++
  $isRead = $readFull -contains $r.Name
  $isPart = $partial -contains $r.Name
  $grp = $rep[$r.Hash]
  if($grp -eq $r.Name){ $grpNote = '组代表' } else { $grpNote = "与 $grp 字节级相同（SHA256 一致），要点同该文件" }
  if($isRead){ $readCount++; $note = '已通读，要点并入主纪要/补篇' }
  elseif($isPart){ $partCount++; $note = '仅读头部注释/部分（未通读），不据此下结论' }
  else { $unread++; $note = "未通读（类别：$(Get-Cat $r.Name)），不据此下结论" }
  $status = if($isRead){'是'}else{'否'}
  [void]$sb.AppendLine(('| {0} | {1} | {2} | {3} | {4} | {5} | {6} |' -f $idx,$r.Name,$r.Size,$r.Hash,$grpNote,$status,$note))
}

[void]$sb.AppendLine('')
[void]$sb.AppendLine('## 二、r15_md_extract 子目录（20 文件）')
[void]$sb.AppendLine('')
[void]$sb.AppendLine('| 序号 | 文件名（与磁盘一致） | 字节数 | SHA256前12 | 重复组 | 已读 | 一句话要点 |')
[void]$sb.AppendLine('|---:|---|---:|---|---|:---:|---|')
$ex = Import-Csv "$wk\skeleton_extract.csv"
$eIdx=0; $eRead=0; $eUnread=0; $ePart=0
foreach($r in $ex){
  $eIdx++
  $isRead = $readFull -contains $r.Name
  $isPart = $partial -contains $r.Name
  if($isRead){$eRead++; $note='已通读，要点并入补篇'}
  elseif($isPart){$ePart++; $note='仅读头部注释/部分（未通读），不据此下结论'}
  else{$eUnread++; $note="未通读（源码转储件，类别：$(Get-Cat $r.Name)），不据此下结论"}
  $status = if($isRead){'是'}else{'否'}
  [void]$sb.AppendLine(('| {0} | {1} | {2} | {3} | 组代表 | {4} | {5} |' -f $eIdx,$r.Name,$r.Size,$r.Hash,$status,$note))
}

[void]$sb.AppendLine('')
[void]$sb.AppendLine('## 三、统计')
[void]$sb.AppendLine('')
[void]$sb.AppendLine(('- md 覆盖: {0}/665 (标“是” {1}; 仅读部分 {2}; 标“否”未通读 {3})' -f $idx,$readCount,$partCount,$unread))
[void]$sb.AppendLine(('- r15_md_extract: {0}/20 (标“是” {1}; 仅读部分 {2}; 标“否”未通读 {3})' -f $eIdx,$eRead,$ePart,$eUnread))
[void]$sb.AppendLine('- 未通读件未参与结论提炼；“已读=是”以本表为准。')

Set-Content -Path "$w\coverage_665.md" -Value $sb.ToString() -Encoding UTF8
"md=$idx read=$readCount unread=$unread ; extract=$eIdx eread=$eRead eunread=$eUnread"
