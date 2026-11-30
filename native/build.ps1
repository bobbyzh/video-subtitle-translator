# 编译原生词典工具：纯 Win32 + WinHTTP，不依赖 Python
# 用法：pwsh -File native\build.ps1
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path -LiteralPath $vc)) {
    Write-Host "找不到 MSVC（$vc），请先安装 Visual Studio Build Tools 的 C++ 组件。"
    exit 1
}
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$outDir = Join-Path $root 'dist\中英词典'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$bat = Join-Path $buildDir 'build.bat'
$content = @"
@echo off
call "$vc" >nul
cd /d "$PSScriptRoot"
rc /nologo /c 65001 /fo "build\\dict_tool.res" dict_tool.rc
if errorlevel 1 exit /b %ERRORLEVEL%
cl /nologo /std:c++17 /O2 /MT /EHsc /utf-8 /W3 dict_tool.cpp "build\\dict_tool.res" /Fo:"build\\" /Fe:"build\DictTool.exe" /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED
exit /b %ERRORLEVEL%
"@
Set-Content -LiteralPath $bat -Value $content -Encoding ASCII
cmd /c "`"$bat`""
if ($LASTEXITCODE -ne 0) {
    Write-Host "编译失败（$LASTEXITCODE）"
    exit $LASTEXITCODE
}
Copy-Item -LiteralPath (Join-Path $buildDir 'DictTool.exe') -Destination (Join-Path $outDir 'DictTool.exe') -Force
$exe = Join-Path $outDir 'DictTool.exe'
$size = (Get-Item -LiteralPath $exe).Length
Write-Host ("编译完成：{0}（{1:N0} 字节 / {2:N1} KB）" -f $exe, $size, ($size / 1KB))
