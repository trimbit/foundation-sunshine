# One-click updater for Windows hosts running our patched Lumen Foundation Sunshine.
# Downloads the latest Sunshine-Lumen WindowsInstaller.exe from hx258263787/foundation-sunshine
# and runs a silent in-place upgrade (preserving config & Moonlight client pairings).
#
# Usage (Administrator PowerShell):
#   .\update-lumen-win.ps1                 # Latest stable release
#   .\update-lumen-win.ps1 -IncludePrerelease
#   .\update-lumen-win.ps1 -Tag lumen-v2026.1204.13405.杂鱼
#   .\update-lumen-win.ps1 -Interactive    # Show Inno Setup wizard UI
param(
  [string]$Repo = "hx258263787/foundation-sunshine",
  [string]$Tag = "",
  [switch]$IncludePrerelease,
  [switch]$Interactive
)

$ErrorActionPreference = "Stop"

if ($Tag) {
  $apiUrl = "https://api.github.com/repos/$Repo/releases/tags/$([uri]::EscapeDataString($Tag))"
  $rel = Invoke-RestMethod -Uri $apiUrl -Headers @{ "User-Agent" = "lumen-updater" }
} elseif ($IncludePrerelease) {
  $rels = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases?per_page=10" -Headers @{ "User-Agent" = "lumen-updater" }
  $rel = $rels | Select-Object -First 1
} else {
  $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/releases/latest" -Headers @{ "User-Agent" = "lumen-updater" }
}

if (-not $rel) { throw "No matching release found in $Repo." }

$asset = $rel.assets | Where-Object { $_.name -match 'WindowsInstaller\.exe$' } | Select-Object -First 1
if (-not $asset) { throw "Release $($rel.tag_name) has no WindowsInstaller.exe asset." }

$dest = Join-Path $env:TEMP $asset.name
Write-Host "Downloading $($rel.tag_name) -> $dest ($([math]::Round($asset.size / 1MB, 1)) MB)..."
Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $dest

$args = if ($Interactive) { @() } else { @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-") }
Write-Host "Launching installer ($($args -join ' '))..."
$proc = Start-Process -FilePath $dest -ArgumentList $args -Wait -PassThru
if ($proc.ExitCode -ne 0) {
  throw "Installer exited with code $($proc.ExitCode)"
}
Write-Host "Successfully updated to $($rel.tag_name)."
