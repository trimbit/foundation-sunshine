# Lumen Overlay Patcher for Foundation Sunshine (Windows x64)
# Applies or reverts ONLY Lumen's sunshine.exe + assets\play\ on top of an existing
# AlkaidLab/foundation-sunshine installation without touching config or paired clients.
param(
  [ValidateSet("Install", "Uninstall", "Status")]
  [string]$Action = "Install",
  [string]$InstallDir = "",
  [switch]$Force,
  [switch]$NoPause
)

$ErrorActionPreference = "Stop"

$InnoAppId = "{B16E5C0D-7B8A-4E3B-9F1A-2D4C6E8F0A1B}_is1"
$BackupDirName = ".lumen-patch-backup"
$SelfUninstallerName = "uninstall-lumen-patch.bat"
$ScriptPath = $PSCommandPath
$ScriptDir = Split-Path -Parent $ScriptPath

function Pause-IfInteractive {
  if (-not $NoPause) {
    Write-Host ""
    Read-Host "Press Enter to close / 按回车键退出" | Out-Null
  }
}

function Test-IsAdmin {
  $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
  $principal = New-Object Security.Principal.WindowsPrincipal($identity)
  return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-FileSha256([string]$Path) {
  return (Get-FileHash -Path $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Find-SunshineInstall {
  $info = [pscustomobject]@{
    InstallDir     = ""
    DisplayVersion = ""
    Source         = ""
  }

  # 1. Explicit path argument
  if ($InstallDir) {
    $trimmed = $InstallDir.Trim().Trim('"').TrimEnd('\', '/')
    if (Test-Path (Join-Path $trimmed "sunshine.exe")) {
      $info.InstallDir = (Resolve-Path $trimmed).Path
      $info.Source = "argument"
    } else {
      throw "sunshine.exe not found in specified directory: $trimmed"
    }
  }

  # 2. If invoked from <InstallDir>\.lumen-patch-backup\lumen-patch.ps1
  if (-not $info.InstallDir) {
    $leaf = Split-Path -Leaf $ScriptDir
    if ($leaf -eq $BackupDirName) {
      $parent = Split-Path -Parent $ScriptDir
      if (Test-Path (Join-Path $parent "sunshine.exe")) {
        $info.InstallDir = (Resolve-Path $parent).Path
        $info.Source = "backup-dir"
      }
    }
  }

  # 3. Inno Setup Uninstall registry keys (64-bit & 32-bit views)
  $regPaths = @(
    "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\$InnoAppId",
    "HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\$InnoAppId"
  )
  foreach ($rp in $regPaths) {
    if (Test-Path $rp) {
      $item = Get-ItemProperty -Path $rp -ErrorAction SilentlyContinue
      if ($item) {
        if (-not $info.DisplayVersion -and $item.DisplayVersion) {
          $info.DisplayVersion = [string]$item.DisplayVersion
        }
        if (-not $info.InstallDir -and $item.InstallLocation) {
          $loc = ([string]$item.InstallLocation).Trim().Trim('"').TrimEnd('\', '/')
          if (Test-Path (Join-Path $loc "sunshine.exe")) {
            $info.InstallDir = (Resolve-Path $loc).Path
            $info.Source = "registry"
          }
        }
      }
    }
  }

  # 4. Default install paths
  if (-not $info.InstallDir) {
    foreach ($candidate in @("$env:ProgramFiles\Sunshine", "${env:ProgramFiles(x86)}\Sunshine")) {
      if ($candidate -and (Test-Path (Join-Path $candidate "sunshine.exe"))) {
        $info.InstallDir = (Resolve-Path $candidate).Path
        $info.Source = "default-path"
        break
      }
    }
  }

  # 5. Interactive fallback (e.g. Portable-x64 installation)
  if (-not $info.InstallDir) {
    if ($NoPause) {
      throw "Could not auto-detect Foundation Sunshine installation. Pass -InstallDir <path>."
    }
    Write-Host "Could not auto-detect Foundation Sunshine installation directory." -ForegroundColor Yellow
    Write-Host "未能自动找到 Foundation Sunshine 安装目录（便携版请手动指定）。" -ForegroundColor Yellow
    $inputPath = Read-Host "Enter Sunshine folder path (or drag folder here) / 请输入或拖入 Sunshine 目录"
    $trimmed = $inputPath.Trim().Trim('"').TrimEnd('\', '/')
    if (-not $trimmed -or -not (Test-Path (Join-Path $trimmed "sunshine.exe"))) {
      throw "sunshine.exe not found in: $trimmed"
    }
    $info.InstallDir = (Resolve-Path $trimmed).Path
    $info.Source = "prompt"
  }

  return $info
}

function Test-DirWritable([string]$DirPath) {
  try {
    $probe = Join-Path $DirPath (".lumen-write-test-" + [guid]::NewGuid().ToString("N"))
    [IO.File]::WriteAllText($probe, "")
    Remove-Item -Force $probe -ErrorAction SilentlyContinue
    return $true
  } catch {
    return $false
  }
}

function Get-SunshineService {
  foreach ($name in @("SunshineService", "sunshinesvc")) {
    $svc = Get-Service -Name $name -ErrorAction SilentlyContinue
    if ($svc) { return $svc }
  }
  return $null
}

function Ensure-ElevationIfNeeded([string]$TargetDir) {
  if ($Action -eq "Status" -or (Test-IsAdmin)) { return }
  $svc = Get-SunshineService
  $writable = Test-DirWritable $TargetDir
  if ($svc -or (-not $writable)) {
    Write-Host "Requesting Administrator privileges... / 正在请求管理员权限..." -ForegroundColor Cyan
    $argList = @(
      "-NoProfile",
      "-ExecutionPolicy", "Bypass",
      "-File", "`"$ScriptPath`"",
      "-Action", $Action,
      "-InstallDir", "`"$TargetDir`""
    )
    if ($Force) { $argList += "-Force" }
    if ($NoPause) { $argList += "-NoPause" }
    $proc = Start-Process -FilePath "powershell.exe" -ArgumentList $argList -Verb RunAs -Wait -PassThru
    exit $proc.ExitCode
  }
}

function Stop-SunshineRuntime([string]$TargetDir) {
  $state = [pscustomobject]@{
    ServiceName = ""
    WasRunning  = $false
  }

  $svc = Get-SunshineService
  if ($svc) {
    $state.ServiceName = $svc.Name
    if ($svc.Status -ne [ServiceProcess.ServiceControllerStatus]::Stopped) {
      $state.WasRunning = $true
      Write-Host "Stopping service $($svc.Name)... / 正在停止服务 $($svc.Name)..." -ForegroundColor Cyan
      try {
        Stop-Service -Name $svc.Name -Force -ErrorAction Stop
        $svc.WaitForStatus([ServiceProcess.ServiceControllerStatus]::Stopped, [TimeSpan]::FromSeconds(15))
      } catch {
        Write-Host "Warning: graceful service stop timed out, terminating sunshinesvc... / 优雅停止超时，强制结束服务进程..." -ForegroundColor Yellow
        Stop-Process -Name "sunshinesvc" -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 2
      }
    }
  }

  $targetExe = (Join-Path $TargetDir "sunshine.exe").ToLowerInvariant()
  $procs = @(Get-Process -Name "sunshine" -ErrorAction SilentlyContinue)
  foreach ($p in $procs) {
    $procPath = ""
    try { $procPath = $p.MainModule.FileName.ToLowerInvariant() } catch {}
    if (-not $procPath -or $procPath -eq $targetExe) {
      Write-Host "Stopping running sunshine.exe (PID $($p.Id))... / 正在结束占用中的 sunshine.exe..." -ForegroundColor Cyan
      Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    }
  }

  # Wait up to 10s for file handle release
  for ($i = 0; $i -lt 20; $i++) {
    $alive = @(Get-Process -Name "sunshine" -ErrorAction SilentlyContinue)
    if ($alive.Count -eq 0) { break }
    Start-Sleep -Milliseconds 500
  }

  return $state
}

function Start-SunshineRuntime($RuntimeState) {
  if ($RuntimeState -and $RuntimeState.WasRunning -and $RuntimeState.ServiceName) {
    Write-Host "Restarting service $($RuntimeState.ServiceName)... / 正在重新启动服务 $($RuntimeState.ServiceName)..." -ForegroundColor Cyan
    Start-Service -Name $RuntimeState.ServiceName -ErrorAction Continue
  }
}

function Show-Status([string]$TargetDir, [string]$DisplayVersion) {
  $backupDir = Join-Path $TargetDir $BackupDirName
  $stateFile = Join-Path $backupDir "state.json"
  Write-Host "Install directory / 安装目录: $TargetDir"
  if ($DisplayVersion) {
    Write-Host "Installed Foundation version / 已安装版本: $DisplayVersion"
  }
  if (Test-Path $stateFile) {
    $st = Get-Content -Raw -Encoding UTF8 -Path $stateFile | ConvertFrom-Json
    Write-Host "Lumen patch status / 补丁状态: INSTALLED / 已安装 ($($st.release_tag))" -ForegroundColor Green
    Write-Host "  Upstream base / 基线版本: $($st.upstream_tag)"
    Write-Host "  Patched at / 安装时间: $($st.installed_at)"
    Write-Host "  Original backup / 原版备份: $(Test-Path (Join-Path $backupDir 'sunshine.exe.orig'))"
  } else {
    Write-Host "Lumen patch status / 补丁状态: NOT INSTALLED / 未安装补丁" -ForegroundColor Yellow
  }
}

function Invoke-PatchInstall([string]$TargetDir, [string]$DisplayVersion) {
  $patchExe = Join-Path $ScriptDir "sunshine.exe"
  $patchPlay = Join-Path $ScriptDir "assets\play"
  $manifestPath = Join-Path $ScriptDir "patch-manifest.json"

  if (-not (Test-Path $patchExe)) {
    throw "Patch payload missing: $patchExe"
  }
  if (-not (Test-Path (Join-Path $patchPlay "index.html"))) {
    throw "Patch /play UI missing: $patchPlay\index.html"
  }

  $manifest = $null
  if (Test-Path $manifestPath) {
    $manifest = Get-Content -Raw -Encoding UTF8 -Path $manifestPath | ConvertFrom-Json
    if ($manifest.sunshine_exe_sha256) {
      $actualHash = Get-FileSha256 $patchExe
      if ($actualHash -ne $manifest.sunshine_exe_sha256.ToLowerInvariant()) {
        throw "SHA256 mismatch on patch sunshine.exe (expected $($manifest.sunshine_exe_sha256), got $actualHash). Re-download the patch zip."
      }
    }
  }

  Write-Host "Target directory / 目标目录: $TargetDir" -ForegroundColor Cyan
  if ($manifest) {
    Write-Host "Patch release / 补丁版本: $($manifest.release_tag) (base: $($manifest.upstream_tag))" -ForegroundColor Cyan
  }

  # Warn if installed Foundation Sunshine version differs from patch base
  if ($DisplayVersion -and $manifest -and $manifest.upstream_tag) {
    $expectedNorm = ($manifest.upstream_tag -replace '^v', '')
    $installedNorm = ($DisplayVersion -replace '^v', '')
    if (-not ($installedNorm.StartsWith($expectedNorm) -or $expectedNorm.StartsWith($installedNorm))) {
      Write-Host ""
      Write-Host "WARNING: Installed Foundation Sunshine version ($DisplayVersion) differs from this patch's upstream base ($($manifest.upstream_tag))." -ForegroundColor Yellow
      Write-Host "警告：本机已安装的 Foundation Sunshine 版本（$DisplayVersion）与本补丁基线（$($manifest.upstream_tag)）不一致。" -ForegroundColor Yellow
      Write-Host "For best compatibility, update Foundation Sunshine first or use the full WindowsInstaller.exe." -ForegroundColor Yellow
      if (-not $Force) {
        if ($NoPause) {
          throw "Version mismatch (re-run with -Force to override)."
        }
        $ans = Read-Host "Continue anyway? / 仍要继续吗？ [y/N]"
        if ($ans -notmatch '^(y|yes)$') {
          Write-Host "Aborted. / 已取消。"
          return
        }
      }
    }
  }

  $backupDir = Join-Path $TargetDir $BackupDirName
  $origBackup = Join-Path $backupDir "sunshine.exe.orig"
  $stateFile = Join-Path $backupDir "state.json"
  $targetExe = Join-Path $TargetDir "sunshine.exe"
  $targetPlay = Join-Path $TargetDir "assets\play"

  $prevPatchedHash = ""
  if (Test-Path $stateFile) {
    try {
      $prevState = Get-Content -Raw -Encoding UTF8 -Path $stateFile | ConvertFrom-Json
      if ($prevState.patched_sha256) {
        $prevPatchedHash = ([string]$prevState.patched_sha256).ToLowerInvariant()
      }
    } catch {}
  }

  $runtime = Stop-SunshineRuntime $TargetDir
  $patchedOk = $false
  try {
    New-Item -ItemType Directory -Force -Path $backupDir | Out-Null

    $currentExeHash = Get-FileSha256 $targetExe
    # Preserve the original upstream sunshine.exe on first patch, OR refresh the backup
    # if the user upgraded upstream Foundation Sunshine since the last patch.
    if ((-not (Test-Path $origBackup)) -or ($prevPatchedHash -and ($currentExeHash -ne $prevPatchedHash))) {
      Write-Host "Backing up original sunshine.exe -> $BackupDirName\sunshine.exe.orig ... / 正在备份原版 sunshine.exe..." -ForegroundColor Cyan
      Copy-Item -Force -Path $targetExe -Destination $origBackup
    } else {
      Write-Host "Existing original backup preserved. / 检测到已安装旧版补丁，保留最初的原版备份。" -ForegroundColor DarkGray
    }

    Write-Host "Applying sunshine.exe... / 正在写入增强版 sunshine.exe..." -ForegroundColor Cyan
    Copy-Item -Force -Path $patchExe -Destination $targetExe

    Write-Host "Applying assets\play\... / 正在写入 /play 网页端资源..." -ForegroundColor Cyan
    if (Test-Path $targetPlay) {
      Remove-Item -Recurse -Force -Path $targetPlay
    }
    New-Item -ItemType Directory -Force -Path $targetPlay | Out-Null
    Copy-Item -Recurse -Force -Path (Join-Path $patchPlay "*") -Destination $targetPlay

    # Save copy of patcher + standalone uninstaller inside install dir so users can
    # revert even after deleting the extracted zip folder.
    $installedPs1 = Join-Path $backupDir "lumen-patch.ps1"
    Copy-Item -Force -Path $ScriptPath -Destination $installedPs1
    $uninstBat = @"
@echo off
chcp 65001 >nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0$BackupDirName\lumen-patch.ps1" -Action Uninstall -InstallDir "%~dp0"
"@
    Set-Content -Path (Join-Path $TargetDir $SelfUninstallerName) -Value $uninstBat -Encoding ASCII

    $newState = [ordered]@{
      release_tag    = if ($manifest) { $manifest.release_tag } else { "custom" }
      upstream_tag   = if ($manifest) { $manifest.upstream_tag } else { "" }
      build_sha      = if ($manifest) { $manifest.build_sha } else { "" }
      patched_sha256 = (Get-FileSha256 $targetExe)
      orig_sha256    = (Get-FileSha256 $origBackup)
      installed_at   = (Get-Date).ToString("o")
    }
    $newState | ConvertTo-Json -Depth 4 | Set-Content -Path $stateFile -Encoding UTF8
    $patchedOk = $true
  } finally {
    if (-not $patchedOk -and (Test-Path $origBackup)) {
      Write-Host "Install failed; attempting to restore original sunshine.exe... / 安装失败，正在尝试回滚原版..." -ForegroundColor Red
      Copy-Item -Force -Path $origBackup -Destination $targetExe -ErrorAction SilentlyContinue
    }
    Start-SunshineRuntime $runtime
  }

  Write-Host ""
  Write-Host "Lumen patch applied successfully! / Lumen 增量补丁安装完成！" -ForegroundColor Green
  Write-Host "  - Web client / 网页客户端: https://<this-pc-ip>:47990/play"
  Write-Host "  - Revert anytime / 随时一键还原原版: $(Join-Path $TargetDir $SelfUninstallerName)"
  Write-Host "  - Config & Moonlight pairings were NOT modified. / 配置文件与配对状态均已保留。"
}

function Invoke-PatchUninstall([string]$TargetDir) {
  $backupDir = Join-Path $TargetDir $BackupDirName
  $origBackup = Join-Path $backupDir "sunshine.exe.orig"
  $targetExe = Join-Path $TargetDir "sunshine.exe"
  $targetPlay = Join-Path $TargetDir "assets\play"
  $selfBat = Join-Path $TargetDir $SelfUninstallerName

  if (-not (Test-Path $origBackup)) {
    throw "No original backup found at $origBackup. If you installed the full WindowsInstaller.exe, run upstream Foundation Sunshine's installer to switch back."
  }

  Write-Host "Target directory / 目标目录: $TargetDir" -ForegroundColor Cyan
  $runtime = Stop-SunshineRuntime $TargetDir
  try {
    Write-Host "Restoring original sunshine.exe... / 正在还原原版 sunshine.exe..." -ForegroundColor Cyan
    Copy-Item -Force -Path $origBackup -Destination $targetExe

    if (Test-Path $targetPlay) {
      Write-Host "Removing assets\play\... / 正在清理 /play 网页端资源..." -ForegroundColor Cyan
      Remove-Item -Recurse -Force -Path $targetPlay
    }

    Write-Host "Cleaning patch metadata... / 正在清理补丁备份文件..." -ForegroundColor Cyan
    Remove-Item -Recurse -Force -Path $backupDir -ErrorAction SilentlyContinue
    if (Test-Path $selfBat) {
      Remove-Item -Force -Path $selfBat -ErrorAction SilentlyContinue
    }
  } finally {
    Start-SunshineRuntime $runtime
  }

  Write-Host ""
  Write-Host "Lumen patch uninstalled; restored to upstream Foundation Sunshine! / 补丁已卸载，已无损还原为原版 Foundation Sunshine！" -ForegroundColor Green
  Write-Host "  - Config & Moonlight pairings were NOT modified. / 配置文件与配对状态均已保留。"
}

try {
  $found = Find-SunshineInstall
  Ensure-ElevationIfNeeded $found.InstallDir

  switch ($Action) {
    "Install"   { Invoke-PatchInstall $found.InstallDir $found.DisplayVersion }
    "Uninstall" { Invoke-PatchUninstall $found.InstallDir }
    "Status"    { Show-Status $found.InstallDir $found.DisplayVersion }
  }
} catch {
  Write-Host ""
  Write-Host "ERROR / 错误: $($_.Exception.Message)" -ForegroundColor Red
  Pause-IfInteractive
  exit 1
}

Pause-IfInteractive
