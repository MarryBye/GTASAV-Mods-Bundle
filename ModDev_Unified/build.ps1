param(
    [switch]$Debug,
    [switch]$OverwriteIni,
    [switch]$NoDist,
    [switch]$CleanObj
)

$ErrorActionPreference = "Stop"

$ProjectDir   = $PSScriptRoot
$WorkspaceDir = Split-Path -Parent $ProjectDir
$BuildDir     = Join-Path $ProjectDir "build"
$ObjSubDir    = if ($Debug) { "obj_dbg" } else { "obj_rel" }
$ObjDir       = Join-Path $BuildDir $ObjSubDir
$ImGuiDir     = Join-Path $WorkspaceDir "ModDev_Common\third_party\imgui"
$DistDir      = Join-Path $WorkspaceDir "dist\GTASAV"
$Compiler     = "C:\msys64\mingw32\bin\g++.exe"
$ObjDump      = "C:\msys64\mingw32\bin\objdump.exe"
$ModName      = "GTASAV"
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
if (-not (Test-Path (Join-Path $ImGuiDir "imgui.cpp"))) {
    throw "Dear ImGui sources not found at $ImGuiDir"
}

if ($CleanObj -and (Test-Path $ObjDir)) {
    Remove-Item -Recurse -Force $ObjDir
}
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
New-Item -ItemType Directory -Force -Path $ObjDir   | Out-Null
$env:PATH = "$(Split-Path -Parent $Compiler);$env:PATH"

$ModuleFolders = @(
    "ModDev_UIKit",
    "ModDev_ModernMenu",
    "ModDev_Progression",
    "ModDev_GTA5Weapons",
    "ModDev_GTA5Garage",
    "ModDev_Inventory",
    "ModDev_Phone",
    "ModDev_EarlyUnlock",
    "ModDev_GTA5Physics",
    "ModDev_DevSandbox"
)

# Common compiler flags (unified build defines GTASAV_UNIFIED_BUILD to suppress per-module DllMain!)
$CommonFlags = @(
    "-std=c++20",
    "-m32",
    "-DGTASAV_UNIFIED_BUILD=1",
    "-DWIN32_LEAN_AND_MEAN",
    "-DNOMINMAX",
    "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS",
    "-I$(Join-Path $WorkspaceDir 'ModDev_Common')",
    "-I$ImGuiDir",
    "-I$(Join-Path $ImGuiDir 'backends')"
)
if ($Debug) { $CommonFlags += @("-O0", "-g", "-DMOD_DEBUG=1") } else { $CommonFlags += @("-O2") }

$WarnFlags = @(
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers"
)

# Determine newest shared header timestamp so header changes trigger incremental recompiles cleanly!
$NewestCommonHdrUtc = [DateTime]::MinValue
foreach ($hf in (Get-ChildItem (Join-Path $WorkspaceDir "ModDev_Common") -Recurse -Include *.hpp,*.h | Where-Object { $_.FullName -notmatch 'third_party' })) {
    if ($hf.LastWriteTimeUtc -gt $NewestCommonHdrUtc) {
        $NewestCommonHdrUtc = $hf.LastWriteTimeUtc
    }
}

$AllObjects = @()

# 1. Incrementally compile Dear ImGui core + DX9/Win32 backends
$ImGuiSources = @(
    (Join-Path $ImGuiDir "imgui.cpp"),
    (Join-Path $ImGuiDir "imgui_draw.cpp"),
    (Join-Path $ImGuiDir "imgui_tables.cpp"),
    (Join-Path $ImGuiDir "imgui_widgets.cpp"),
    (Join-Path $ImGuiDir "backends\imgui_impl_dx9.cpp"),
    (Join-Path $ImGuiDir "backends\imgui_impl_win32.cpp")
)

foreach ($src in $ImGuiSources) {
    $base = [System.IO.Path]::GetFileNameWithoutExtension($src)
    $obj  = Join-Path $ObjDir "imgui_$base.o"
    $AllObjects += $obj
    $needs = (-not (Test-Path $obj)) -or ((Get-Item $src).LastWriteTimeUtc -gt (Get-Item $obj).LastWriteTimeUtc)
    if ($needs) {
        Write-Host "[IMGUI] Compiling $base.cpp" -ForegroundColor DarkCyan
        & $Compiler @CommonFlags "-Wno-unused-parameter" "-c" $src "-o" $obj
        if ($LASTEXITCODE -ne 0) { throw "Failed to compile $src" }
    }
}

# 2. Incrementally compile all 10 feature modules' .cpp files into uniquely prefixed .o files
foreach ($modFolder in $ModuleFolders) {
    $modSrcDir = Join-Path $WorkspaceDir "$modFolder\src"
    if (-not (Test-Path $modSrcDir)) { continue }

    $newestModHdrUtc = $NewestCommonHdrUtc
    foreach ($hf in (Get-ChildItem $modSrcDir -Filter "*.hpp" -ErrorAction SilentlyContinue)) {
        if ($hf.LastWriteTimeUtc -gt $newestModHdrUtc) { $newestModHdrUtc = $hf.LastWriteTimeUtc }
    }

    $cppFiles = @(Get-ChildItem $modSrcDir -Filter "*.cpp")
    foreach ($cpp in $cppFiles) {
        $base = [System.IO.Path]::GetFileNameWithoutExtension($cpp.Name)
        $obj  = Join-Path $ObjDir "${modFolder}_${base}.o"
        $AllObjects += $obj

        $needs = (-not (Test-Path $obj))
        if (-not $needs) {
            $objTime = (Get-Item $obj).LastWriteTimeUtc
            if ($cpp.LastWriteTimeUtc -gt $objTime -or $newestModHdrUtc -gt $objTime) {
                $needs = $true
            }
        }
        if ($needs) {
            Write-Host "[MOD]   Compiling $modFolder/$($cpp.Name)" -ForegroundColor Cyan
            & $Compiler @CommonFlags @WarnFlags "-I$modSrcDir" "-c" $cpp.FullName "-o" $obj
            if ($LASTEXITCODE -ne 0) { throw "Failed to compile $($cpp.FullName)" }
        }
    }
}

