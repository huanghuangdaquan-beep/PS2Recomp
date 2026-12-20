$ErrorActionPreference = 'Stop'
$w = 'C:\Users\nb\Desktop\ps2recomp\dx11_work\01_experience'
$shardDir = "$w\_work\read2\shards"

# map: doc base name -> first finding text (or arcline note)
$map = @{}
$arcNote = @{}
Get-ChildItem $shardDir -Filter unit_*.md | ForEach-Object {
  $lastArc = ''
  foreach($line in [System.IO.File]::ReadLines($_.FullName)){
    if($line -match '^ARCLINE\t'){
      $f = $line -split "`t"
      if($f.Count -ge 5){ $lastArc = $f[4].Trim() }
      $arcNote[$_.Name] = $lastArc
    }
    elseif($line -match '^DOC\t'){
      $f = $line -split "`t"
      if($f.Count -ge 3){
        $doc = $f[1].Trim()
        if($doc -match '_diag/(.+?)\.md'){ $base = $Matches[1] + '.md' } else { $base = $doc }
        $finding = if($f.Count -ge 4){ $f[3].Trim() } else { '' }
        if(-not $map.ContainsKey($base)){
          if([string]::IsNullOrWhiteSpace($finding)){ $finding = $lastArc }
          $map[$base] = $finding
        }
      }
    }
  }
}
$map | ConvertTo-Json -Depth 3 | Set-Content "$w\_work\shard_doc_map.json" -Encoding UTF8
"docs mapped: $($map.Count)"
