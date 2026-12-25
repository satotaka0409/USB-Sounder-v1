# 開発環境の整備: CMake / Ninja / RISC-V GCC (xPack) / wlink を用意し、ビルドまで確認する
#   .\develop.ps1                 環境を整備して debug ビルドする
#   .\develop.ps1 -NoBuild        整備のみ
#   .\develop.ps1 -NoUserPath     ユーザーの PATH を変更しない (既定では .tools 内のツールを追加する)
# CMake / Ninja は winget で入れる。GCC と wlink は Firmware\.tools へ展開する (管理者権限は不要)。
param(
    [switch]$NoBuild,
    [switch]$SkipWlink,
    [switch]$NoUserPath
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
Set-Location $PSScriptRoot

$tools = Join-Path $PSScriptRoot '.tools'
New-Item -ItemType Directory -Force $tools | Out-Null

function Has($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }

# winget でインストールした直後の PATH を、現在のセッションへ取り込む
function Update-SessionPath {
    $machine = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $user = [Environment]::GetEnvironmentVariable('Path', 'User')
    $env:Path = "$machine;$user;" + (($env:Path -split ';' | Where-Object { $_ -like "$tools*" }) -join ';')
}

function Install-Winget($command, $id) {
    if (Has $command) { return }
    if (-not (Has 'winget')) { throw "$command が無く、winget も使えません。手動でインストールしてください ($id)" }
    Write-Host "== $id をインストール =="
    winget install --id $id -e --silent --accept-package-agreements --accept-source-agreements
    Update-SessionPath
    if (-not (Has $command)) { throw "$command がインストール後も見つかりません。新しい PowerShell で再実行してください" }
}

# GitHub の最新リリースから、名前が $pattern に一致するアセットを $dest へ展開する
function Install-GitHubZip($repo, $pattern, $dest) {
    $rel = Invoke-RestMethod "https://api.github.com/repos/$repo/releases/latest" -Headers @{ 'User-Agent' = 'develop.ps1' }
    $asset = $rel.assets | Where-Object { $_.name -match $pattern } | Select-Object -First 1
    if (-not $asset) { throw "$repo のリリースに $pattern に一致するファイルがありません" }
    $zip = Join-Path $env:TEMP $asset.name
    Write-Host "== $($asset.name) をダウンロード =="
    Invoke-WebRequest $asset.browser_download_url -OutFile $zip
    if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
    New-Item -ItemType Directory -Force $dest | Out-Null
    Expand-Archive $zip -DestinationPath $dest -Force
    Remove-Item $zip -Force
    # 展開結果が 1 つのフォルダだけなら、その中身を直下へ引き上げる
    $items = @(Get-ChildItem $dest)
    if ($items.Count -eq 1 -and $items[0].PSIsContainer) {
        Get-ChildItem $items[0].FullName | Move-Item -Destination $dest
        Remove-Item $items[0].FullName -Recurse -Force
    }
}

# 1. CMake / Ninja
Install-Winget 'cmake' 'Kitware.CMake'
Install-Winget 'ninja' 'Ninja-build.Ninja'

# 2. RISC-V GCC (xPack)。接頭辞は cmake\ch32v307.cmake の riscv-none-elf- と同じ
$gccDir = Join-Path $tools 'riscv-gcc'
$gccBin = Join-Path $gccDir 'bin'
if (-not (Has 'riscv-none-elf-gcc') -and -not (Test-Path (Join-Path $gccBin 'riscv-none-elf-gcc.exe'))) {
    Install-GitHubZip 'xpack-dev-tools/riscv-none-elf-gcc-xpack' '^xpack-riscv-none-elf-gcc-.*-win32-x64\.zip$' $gccDir
}
if (Test-Path $gccBin) { $env:Path = "$gccBin;$env:Path" }

# 3. wlink (WCH-LinkE での書き込み用)
$wlinkDir = Join-Path $tools 'wlink'
if (-not $SkipWlink) {
    if (-not (Has 'wlink') -and -not (Test-Path (Join-Path $wlinkDir 'wlink.exe'))) {
        Install-GitHubZip 'ch32-rs/wlink' '^wlink-.*win-x64\.zip$' $wlinkDir
    }
    if (Test-Path $wlinkDir) { $env:Path = "$wlinkDir;$env:Path" }
}

# 4. ユーザーの PATH へ追加 (新しいシェルや IDE でも使えるようにする)
if (-not $NoUserPath) {
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    foreach ($dir in @($gccBin, $wlinkDir)) {
        if ((Test-Path $dir) -and (($userPath -split ';') -notcontains $dir)) {
            $userPath = "$userPath;$dir"
            Write-Host "ユーザー PATH に追加: $dir"
        }
    }
    [Environment]::SetEnvironmentVariable('Path', $userPath, 'User')
}

# 5. 確認
Write-Host ''
Write-Host '== バージョン =='
cmake --version | Select-Object -First 1
Write-Host ("ninja " + (ninja --version))
riscv-none-elf-gcc --version | Select-Object -First 1
if (-not $SkipWlink -and (Has 'wlink')) { wlink --version }

if (-not $NoBuild) {
    Write-Host ''
    Write-Host '== debug ビルド =='
    cmake --preset debug
    if ($LASTEXITCODE -ne 0) { throw 'cmake の構成に失敗しました' }
    cmake --build --preset debug
    if ($LASTEXITCODE -ne 0) { throw 'ビルドに失敗しました' }
}

Write-Host ''
if ($NoUserPath) {
    Write-Host '完了。このシェルでのみ PATH を設定しました。'
} else {
    Write-Host '完了。ユーザーの PATH にも追加しました。開いている IDE やシェルは再起動すると反映されます。'
}
