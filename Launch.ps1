$ErrorActionPreference = 'Stop'
$version = 'HP2VR v0.13'
$root = Split-Path $PSScriptRoot
$sys = Join-Path $root 'system'
Set-Location -LiteralPath $sys
[Environment]::CurrentDirectory = $sys
foreach($item in 'Game.exe','UCC.exe','HGame.u','Default.ini','IpDrv.u'){
  if(!(Test-Path -LiteralPath $item)){throw "Missing file $item"}
}

$encoding = [Text.Encoding]::GetEncoding(28591)
$pkg     = Join-Path $root 'HP2Controls'
$classes = Join-Path $pkg 'Classes'
$src     = Join-Path $PSScriptRoot 'HP2Controls\Classes'
$marker  = Join-Path $pkg 'HP2VR.generated'
$iniName = 'HP2ControlsVR.ini'
$ini     = Join-Path $sys $iniName
$pkgU    = Join-Path $sys 'HP2Controls.u'
$log     = Join-Path $PSScriptRoot 'UCC-build.log'

# --- Default.ini ---------------------------------------------------------
$cfg = [IO.File]::ReadAllText((Join-Path $sys 'Default.ini'),$encoding)
if($cfg -notmatch '(?im)^Console=HGame\.HPConsole\s*$' -or $cfg -notmatch '(?im)^EditPackages=M212Share\s*$'){
  throw 'Unrecognized HP2 Extended Default.ini.'
}

# M212 keeps its INI files in Documents\<UserFolder> (see [Core.System] UserFolder).
# A relative -ini= can be resolved there; if the file is missing the engine silently
# copies Default.ini instead, which is why HP2Controls was never compiled in 0.2.
$userName = 'Harry - Coding Evolved'
if($cfg -match '(?im)^\s*UserFolder\s*=\s*"?([^"\r\n]+?)"?\s*$'){ $userName = $Matches[1] }
$userDir = $null
$docs = [Environment]::GetFolderPath('MyDocuments')
if($docs){ $userDir = Join-Path $docs $userName }

function Write-GameIni([string]$text){
  [IO.File]::WriteAllText($ini,$text,$encoding)
  if($userDir){
    if(!(Test-Path -LiteralPath $userDir)){ New-Item -ItemType Directory -Path $userDir -Force | Out-Null }
    [IO.File]::WriteAllText((Join-Path $userDir $iniName),$text,$encoding)
  }
}

# --- Install / sync the UnrealScript package -----------------------------
if(!(Test-Path -LiteralPath $marker)){
  foreach($item in $pkg,$pkgU){
    if(Test-Path -LiteralPath $item){throw "Existing file preserved $item (not created by HP2VR, move it away first)"}
  }
}
New-Item -ItemType Directory -Path $classes -Force | Out-Null
$rebuild = $false
if(!(Test-Path -LiteralPath $marker) -or ((Get-Content -LiteralPath $marker -Raw).Trim() -ne $version)){ $rebuild = $true }
$models = Join-Path $pkg 'Models'
New-Item -ItemType Directory -Path $models -Force | Out-Null
$files = @(Get-ChildItem -LiteralPath $src -Filter '*.uc' | ForEach-Object { ,@($_,$classes) })
$files += @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'HP2Controls\Models') -Filter '*.psk' -ErrorAction SilentlyContinue | ForEach-Object { ,@($_,$models) })
$files += @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'HP2Controls\Models') -Filter '*.psa' -ErrorAction SilentlyContinue | ForEach-Object { ,@($_,$models) })
$files += @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'HP2Controls\Models') -Filter '*.bmp' -ErrorAction SilentlyContinue | ForEach-Object { ,@($_,$models) })
foreach($pair in $files){
  $f = $pair[0]
  $dst = Join-Path $pair[1] $f.Name
  if(!(Test-Path -LiteralPath $dst) -or (Get-FileHash -LiteralPath $dst).Hash -ne (Get-FileHash -LiteralPath $f.FullName).Hash){
    Copy-Item -LiteralPath $f.FullName -Destination $dst -Force
    $rebuild = $true
  }
}
Set-Content -LiteralPath $marker -Value $version
if($rebuild -and (Test-Path -LiteralPath $pkgU)){ Remove-Item -LiteralPath $pkgU -Force }

# --- Build HP2Controls.u -------------------------------------------------
function Invoke-Ucc([string[]]$ArgList){
  $head = "==== UCC.exe $($ArgList -join ' ') ===="
  Add-Content -LiteralPath $log -Value $head
  Write-Host $head
  $old = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  # UCC.exe's manifest asks for admin rights it does not need; without this a normal double-click cannot start it.
  $env:__COMPAT_LAYER = 'RunAsInvoker'
  & (Join-Path $sys 'UCC.exe') @ArgList 2>&1 | ForEach-Object {
    $line = "$_"
    Add-Content -LiteralPath $log -Value $line
    Write-Host $line
  }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  return $code
}

