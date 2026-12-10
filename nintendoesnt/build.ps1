$ErrorActionPreference = "Stop"

$devkitPro = if ($env:DEVKITPRO_WIN) { $env:DEVKITPRO_WIN } else { "C:\devkitPro" }
$gcc     = Join-Path $devkitPro "devkitPPC\bin\powerpc-eabi-gcc.exe"
$elf2dol = Join-Path $devkitPro "tools\bin\elf2dol.exe"
$incDir  = Join-Path $devkitPro "libogc\include"
$libDir  = Join-Path $devkitPro "libogc\lib\wii"

$rootDir  = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir   = Join-Path $rootDir "source"
$brInc    = Join-Path $rootDir "third_party\bearssl\inc"
$brLib    = Join-Path $rootDir "third_party\bearssl\libbearssl_wii.a"
$buildDir = Join-Path $rootDir "build"
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$flags = @(
    "-O3", "-Wall", "-Wextra", "-Wno-unused-parameter",
    "-DGEKKO", "-mrvl", "-mcpu=750", "-meabi", "-mhard-float",
    "-I$srcDir", "-I$brInc", "-I$incDir"
)

$objs = @()
$allSrc = Get-ChildItem $srcDir -Filter "*.c" | Sort-Object Name
foreach ($f in $allSrc) {
    $obj = Join-Path $buildDir ($f.BaseName + ".o")
    $extra = @()
    if ($f.Name -eq "stb_image_impl.c") {
        $extra = @("-Wno-unused-function", "-Wno-sign-compare", "-Wno-unused-but-set-variable")
    }
    Write-Host "[CC] $($f.Name)"
    & $gcc @flags @extra -c $f.FullName -o $obj
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $objs += $obj
}

$asmSrc = Get-ChildItem $srcDir -Filter "*.S" | Sort-Object Name
foreach ($f in $asmSrc) {
    $obj = Join-Path $buildDir ($f.BaseName + ".o")
    Write-Host "[AS] $($f.Name)"
    Push-Location $rootDir
    & $gcc -mrvl -mcpu=750 -meabi -c $f.FullName -o $obj
    Pop-Location
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $objs += $obj
}

$elfPath = Join-Path $buildDir "nintendoesnt.elf"
$dolPath = Join-Path $rootDir "boot.dol"

Write-Host "[LD] nintendoesnt.elf"
& $gcc -DGEKKO -mrvl -mcpu=750 -meabi -mhard-float @objs $brLib "-L$libDir" -lwiiuse -lbte -lfat -logc -lm -o $elfPath
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "[DOL] boot.dol"
& $elf2dol $elfPath $dolPath
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$info = Get-Item $dolPath
Write-Host "Build succeeded: $($info.FullName) ($($info.Length) bytes)"
