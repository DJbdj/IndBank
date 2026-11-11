<#
  采集双侧实际版本号，写入 docs/env-info-generated.md
  这份数据是系统设计报告"部署与环境"章的原始依据，
  也是"实际环境记录保持真实、可复现"要求的落地。

  用法: powershell -File scripts\win\env-info.ps1
#>
$ErrorActionPreference = 'Continue'
$Root   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Out    = Join-Path $Root 'docs\env-info-generated.md'
$Distro = 'kali-linux'
$WslSh  = '/mnt/e/Coode_learning/DBwork/IndBank/scripts/wsl/env-info.sh'

function Try-Ver([scriptblock]$cmd) {
    try { (& $cmd | Select-Object -First 1).ToString().Trim() } catch { '未安装 / 不可用' }
}

$L = @()
$L += '# IndBank 环境版本记录（自动生成）'
$L += ''
$L += "> 由 ``scripts/win/env-info.ps1`` 于 $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') 生成，请勿手工修改。"
$L += '> 正式表述见 docs/环境说明.md'
$L += ''
$L += '## 一、Windows 宿主机（前端开发与编译）'
$L += ''
$L += '| 组件 | 实际版本 |'
$L += '|---|---|'
$L += "| 操作系统 | $((Get-CimInstance Win32_OperatingSystem).Caption) $((Get-CimInstance Win32_OperatingSystem).Version) |"
$L += "| Git | $(Try-Ver { git --version }) |"
$L += "| Bun | $(Try-Ver { bun --version }) |"
$L += "| Node.js | $(Try-Ver { node --version }) |"
$L += "| npm | $(Try-Ver { npm --version }) |"
$L += "| PowerShell | $($PSVersionTable.PSVersion) |"
$L += ''
$L += '## 二、WSL 配置'
$L += ''
$L += '| 项目 | 值 |'
$L += '|---|---|'
$L += "| WSL 引擎版本 | $((wsl --version | Select-String '^\s*WSL' | Select-Object -First 1) -replace '\s+',' ') |"
$L += "| 网络模式 | $(Try-Ver { wsl -d $Distro -e wslinfo --networking-mode }) |"
$L += "| 默认发行版 | $((wsl -l -q | Select-Object -First 1).Trim()) |"
$L += ''
$L += '## 三、前端依赖（frontend/package.json）'
$L += ''
$L += '```json'
$pkg = Join-Path $Root 'frontend\package.json'
if (Test-Path $pkg) { $L += (Get-Content $pkg -Raw).TrimEnd() } else { $L += '(frontend 尚未创建)' }
$L += '```'
$L += ''
$L += '## 四、WSL Kali（后端编译/运行 + 数据库）'
$L += ''
$L += '```'
$L += (wsl -d $Distro -e bash -lc "bash '$WslSh' --stdout" 2>&1 | Out-String).TrimEnd()
$L += '```'
$L += ''
$L += '## 五、端口占用快照（mirrored 模式下 Windows 与 WSL 共享端口空间）'
$L += ''
$L += '```'
$snap = Get-NetTCPConnection -LocalPort 8080,5173,4173,3306 -State Listen -EA SilentlyContinue |
        Select-Object LocalAddress,LocalPort,OwningProcess | Out-String
$L += $(if ($snap.Trim()) { $snap.TrimEnd() } else { '(8080/5173/4173/3306 当前均无监听进程)' })
$L += '```'

New-Item -ItemType Directory -Force -Path (Join-Path $Root 'docs') | Out-Null
[System.IO.File]::WriteAllText($Out, ($L -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))
Write-Host "[OK] 已写入 $Out" -ForegroundColor Green