if(!(Test-Path -LiteralPath $pkgU)){
  $build = $cfg -replace '(?im)^EditPackages=M212Share\r?$',"EditPackages=M212Share`r`nEditPackages=IpDrv`r`nEditPackages=HP2Controls`r"
  Write-GameIni $build
  Set-Content -LiteralPath $log -Value "$version build log"
  $code = Invoke-Ucc @('make',"-ini=$iniName","-defini=$iniName",'-unattended')

  if(!(Test-Path -LiteralPath $pkgU) -and !(Select-String -LiteralPath $log -Pattern '-HP2Controls-' -SimpleMatch -Quiet)){
    # -ini= was ignored: UCC used its own UCC.ini. Retry with a temporary UCC.ini, then restore.
    $backups = @()
    foreach($d in @($sys,$userDir)){
      if(!$d){continue}
      $u = Join-Path $d 'UCC.ini'
      $b = "$u.hp2vr-backup"
      if(Test-Path -LiteralPath $u){ Copy-Item -LiteralPath $u -Destination $b -Force; $backups += ,@($u,$b) } else { $backups += ,@($u,$null) }
      [IO.File]::WriteAllText($u,$build,$encoding)
    }
    try { $code = Invoke-Ucc @('make','-unattended') }
    finally {
      foreach($p in $backups){
        if($p[1]){ Move-Item -LiteralPath $p[1] -Destination $p[0] -Force } else { Remove-Item -LiteralPath $p[0] -Force -ErrorAction SilentlyContinue }
      }
    }
  }

  if(!(Test-Path -LiteralPath $pkgU)){
    Write-Host ''
    Write-Host '---- First errors ----' -ForegroundColor Yellow
    $logs = @($log,(Join-Path $sys 'UCC.log'))
    if($userDir){ $logs += (Join-Path $userDir 'UCC.log') }
    foreach($l in $logs){
      if(Test-Path -LiteralPath $l){
        Select-String -LiteralPath $l -Pattern 'error|Failed|Unrecognized|Bad|missing' | Select-Object -First 8 | ForEach-Object { Write-Host "$($l): $($_.Line)" }
      }
    }
    if(!(Select-String -LiteralPath $log -Pattern '-HP2Controls-' -SimpleMatch -Quiet)){
      throw "Compilation failed: UCC never reached HP2Controls (exit $code). Send HP2VR\UCC-build.log and system\UCC.log."
    }
    throw "Compilation failed (exit $code). Check the first error in HP2VR\UCC-build.log and system\UCC.log."
  }
  Write-Host 'HP2Controls.u built.' -ForegroundColor Green
}

# --- Runtime configuration and launch ------------------------------------
$run = $cfg -replace '(?im)^Console=HGame\.HPConsole\r?$',"Console=HP2Controls.VRConsole`r"
$run = $run -replace '(?im)^WindowedRenderDevice=.*$',"WindowedRenderDevice=ICBINDx11Drv.ICBINDx11RenderDevice`r"
# Uncapped and without VSync, as in the game's own Game.ini (VR stayed near 55 frames a second without these).
# 4x anti-aliasing instead of the renderer's own 8x: each eye has more than twice the pixels of 0.1. Texture filtering is 16x already.
$run = $run -replace '(?im)^\[WinDrv\.WindowsClient\]\r?$',"[WinDrv.WindowsClient]`r`nFrameRateLimit=0`r"
if($run -notmatch '(?im)^\[ICBINDx11Drv\.ICBINDx11RenderDevice\]'){ $run += "`r`n[ICBINDx11Drv.ICBINDx11RenderDevice]`r`nUseVSync=False`r`nNumAASamples=4`r`n" }
Write-GameIni $run

# A second companion cannot create its overlay and exits, so close leftovers first.
Get-Process HP2VR -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Milliseconds 300
# Files an elevated run created are not writable by the non-elevated companion; remove them.
foreach($f in 'HP2VR.old.exe','hp2vrhook.old.dll','HP2VR.log','HP2VR-frame.bmp'){ Remove-Item -LiteralPath (Join-Path $PSScriptRoot $f) -ErrorAction SilentlyContinue }
# Explorer starts Run.cmd without admin rights even when this script is elevated (see Run.cmd).
Start-Process -FilePath explorer.exe -ArgumentList ('"' + (Join-Path $PSScriptRoot 'Run.cmd') + '"')
Write-Host 'Started HP2VR.exe and Game.exe. Companion output: HP2VR\HP2VR.log'
