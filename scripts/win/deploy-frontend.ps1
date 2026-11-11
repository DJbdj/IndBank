<#
  构建并把静态产物部署到 WSL，由 Drogon 同源提供服务。
  对应规划要求："生产构建后可采用同源部署，减少跨域配置"，
  且"不要求为了运行这些静态页面而额外常驻 Bun 或 Node.js 服务"。

  用法: powershell -File scripts\win\deploy-frontend.ps1
#>
$ErrorActionPreference = 'Stop'

$Root   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Distro = 'kali-linux'

& (Join-Path $Root 'scripts\win\build-frontend.ps1')

Write-Host "`n=== 部署到 WSL ===" -ForegroundColor Cyan

$wslHome = (wsl -d $Distro -e bash -lc 'echo $HOME').Trim()
$target  = "$wslHome/deploy/indbank/www"
$dist    = Join-Path $Root 'frontend\dist'

wsl -d $Distro -e bash -lc "mkdir -p '$target' && rm -rf '$target'/*"

# 用 tar 管道跨系统拷贝，比逐文件 cp 快得多
Push-Location $dist
tar -cf - . | wsl -d $Distro -e bash -lc "tar -xf - -C '$target'"
Pop-Location

Write-Host "`n[OK] 已部署到 WSL: $target" -ForegroundColor Green
Write-Host ''
Write-Host '在 backend/config.json 的 app 段加入以下配置后重启后端:' -ForegroundColor Yellow
Write-Host "    `"document_root`": `"$target`","
Write-Host ''
Write-Host 'TODO(第15周): SPA 深链接需要 404 回退到 index.html，' -ForegroundColor Yellow
Write-Host '              否则刷新 /portal/accounts 会 404。见 docs/环境说明.md' -ForegroundColor Yellow
