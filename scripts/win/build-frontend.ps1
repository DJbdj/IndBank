<#
  生产构建（Windows 侧）。产物: frontend/dist
  用法: powershell -File scripts\win\build-frontend.ps1
#>
$ErrorActionPreference = 'Stop'

$Root     = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Frontend = Join-Path $Root 'frontend'

Set-Location $Frontend

Write-Host '=== IndBank 前端生产构建 ===' -ForegroundColor Cyan
bun install --frozen-lockfile

Write-Host "`n--- TypeScript 类型检查 ---" -ForegroundColor DarkCyan
bun run typecheck
if ($LASTEXITCODE -ne 0) { throw 'TypeScript 类型检查失败' }

Write-Host "`n--- 单元测试 ---" -ForegroundColor DarkCyan
bun run test
if ($LASTEXITCODE -ne 0) { throw '单元测试失败' }

Write-Host "`n--- Vite 构建 ---" -ForegroundColor DarkCyan
bun run build
if ($LASTEXITCODE -ne 0) { throw '构建失败' }

Write-Host "`n[OK] 构建完成: frontend\dist" -ForegroundColor Green
Get-ChildItem (Join-Path $Frontend 'dist') | Format-Table Name, Length -AutoSize
