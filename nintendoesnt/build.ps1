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

# Embedded core = upstream loader.dol + our kernel (relay) packed by patch_kernel.py.
# Build the kernel first from the repo root: make -C kernel windows=1
$kernelBin = Join-Path $rootDir "..\kernel\kernel.bin"
if (-not (Test-Path $kernelBin)) { Write-Error "Missing $kernelBin - build the kernel first (make -C kernel windows=1)"; exit 1 }
Write-Host "[CORE] patch_kernel.py"
& py -I (Join-Path $rootDir "patch_kernel.py")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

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
