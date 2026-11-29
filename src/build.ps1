param(
    [string]$Out = '干员检索-概率版.exe',
    [switch]$Console,
    [string]$Zig = ''
)

$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $here

# zig 查找顺序：-Zig 参数 > 环境变量 ZIG > PATH > 本地下载目录
$zig = $Zig
if (-not $zig -and $env:ZIG -and (Test-Path $env:ZIG)) { $zig = $env:ZIG }
if (-not $zig) {
    $cmd = Get-Command zig -ErrorAction SilentlyContinue
    if ($cmd) { $zig = $cmd.Source }
}
if (-not $zig) {
    $cand = Get-ChildItem 'C:\Users\ASUS\AppData\Local\Temp\dsh-analysis' -Recurse -Filter 'zig.exe' -ErrorAction SilentlyContinue |
            Select-Object -First 1 -ExpandProperty FullName
    if ($cand) { $zig = $cand }
}
if (-not $zig) { throw 'zig.exe not found; pass -Zig <path> or set ZIG' }

$sub = if ($Console) { 'console' } else { 'windows' }

$res = Join-Path $here 'app.res'
$rcFile = Join-Path $here 'app.rc'
if (Test-Path $rcFile) {
    $ErrorActionPreference = 'Continue'
    & $zig rc $rcFile $res 2>$null
    $ErrorActionPreference = 'Stop'
}

$zargs = @(
    'c++',
    '-target', 'x86_64-windows-gnu',
    '-O2',
    '-std=c++17',
    '-finput-charset=UTF-8',
    '-Wno-macro-redefined',
    'main.cpp','recog.cpp',
    $(if (Test-Path $res) { $res } else { $null }),
    '-o', $Out,
    "-Wl,--subsystem,$sub",
    '-luser32', '-lgdi32', '-lcomctl32', '-lshell32', '-lcomdlg32', '-ladvapi32',
    '-static'
) | Where-Object { $_ }

# 链接器无法可靠接收非 ASCII 输出名，先编译到临时 ASCII 名再改名
$stage = Join-Path $env:TEMP ("gysj_stage_" + [guid]::NewGuid().ToString('N') + ".exe")
$idx = [Array]::IndexOf($zargs, '-o')
$zargs[$idx + 1] = $stage

$ErrorActionPreference = 'Continue'
& $zig @zargs
$rc = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
if ($rc -ne 0) { throw "build failed: $rc" }

$dest = Join-Path $here $Out
if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Force }
Move-Item -LiteralPath $stage -Destination $dest -Force
$f = Get-Item -LiteralPath $dest
"OK  $($f.Name)  $($f.Length) bytes"