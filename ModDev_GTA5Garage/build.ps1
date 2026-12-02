param(
    [switch]$Debug,
    [switch]$OverwriteIni,
    [switch]$NoDist
)

$ErrorActionPreference = "Stop"

$ProjectDir   = $PSScriptRoot
$WorkspaceDir = Split-Path -Parent $ProjectDir
$BuildDir     = Join-Path $ProjectDir "build"
$DistDir      = Join-Path $WorkspaceDir "dist\GTASAV"
$Compiler     = "C:\msys64\mingw32\bin\g++.exe"
$ObjDump      = "C:\msys64\mingw32\bin\objdump.exe"
$ModName      = "GTA5GarageAndTuning"
$OutAsi       = Join-Path $BuildDir "$ModName.asi"

$LocalConfig = Join-Path $WorkspaceDir "local.config.ps1"
if (Test-Path $LocalConfig) {
    $cfg = & {
        $Compiler = $null
        . $LocalConfig
        [PSCustomObject]@{ Compiler = $Compiler }
    }
    if (-not [string]::IsNullOrWhiteSpace($cfg.Compiler)) {
        $Compiler = $cfg.Compiler
        $ObjDump  = Join-Path (Split-Path -Parent $Compiler) "objdump.exe"
    }
}

if (-not (Test-Path $Compiler)) {
    throw "32-bit compiler not found at $Compiler. Install mingw-w64-i686-gcc via MSYS2."
}

New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
$env:PATH = "$(Split-Path -Parent $Compiler);$env:PATH"

$Sources = @(Get-ChildItem (Join-Path $ProjectDir "src") -Filter "*.cpp" | ForEach-Object { $_.FullName })
if ($Sources.Count -eq 0) {
    throw "No .cpp source files found in src/"
}

$Flags = @(
    "-std=c++20",
    "-m32",
    "-shared",
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers",
    "-I$(Join-Path $ProjectDir 'src')",
    "-I$(Join-Path $WorkspaceDir 'ModDev_Common')",
    "-DWIN32_LEAN_AND_MEAN",
    "-DNOMINMAX"
)
if ($Debug) { $Flags += @("-O0", "-g", "-DMOD_DEBUG=1") } else { $Flags += @("-O2", "-s") }

$LinkFlags = @(
    "-static",
    "-static-libgcc",
    "-static-libstdc++",
    "-Wl,--kill-at",
    "-luser32",
    "-lgdi32",
    "-lwinmm",
    "-lshell32"
)

Write-Host "[BUILD] Compiling $($Sources.Count) source file(s) -> $OutAsi" -ForegroundColor Cyan
& $Compiler @Flags @Sources -o $OutAsi @LinkFlags
if ($LASTEXITCODE -ne 0) { throw "Compilation failed with exit code $LASTEXITCODE" }

$SizeKB = [math]::Round((Get-Item $OutAsi).Length / 1024, 1)
Write-Host "[OK] Built $OutAsi ($SizeKB KB)" -ForegroundColor Green

if (Test-Path $ObjDump) {
    $Header = & $ObjDump -f $OutAsi | Select-String "file format"
    $Imports = & $ObjDump -p $OutAsi | Select-String "DLL Name:"
    Write-Host "[VERIFY] $Header" -ForegroundColor DarkGray
    Write-Host "[VERIFY] Imports: $($Imports | ForEach-Object { $_.ToString().Trim() })" -ForegroundColor DarkGray
}

if (-not $NoDist) {
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
    Copy-Item -Force $OutAsi (Join-Path $DistDir "$ModName.asi")
    $DefaultIni = Join-Path $ProjectDir "config\$ModName.ini"
    $TargetIni  = Join-Path $DistDir "$ModName.ini"
    if ((Test-Path $DefaultIni) -and ($OverwriteIni -or (-not (Test-Path $TargetIni)))) {
        Copy-Item -Force $DefaultIni $TargetIni
    }
    Write-Host "[DIST] Copied to $DistDir\$ModName.asi" -ForegroundColor Green
}
