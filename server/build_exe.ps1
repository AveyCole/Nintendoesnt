# Builds NintendoesntRelayServer.exe (single double-click file) with PyInstaller.
#   py -m pip install pyinstaller
#   powershell -ExecutionPolicy Bypass -File server\build_exe.ps1
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$out  = Join-Path $here "dist"
$work = Join-Path $env:TEMP "ndnt_relay_build"
py -m PyInstaller --onefile --console --noconfirm --name NintendoesntRelayServer `
    --icon "$here\assets\nintendoesnt_server.ico" `
    --version-file "$here\assets\version_info.txt" `
    --distpath $out --workpath $work --specpath $work `
    "$here\nintendoesnt_server.py"
