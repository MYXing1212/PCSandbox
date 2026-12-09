# =====================================================================
# PCDV fetch_deps.ps1 — 重依赖下载/解压到 external/（全落 E 盘，C 盘零占用）
# 用法：
#   powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1              # 全部
#   powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -OnnxRuntime -LibTorch
#   powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -Qt         # aqtinstall 安装 Qt 6.5.3
#   powershell -ExecutionPolicy Bypass -File tools/fetch_deps.ps1 -PythonEnv # 训练 venv + torch cu126
# 开关：-OnnxRuntime -LibTorch -Open3D -OpenCV -Qt -PythonEnv -All
# 注意：GitHub release 走 https://gh-proxy.com/ 前缀（本机网络约束）
# =====================================================================
param(
    [switch]$OnnxRuntime,
    [switch]$LibTorch,
    [switch]$Open3D,
    [switch]$OpenCV,
    [switch]$Qt,
    [switch]$PythonEnv,
    [switch]$All
)

$ErrorActionPreference = 'Stop'

# ---------- 常量（版本与 URL 集中此处） ----------
$RepoRoot   = Split-Path -Parent $PSScriptRoot
$External   = Join-Path $RepoRoot 'external'
$Proxy      = 'https://gh-proxy.com/'
$Downloads  = Join-Path $External 'downloads'

# 环境变量先行校验：绝不允许 C 盘临时目录
if ($env:TEMP -match '^[Cc]:') {
    Write-Warning "TEMP 指向 C 盘（$env:TEMP），重定向到 E 盘。"
    $eTemp = 'E:\temp\pcdv'
    New-Item -ItemType Directory -Force -Path $eTemp | Out-Null
    $env:TEMP = $eTemp; $env:TMP = $eTemp
}

function Ensure-Dir($p) { if (-not (Test-Path $p)) { New-Item -ItemType Directory -Force -Path $p | Out-Null } }
function Get-Url($url, $dst) {
    if (Test-Path $dst) { Write-Host "  已存在: $(Split-Path -Leaf $dst)，跳过下载"; return }
    $proxied = if ($url -match 'github\.com/.+/releases/download/') { $Proxy + $url } else { $url }
    Write-Host "  下载: $proxied"
    Ensure-Dir (Split-Path -Parent $dst)
    # 优先系统 curl.exe（Win10+ 自带），回退 Invoke-WebRequest
    & curl.exe -L --retry 3 -o "$dst" "$proxied"
    if ($LASTEXITCODE -ne 0) { throw "下载失败: $url" }
}
function Expand-Zip($zip, $dstDir) {
    if (Test-Path $dstDir) { Write-Host "  已解压: $dstDir，跳过"; return }
    Ensure-Dir $dstDir
    Write-Host "  解压 -> $dstDir"
    Expand-Archive -Path $zip -DestinationPath $dstDir -Force
}
function Reuse-From-TubeInspect($rel) {
    # 探测复用：TubeInspectSimu 3rdparty 下已有的（如 OpenCV world4120）
    $tis = 'E:\Hexagon\TubeInspectSimu\3rdparty'
    return (Test-Path (Join-Path $tis $rel)) ? (Join-Path $tis $rel) : $null
}

Ensure-Dir $External; Ensure-Dir $Downloads
$anySelected = $OnnxRuntime -or $LibTorch -or $Open3D -or $OpenCV -or $Qt -or $PythonEnv
if (-not $anySelected) { $All = $true }

# ---------- ONNX Runtime 1.20.1（GPU 包，含 CUDA 12 EP + CPU EP） ----------
if ($All -or $OnnxRuntime) {
    Write-Host '== ONNX Runtime 1.20.1 (GPU, CUDA 12) =='
    $ver = '1.20.1'
    $zip = Join-Path $Downloads "onnxruntime-win-x64-gpu-$ver.zip"
    Get-Url "https://github.com/microsoft/onnxruntime/releases/download/v$ver/onnxruntime-win-x64-gpu-$ver.zip" $zip
    Expand-Zip $zip (Join-Path $External 'onnxruntime')
}

