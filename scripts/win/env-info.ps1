<#
  采集双侧实际版本号，写入 docs/env-info-generated.md
  这份数据是系统设计报告"部署与环境"章的原始依据，
  也是"实际环境记录保持真实、可复现"要求的落地。

  用法: powershell -File scripts\win\env-info.ps1

  编码注意（实测踩坑，勿改回）：
    - wsl.exe 【自身】输出（--version / -l -q）是 UTF-16LE
    - wsl.exe 转发的【内部程序】输出（wslinfo、bash 脚本）是原始 UTF-8 字节
    - PS 5.1 用 [Console]::OutputEncoding（本机 GBK）解码原生命令输出，
      不切换编码则中文全部 mojibake，因此分段临时切换。
#>
$ErrorActionPreference = 'Continue'
$Root   = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Out    = Join-Path $Root 'docs\env-info-generated.md'
$Distro = 'kali-linux'
$WslSh  = '/mnt/e/Coode_learning/DBwork/IndBank/scripts/wsl/env-info.sh'

function Try-Ver([scriptblock]$cmd) {
    try { (& $cmd | Select-Object -First 1).ToString().Trim() } catch { '未安装 / 不可用' }
}

# ---- WSL 信息采集（分编码段）----
$prevEnc = [Console]::OutputEncoding
[Console]::OutputEncoding = [System.Text.Encoding]::Unicode   # wsl.exe 自身输出 = UTF-16LE
$wslVerAll  = (wsl --version 2>&1 | Out-String)
$wslListAll = (wsl -l -q     2>&1 | Out-String)
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8      # WSL 内部程序输出 = UTF-8
$netModeRaw  = (wsl -d $Distro -e wslinfo --networking-mode 2>&1 | Out-String)
$wslSection  = (wsl -d $Distro -e bash -lc "bash '$WslSh' --stdout" 2>&1 | Out-String)
[Console]::OutputEncoding = $prevEnc

$wslVerLine = ($wslVerAll  -split "`r?`n" | Where-Object { $_ -match '^\s*WSL' } | Select-Object -First 1)
if ($wslVerLine) { $wslVerLine = ($wslVerLine -replace '\s+', ' ').Trim() } else { $wslVerLine = '未知' }
$defDistro = ($wslListAll -split "`r?`n" | Where-Object { $_.Trim() } | Select-Object -First 1)
if ($defDistro) { $defDistro = $defDistro.Trim() } else { $defDistro = '未知' }
$netMode = $netModeRaw.Trim(); if (-not $netMode) { $netMode = '未知' }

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
$L += "| WSL 引擎版本 | $wslVerLine |"
$L += "| 网络模式 | $netMode |"
$L += "| 默认发行版 | $defDistro |"
$L += ''
$L += '## 三、前端依赖（frontend/package.json）'
$L += ''
$L += '```json'
$pkg = Join-Path $Root 'frontend\package.json'
if (Test-Path $pkg) { $L += (Get-Content $pkg -Raw).TrimEnd() } else { $L += '(frontend 尚未创建)' }
$L += '```'
$L += ''
$L += '## 四、WSL Kali（后端运行 + 数据库；编译在云端构建节点，见 docs/BUILD_REPORT.md）'
$L += ''
$L += '```'
$L += $wslSection.TrimEnd()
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
# wsl.exe 会给转发行附加 CR，统一剥掉，保证产物为纯 LF（.gitattributes *.md 要求）
$text = (($L -join "`n") -replace "`r", '') + "`n"
[System.IO.File]::WriteAllText($Out, $text, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "[OK] 已写入 $Out" -ForegroundColor Green
