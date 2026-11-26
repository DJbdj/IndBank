<#
  IndBank 后端源码/产物 云端同步脚本（Windows 侧）
  架构：构建/运行分离 —— 源码上传到云端构建节点（Ubuntu 24.04）编译，
  产物（可移植 ELF）取回 backend\indbank_api.bin，WSL Kali 只负责运行。

  用法:
    powershell -File scripts\win\sync-backend.ps1                    # push：上传源码（默认）
    powershell -File scripts\win\sync-backend.ps1 -Rebuild           # 上传并触发云端增量编译+刷新 artifacts
    powershell -File scripts\win\sync-backend.ps1 -Direction pull    # 取回产物并强制 sha256 校验

  网关经验（2026-11 实测，修改前必读）:
    1. Cloud Studio SSH 网关只接受 keyboard-interactive 且【空密码】即过
       （token 做在用户名里，用户名即凭证；publickey 方法网关未开启）。
       本脚本自动生成临时 askpass 脚本实现无人值守认证，结束后删除。
    2. 【绝不】用 raw `ssh 'cat 文件'` 传文件 —— 网关会在 KiB 边界随机丢
       字节且退出码仍为 0。文件传输一律 scp，远端路径一律绝对路径，
       pull 后强制 sha256 校验。
    3. 工作空间重建后 token 会变：用 -Target 参数传入新的 SSH 目标。
    4. 2026-11-23 新工作空间（vgbqod）实测：网关 SFTP 子系统不可用
       （scp 默认走 sftp，表现为 "Sending subsystem: sftp" 后 exit -1）。
       所有 scp 必须加 -O 走传统 SCP 协议；sha256 校验照常强制。
#>
[CmdletBinding()]
param(
  [ValidateSet('push', 'pull')]
  [string]$Direction = 'push',
  [switch]$Rebuild,
  [string]$Target = '251beaea7033205cdd519a1a727772bacf21319f-vgbqod@vgbqod.clvol20v.ssh.cloudstudio.work'
)
$ErrorActionPreference = 'Stop'

$Root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Backend = Join-Path $Root 'backend'

# ---- 定位 Git for Windows 的 MSYS2 工具链（usr\bin 下的 ssh/scp/sha256sum）----
# 注意：本机 git 可能解析到 VS Team Explorer 自带 Git（mingw64\bin\git.exe，
# 比标准 cmd\git.exe 多一层目录），因此不能按固定层数上溯，必须逐层探测
# usr\bin\ssh.exe 是否存在。
# 不用 PowerShell 管道传二进制（PS5.1 会按文本转码损坏数据）；
# scp/ssh 均为独立进程直接读写文件，无此问题。
function Find-GitUsrBin {
  $candidates = @()
  $prev = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  $w = & where.exe git 2>$null
  $ErrorActionPreference = $prev
  if ($w) { $candidates += ($w -split "`r?`n" | Where-Object { $_ }) }
  $candidates += 'C:\Program Files\Git\cmd\git.exe'
  foreach ($g in $candidates) {
    $dir = Split-Path -Parent $g
    for ($i = 0; $i -lt 4 -and $dir; $i++) {
      $usrBin = Join-Path $dir 'usr\bin'
      if (Test-Path (Join-Path $usrBin 'ssh.exe')) { return $usrBin }
      $dir = Split-Path -Parent $dir
    }
  }
  return $null
}

$gitUsrBin = Find-GitUsrBin
if (-not $gitUsrBin) { throw '未找到 Git for Windows 工具链（usr\bin\ssh.exe），请安装 Git for Windows 并加入 PATH' }
$sshExe    = Join-Path $gitUsrBin 'ssh.exe'
$scpExe    = Join-Path $gitUsrBin 'scp.exe'
$sha256Exe = Join-Path $gitUsrBin 'sha256sum.exe'
foreach ($t in @($sshExe, $scpExe, $sha256Exe)) {
  if (-not (Test-Path $t)) { throw "缺少 Git 自带工具: $t" }
}