# 3. Compile unified_main.cpp
$UnifiedMain = Join-Path $ProjectDir "src\unified_main.cpp"
$UnifiedObj  = Join-Path $ObjDir "unified_main.o"
$AllObjects += $UnifiedObj
$needsUnified = (-not (Test-Path $UnifiedObj)) -or
                ((Get-Item $UnifiedMain).LastWriteTimeUtc -gt (Get-Item $UnifiedObj).LastWriteTimeUtc) -or
                ($NewestCommonHdrUtc -gt (Get-Item $UnifiedObj).LastWriteTimeUtc)
if ($needsUnified) {
    Write-Host "[MAIN]  Compiling ModDev_Unified/unified_main.cpp" -ForegroundColor Cyan
    & $Compiler @CommonFlags @WarnFlags "-c" $UnifiedMain "-o" $UnifiedObj
    if ($LASTEXITCODE -ne 0) { throw "Failed to compile $UnifiedMain" }
}

# 4. Link ONE unified GTASAV.asi binary
$LinkFlags = @(
    "-m32",
    "-shared",
    "-static",
    "-static-libgcc",
    "-static-libstdc++",
    "-Wl,--kill-at",
    "-ld3d9",
    "-ldwmapi",
    "-lwinmm",
    "-luser32",
    "-lgdi32",
    "-lshell32"
)
if (-not $Debug) { $LinkFlags += "-s" }

Write-Host "[LINK]  Linking $($AllObjects.Count) object(s) -> $OutAsi" -ForegroundColor Yellow
& $Compiler @AllObjects -o $OutAsi @LinkFlags
if ($LASTEXITCODE -ne 0) { throw "Link failed with exit code $LASTEXITCODE" }

$SizeKB = [math]::Round((Get-Item $OutAsi).Length / 1024, 1)
Write-Host "[OK]    Built unified $OutAsi ($SizeKB KB)" -ForegroundColor Green

if (Test-Path $ObjDump) {
    $Header  = & $ObjDump -f $OutAsi | Select-String "file format"
    $Imports = & $ObjDump -p $OutAsi | Select-String "DLL Name:"
    Write-Host "[VERIFY] $Header" -ForegroundColor DarkGray
    Write-Host "[VERIFY] Imports: $(($Imports | ForEach-Object { $_.ToString().Trim() }) -join ', ')" -ForegroundColor DarkGray
}

# 5. Stage unified dist\GTASAV\ bundle (GTASAV.asi + GTASAV.ini + lang\ + icons\)
if (-not $NoDist) {
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

    # Clean legacy standalone GTA5*.asi & GTA5*.ini (keep user's GTA5Controls.ini if present)
    foreach ($oldAsi in (Get-ChildItem $DistDir -Filter "GTA5*.asi" -ErrorAction SilentlyContinue)) {
        Remove-Item -Force $oldAsi.FullName
    }
    foreach ($oldIni in (Get-ChildItem $DistDir -Filter "GTA5*.ini" -ErrorAction SilentlyContinue)) {
        if ($oldIni.Name -ne "GTA5Controls.ini") {
            Remove-Item -Force $oldIni.FullName
        }
    }

    Copy-Item -Force $OutAsi (Join-Path $DistDir "$ModName.asi")

    $DefaultIni = Join-Path $ProjectDir "config\$ModName.ini"
    $TargetIni  = Join-Path $DistDir "$ModName.ini"
    if ((Test-Path $DefaultIni) -and ($OverwriteIni -or (-not (Test-Path $TargetIni)))) {
        Copy-Item -Force $DefaultIni $TargetIni
    }

    $LangSrcDir = Join-Path $WorkspaceDir "ModDev_UIKit\config\lang"
    if (Test-Path $LangSrcDir) {
        $LangDstDir = Join-Path $DistDir "lang"
        New-Item -ItemType Directory -Force -Path $LangDstDir | Out-Null
        foreach ($lf in (Get-ChildItem $LangSrcDir -Filter "*.ini")) {
            $dstLang = Join-Path $LangDstDir $lf.Name
            if ($OverwriteIni -or (-not (Test-Path $dstLang))) {
                Copy-Item -Force $lf.FullName $dstLang
            }
        }
    }

    $IconsSrcDir = Join-Path $WorkspaceDir "ModDev_Common\third_party\icons"
    if (Test-Path $IconsSrcDir) {
        $IconsDstDir = Join-Path $DistDir "icons"
        New-Item -ItemType Directory -Force -Path $IconsDstDir | Out-Null
        foreach ($tf in @("lucide.ttf", "promptfont.ttf")) {
            $srcTtf = Join-Path $IconsSrcDir $tf
            if (Test-Path $srcTtf) {
                Copy-Item -Force $srcTtf (Join-Path $IconsDstDir $tf)
            }
        }
    }

    Write-Host "[DIST]  Staged unified bundle at $DistDir\$ModName.asi" -ForegroundColor Green
}
