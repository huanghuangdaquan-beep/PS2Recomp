$ErrorActionPreference='Stop'
$src='C:\Users\nb\Desktop\新建文件夹 (2)'
$work='C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience\_work'
$files=Get-ChildItem -LiteralPath $src -Recurse -Filter *.md

$families=[ordered]@{
  F1_perf    = @('核显','集显','iGPU','无独显','纯CPU','软件光栅','多线程光栅','AVX2','SIMD','帧率','卡顿','掉帧','软件渲染','soft raster','software raster','multithread','FPS','stutter')
  F2_opengl  = @('OpenGL','GLSL','VBO','VAO','FBO','PBO','glReadPixels','WGL','GL_TEXTURE','swapbuffer','glDrawArrays','交换缓冲','glsl','glDrawElements')
  F3_mem     = @('共享内存','统一内存','UMA','带宽','PCIe','拷贝','上传','readback','读回','4MiB','回拷','memcpy','read back','上传带宽','双向拷贝')
  F4_batch   = @('draw call','drawcall','提交次数','合批','batch','flush','环形缓冲','状态切换','驱动开销','batching','ring buffer','批处理','draw-call')
  F5_dma     = @('VIF1','VIF0','DMA','卡死','死锁','deadlock','hang','线程','中断','等待循环','VIF','dmac','死锁')
  F6_vu      = @('VU1','VU0','microcode','微码','XGKICK','XTOP','XITOP','上通路','下通路','UPPER','LOWER','VU')
  F7_dx11    = @('UAV','SRV','RWStructuredBuffer','脏页','脏矩形','Present','Flip','回拷','D3D11','DX11','StructuredBuffer','ID3D11','IDXGIFactory')
}

# compile case-insensitive regex per family
$rx=@{}
foreach($k in $families.Keys){
  $alt=($families[$k] | ForEach-Object { [regex]::Escape($_) }) -join '|'
  $rx[$k]=[regex]::new($alt,[System.Text.RegularExpressions.RegexOptions]::IgnoreCase)
}

$summary=[ordered]@{}
$hitLines=@{}
foreach($k in $families.Keys){ $hitLines[$k]=New-Object System.Collections.Generic.List[object] }

foreach($f in $files){
  $text=[System.IO.File]::ReadAllText($f.FullName,[System.Text.Encoding]::UTF8)
  $lines=$text -split "`r?`n"
  foreach($k in $families.Keys){
    $matchCount=0
    $lineNo=0
    foreach($ln in $lines){
      $lineNo++
      if($rx[$k].IsMatch($ln)){
        $matchCount++
        if($hitLines[$k].Count -lt 4000){
          $hitLines[$k].Add([pscustomobject]@{File=$f.Name;Line=$lineNo;Text=$ln.Trim()})
        }
      }
    }
    if($matchCount -gt 0){
      if(-not $summary.Contains($k)){ $summary[$k]=[ordered]@{Files=0;Hits=0;ByFile=@()} }
      $summary[$k].Files++
      $summary[$k].Hits+=$matchCount
      $summary[$k].ByFile+=[pscustomobject]@{File=$f.Name;Hits=$matchCount}
    }
  }
}

$out=[ordered]@{ Generated=(Get-Date -Format 's'); TotalFiles=$files.Count; Families=@{} }
foreach($k in $families.Keys){
  $by=$summary[$k].ByFile | Sort-Object Hits -Descending
  $out.Families[$k]=[ordered]@{
    Files=$summary[$k].Files
    Hits=$summary[$k].Hits
    Top=($by | Select-Object -First 25 | ForEach-Object { "$($_.File)|$($_.Hits)" })
  }
  # dump full hit lines
  $hitLines[$k] | ForEach-Object { "$($_.File):$($_.Line): $($_.Text)" } |
    Set-Content -LiteralPath (Join-Path $work "round2_$k.txt") -Encoding UTF8
}
$out | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $work 'round2_families.json') -Encoding UTF8

foreach($k in $families.Keys){
  "{0}: files={1} hits={2}" -f $k,$out.Families[$k].Files,$out.Families[$k].Hits
}