function To-Posix([string]$p) {
  $p = $p -replace '\\', '/'
  return '/' + $p.Substring(0, 1).ToLower() + $p.Substring(2)
}

# ---- 免密认证：SSH_ASKPASS 输出空密码 ----
$askpassWin = Join-Path $env:TEMP 'indbank_askpass.sh'

# 原生命令统一入口：临时降级 EAP（PS5.1 下 native stderr + EAP=Stop 会误抛），
# 并过滤网关的 post-quantum 警告噪音（无害）。
function Invoke-Native {
  param([string]$Exe, [string[]]$NativeArgs)
  $prev = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  $output = & $Exe @NativeArgs 2>&1 | ForEach-Object { "$_" }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $prev
  $clean = @($output | Where-Object { $_ -notmatch 'post-quantum|store now, decrypt later|openssh\.com/pq|may need to be upgraded' })
  return [PSCustomObject]@{ Code = $code; Lines = $clean }
}

$SshOpts = @('-o', 'StrictHostKeyChecking=accept-new', '-o', 'ConnectTimeout=20',
             '-o', 'ServerAliveInterval=10', '-o', 'ServerAliveCountMax=6')

try {
  [System.IO.File]::WriteAllText($askpassWin, "#!/bin/sh`necho ''`n")  # 必须 LF
  $env:SSH_ASKPASS = (To-Posix $askpassWin)
  $env:SSH_ASKPASS_REQUIRE = 'force'

  Write-Host ''
  Write-Host "=== IndBank 云端同步（$Direction）===" -ForegroundColor Cyan
  Write-Host "构建节点 : $Target"
  Write-Host "ssh 工具 : $sshExe"

  # ---- 连通性探测 + 取远端 HOME ----
  $probe = Invoke-Native $sshExe (@('-n') + $SshOpts + @($Target, 'echo __OK__; echo $HOME'))
  if ($probe.Code -ne 0 -or ($probe.Lines -notcontains '__OK__')) {
    Write-Host ($probe.Lines -join "`n")
    throw 'SSH 连接失败：确认工作空间运行中、token 用户名有效（工作空间重建后 token 会变，用 -Target 传入）'
  }
  $Remote = ($probe.Lines | Where-Object { $_ -match '^/' } | Select-Object -First 1) + '/indbank'
  Write-Host "远端目录 : $Remote"
  Write-Host '连接     : OK' -ForegroundColor Green

  if ($Direction -eq 'push') {
    # ---------------- PUSH：上传源码 ----------------
    $stage = Join-Path $env:TEMP 'indbank-push'
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    New-Item -ItemType Directory -Path $stage | Out-Null
    Copy-Item $Backend (Join-Path $stage 'backend') -Recurse
    $stageBackend = Join-Path $stage 'backend'
    # 剥离敏感与产物文件：config.json（凭据）、*.bin/*.sha256（产物）、build 目录
    Get-ChildItem $stageBackend -Recurse -File -Include 'config.json', '*.bin', '*.sha256' | Remove-Item -Force
    Get-ChildItem $stageBackend -Directory -Filter 'build*' -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force

    Write-Host "`n→ 上传 backend/（已排除 config.json、*.bin、*.sha256）..." -ForegroundColor DarkCyan
    $r = Invoke-Native $sshExe (@('-n') + $SshOpts + @($Target, "rm -rf $Remote/backend && mkdir -p $Remote/artifacts $Remote/scripts/cloud"))
    if ($r.Code -ne 0) { throw "远端建目录失败: $($r.Lines -join ' ')" }

    $r = Invoke-Native $scpExe (@('-O', '-q', '-r') + $SshOpts + @((To-Posix $stageBackend), "${Target}:$Remote/"))
    if ($r.Code -ne 0) { Write-Host ($r.Lines -join "`n"); throw 'scp 上传 backend 失败' }

    $cloudScript = Join-Path $Root 'scripts\cloud\setup-build-env.sh'
    if (Test-Path $cloudScript) {
      $r = Invoke-Native $scpExe (@('-O', '-q') + $SshOpts + @((To-Posix $cloudScript), "${Target}:$Remote/scripts/cloud/"))
      if ($r.Code -ne 0) { throw 'scp 上传 setup-build-env.sh 失败' }
    }

    # 抽查两端 sha256 一致性（防网关损坏）
    Write-Host '→ sha256 抽查比对...' -ForegroundColor DarkCyan
    foreach ($rel in @('CMakeLists.txt', 'main.cc', 'controllers/HealthController.cc', 'common/ApiResponse.h')) {
      $localFile = Join-Path $Backend ($rel -replace '/', '\')
      if (-not (Test-Path $localFile)) { continue }
      $l = ((& $sha256Exe (To-Posix $localFile)) -split '\s+')[0]
      $r = Invoke-Native $sshExe (@('-n') + $SshOpts + @($Target, "sha256sum $Remote/backend/$rel | cut -d' ' -f1"))
      $remoteHash = ($r.Lines | Select-Object -First 1)
      if ($l -ne $remoteHash) { throw "sha256 不一致: $rel 本地=$l 远端=$remoteHash" }
      Write-Host "  OK  $rel"
    }
    Write-Host "`n[OK] 源码已上传" -ForegroundColor Green

    if ($Rebuild) {
      Write-Host "`n→ 触发云端编译（-j4，ccache 增量）..." -ForegroundColor DarkCyan
      # push 会用本地版覆盖远端 CMakeLists.txt（本地按规格无 PORTABLE 块），
      # 因此编译前先幂等追加该块（与云端构建流程步骤 4 一致，ASCII 注释防转码问题），
      # 编译成功后刷新 artifacts（否则 pull 取到的是旧产物）。
      $remoteCmd = @'
cd REMOTE_DIR || exit 1
grep -q INDBANK_PORTABLE_BINARY backend/CMakeLists.txt || cat >> backend/CMakeLists.txt <<'BLKEOF'

# -- Portable binary options (auto-appended by sync-backend.ps1) --
option(INDBANK_PORTABLE_BINARY "Static-link libstdc++/libgcc for cross-distro portability" OFF)
if(INDBANK_PORTABLE_BINARY)
  target_link_options(${PROJECT_NAME} PRIVATE -static-libstdc++ -static-libgcc -Wl,--as-needed)
endif()
# -- D12 password hashing: STATIC libargon2 (Argon2id) + libcrypt (bcrypt) --
# NAMES lib*.a forces static archives: no new dynamic deps beyond whitelist.
find_library(INDBANK_ARGON2_A NAMES libargon2.a)
find_library(INDBANK_CRYPT_A NAMES libcrypt.a)
if(INDBANK_ARGON2_A)
  target_compile_definitions(${PROJECT_NAME} PRIVATE INDBANK_HAVE_ARGON2=1)
  target_link_libraries(${PROJECT_NAME} PRIVATE ${INDBANK_ARGON2_A})
endif()
if(INDBANK_CRYPT_A)
  target_compile_definitions(${PROJECT_NAME} PRIVATE INDBANK_HAVE_CRYPT=1)
  target_link_libraries(${PROJECT_NAME} PRIVATE ${INDBANK_CRYPT_A})
endif()
BLKEOF
if [ ! -f /usr/local/lib/libdrogon.a ]; then
  echo "[FATAL] 构建节点缺少 Drogon 静态库（工作空间可能已被回收）。"
  echo "        请先执行: bash REMOTE_DIR/scripts/cloud/setup-build-env.sh"
  exit 1
fi
if [ ! -f build/Makefile ]; then
  rm -rf build
  cmake -S backend -B build -DCMAKE_BUILD_TYPE=Release -DINDBANK_PORTABLE_BINARY=ON \
        -DCMAKE_PREFIX_PATH=/usr/local -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON > /tmp/indbank_cfg.log 2>&1 \
    || { echo "--- configure 失败，日志尾部 ---"; tail -20 /tmp/indbank_cfg.log; exit 1; }
fi
cmake --build build -j4 > /tmp/indbank_build.log 2>&1
BUILD_RC=$?
tail -6 /tmp/indbank_build.log
# 2026-11-24 修复：原先 `| tail` 吞掉编译退出码，失败时 cp 旧二进制冒充新产物
[ $BUILD_RC -eq 0 ] || exit 1
cp build/indbank_api artifacts/indbank_api.bin || exit 1
cd artifacts && sha256sum indbank_api.bin > indbank_api.sha256 && cat indbank_api.sha256
echo "__REBUILD_OK__"
'@
      $remoteCmd = $remoteCmd -replace 'REMOTE_DIR', $Remote
      # ⚠️ ps1 文件是 CRLF，多行 here-string 会把 \r 带进远端命令：
      #    zsh 的 heredoc 终止符变成 "BLKEOF\r" 永不匹配 → 整段 parse error
      #    （2026-11-23 新节点首次联机 -Rebuild 实测暴露）。发送前必须剥 CR。
      $remoteCmd = $remoteCmd -replace "`r", ''
      # ⚠️ PS5.1 向原生 exe 传参不会转义内嵌双引号（CRT 解析时剥掉），
      #    远端 heredoc 里的 option("...") 会变成裸词 → CMake 报错。
      #    发送前把 " 预转义为 \"（2026-11-23 实测）。
      $remoteCmd = $remoteCmd -replace '"', '\"'
      $r = Invoke-Native $sshExe (@('-n') + $SshOpts + @($Target, $remoteCmd))
      $r.Lines | ForEach-Object { Write-Host "  $_" }
      if ($r.Code -ne 0 -or ($r.Lines -notcontains '__REBUILD_OK__')) { throw '云端编译失败，见上方输出' }
      Write-Host "`n[OK] 编译完成且 artifacts 已刷新，可执行 -Direction pull 取回" -ForegroundColor Green
    }
  }
  else {
    # ---------------- PULL：取回产物（scp 绝对路径 + 强制校验）----------------
    Write-Host "`n→ 取回产物..." -ForegroundColor DarkCyan
    $r = Invoke-Native $scpExe (@('-O', '-q') + $SshOpts + @("${Target}:$Remote/artifacts/indbank_api.bin", (To-Posix (Join-Path $Backend 'indbank_api.bin'))))
    if ($r.Code -ne 0) { Write-Host ($r.Lines -join "`n"); throw 'scp 取回 indbank_api.bin 失败（确认远端已产出，可先 -Rebuild）' }
    $null = Invoke-Native $scpExe (@('-O', '-q') + $SshOpts + @("${Target}:$Remote/artifacts/indbank_api.sha256", (To-Posix (Join-Path $Backend 'indbank_api.sha256'))))
    $null = Invoke-Native $scpExe (@('-O', '-q') + $SshOpts + @("${Target}:$Remote/artifacts/BUILD_REPORT.md", (To-Posix (Join-Path $Root 'docs\BUILD_REPORT.md'))))

    Push-Location $Backend
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $check = & $sha256Exe -c indbank_api.sha256 2>&1 | ForEach-Object { "$_" }
    $ok = $LASTEXITCODE -eq 0
    $ErrorActionPreference = $prev
    Pop-Location
    $check | ForEach-Object { Write-Host "  $_" }
    if (-not $ok) { throw 'sha256 校验失败：二进制传输损坏，请重新 pull' }
    Write-Host "`n[OK] 产物已取回并校验通过: backend\indbank_api.bin" -ForegroundColor Green
    Write-Host '下一步（WSL Kali）: bash scripts/wsl/run-backend.sh' -ForegroundColor Yellow
  }
}
finally {
  Remove-Item $askpassWin -Force -ErrorAction SilentlyContinue
  Remove-Item (Join-Path $env:TEMP 'indbank-push') -Recurse -Force -ErrorAction SilentlyContinue
}