# ---------- LibTorch 2.6.0 cu126（Release） ----------
if ($All -or $LibTorch) {
    Write-Host '== LibTorch 2.6.0+cu126 (Release) =='
    $zip = Join-Path $Downloads 'libtorch-win-shared-with-deps-2.6.0%2Bcu126.zip'
    Get-Url 'https://github.com/pytorch/pytorch/releases/download/v2.6.0/libtorch-win-shared-with-deps-2.6.0%2Bcu126.zip' $zip
    Expand-Zip $zip (Join-Path $External 'libtorch')
}

# ---------- Open3D 0.19.0（C++ 预编译） ----------
if ($All -or $Open3D) {
    Write-Host '== Open3D 0.19.0 C++ =='
    $zip = Join-Path $Downloads 'open3d-0.19.0-win-amd64.zip'
    Get-Url 'https://github.com/isl-org/Open3D/releases/download/v0.19.0/open3d-0.19.0-win-amd64.zip' $zip
    Expand-Zip $zip (Join-Path $External 'Open3D')
}

# ---------- OpenCV（优先复用 TubeInspectSimu world4120） ----------
if ($All -or $OpenCV) {
    Write-Host '== OpenCV =='
    $reuse = Reuse-From-TubeInspect 'OpenCV'
    if ($reuse) {
        Write-Host "  复用 TubeInspectSimu: $reuse"
    } else {
        $zip = Join-Path $Downloads 'opencv-4.10.0-windows.zip'
        Get-Url 'https://github.com/opencv/opencv/releases/download/4.10.0/opencv-4.10.0-windows.zip' $zip
        Expand-Zip $zip (Join-Path $External 'opencv')
    }
}

# ---------- Qt 6.5.3 msvc2019_64（aqtinstall，落 E 盘） ----------
if ($Qt) {
    Write-Host '== Qt 6.5.3 (aqtinstall -> E:\Qt) =='
    if (Test-Path 'E:\Qt\6.5.3\msvc2019_64\bin\qmake.exe') {
        Write-Host '  已安装，跳过'
    } else {
        $py = (Get-Command python -ErrorAction SilentlyContinue).Source
        if (-not $py) { throw '需要 python（先装 Python 3.11 到 E 盘）' }
        & $py -m pip install --disable-pip-version-check -q aqtinstall
        & $py -m aqt install-qt windows desktop 6.5.3 win64_msvc2019_64 -O E:\Qt -m qtcore qtgui qtwidgets qtopengl
        if ($LASTEXITCODE -ne 0) { throw 'aqt 安装 Qt 失败' }
        Write-Host '  完成：E:\Qt\6.5.3\msvc2019_64'
        Write-Host '  构建：cmake --preset win-release -DCMAKE_PREFIX_PATH=E:/Qt/6.5.3/msvc2019_64'
    }
}

# ---------- 训练 Python venv（E 盘 + torch 2.6 cu126） ----------
if ($PythonEnv) {
    Write-Host '== 训练 venv（external/venv） =='
    $venv = Join-Path $External 'venv'
    $py = (Get-Command python -ErrorAction SilentlyContinue).Source
    if (-not $py) { throw '需要 python 3.11+（建议 E 盘独立安装）' }
    if (-not (Test-Path (Join-Path $venv 'Scripts\python.exe'))) {
        & $py -m venv $venv
    }
    $vp = Join-Path $venv 'Scripts\python.exe'
    & $vp -m pip install --disable-pip-version-check -q --upgrade pip
    & $vp -m pip install --disable-pip-version-check -r (Join-Path $RepoRoot 'training\python\requirements.txt')
    Write-Host "  完成：$vp"
}

Write-Host 'fetch_deps 完成。'
