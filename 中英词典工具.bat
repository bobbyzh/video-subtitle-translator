@echo off
chcp 65001 >nul
cd /d "%~dp0"
if not exist "dist\中英词典\DictTool.exe" (
  echo [错误] 未找到 dist\中英词典\DictTool.exe，请先运行 native\build.ps1 编译。
  pause
  exit /b 1
)
start "" "dist\中英词典\DictTool.exe"
