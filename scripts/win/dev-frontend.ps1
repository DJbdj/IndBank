<#
  启动前端开发服务器（Windows 侧）
  用法: powershell -File scripts\win\dev-frontend.ps1
#>
$ErrorActionPreference = 'Stop'

$Root     = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Frontend = Join-Path $Root 'frontend'

if (-not $env:OB_API_TARGET) { $env:OB_API_TARGET = 'http://127.0.0.1:8080' }

Write-Host ''
Write-Host '=== IndBank 前端开发服务器 ===' -ForegroundColor Cyan
Write-Host "仓库根目录 : $Root"
Write-Host "后端代理   : $env:OB_API_TARGET"
Write-Host ''

# 启动前先探一次后端，避免对着满屏网络错误猜原因。
# CP10 起 /api/health/* 挂 AuthFilter+AdminFilter（仅管理端），无凭据探针
# 收到 401 即证明 Drogon 在线（鉴权拒绝≠不可达）；连接失败才是真不可达。
try {
    $r = Invoke-RestMethod -Uri "$($env:OB_API_TARGET)/api/health/ping" -TimeoutSec 5
    if ($r.code -eq 0) {
        Write-Host "[OK] 后端在线 (service=$($r.data.service))" -ForegroundColor Green
    } else {
        Write-Warning "后端返回异常 code=$($r.code)"
    }
} catch {
    $resp = $_.Exception.Response
    if ($resp -and [int]$resp.StatusCode -eq 401) {
        Write-Host '[OK] 后端在线（健康探针已收紧为管理端专用，401 即服务可达）' -ForegroundColor Green
    } else {
        Write-Warning "后端不可达: $env:OB_API_TARGET"
        Write-Host '  请先在 WSL Kali 中执行:' -ForegroundColor Yellow
        Write-Host '    cd /mnt/e/Coode_learning/DBwork/IndBank' -ForegroundColor Yellow
        Write-Host '    bash scripts/wsl/dev-backend.sh'        -ForegroundColor Yellow
        Write-Host ''
        Write-Host '  仍不通时确认网络模式:' -ForegroundColor Yellow
        Write-Host '    wsl -d kali-linux -e wslinfo --networking-mode   # 应为 mirrored' -ForegroundColor Yellow
        Write-Host ''
        $ans = Read-Host '是否仍要启动前端？(y/N)'
        if ($ans -ne 'y') { exit 1 }
    }
}

Set-Location $Frontend
bun install
bun run dev
