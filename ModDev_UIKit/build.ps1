param(
    [switch]$Debug,
    [switch]$OverwriteIni,
    [switch]$NoDist
)

$ErrorActionPreference = "Stop"

$ProjectDir   = $PSScriptRoot
$WorkspaceDir = Split-Path -Parent $ProjectDir
$BuildDir     = Join-Path $ProjectDir "build"
$ImGuiDir     = Join-Path $WorkspaceDir "ModDev_Common\third_party\imgui"
$ImGuiSubDir  = if ($Debug) { "imgui_obj_dbg" } else { "imgui_obj_rel" }
$ImGuiObjDir  = Join-Path $BuildDir $ImGuiSubDir
$DistDir      = Join-Path $WorkspaceDir "dist\GTASAV"
$Compiler     = "C:\msys64\mingw32\bin\g++.exe"
$ObjDump      = "C:\msys64\mingw32\bin\objdump.exe"
$ModName      = "GTA5UIKit"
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

New-Item -ItemType Directory -Force -Path $BuildDir    | Out-Null
New-Item -ItemType Directory -Force -Path $ImGuiObjDir | Out-Null
$env:PATH = "$(Split-Path -Parent $Compiler);$env:PATH"

$CommonFlags = @(
    "-std=c++20",
    "-m32",
    "-I$(Join-Path $ProjectDir 'src')",
    "-I$(Join-Path $WorkspaceDir 'ModDev_Common')",
    "-I$ImGuiDir",
    "-I$(Join-Path $ImGuiDir 'backends')",
    "-DWIN32_LEAN_AND_MEAN",
    "-DNOMINMAX",
    "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS"
)
if ($Debug) { $CommonFlags += @("-O0", "-g", "-DMOD_DEBUG=1") } else { $CommonFlags += @("-O2") }

# 1. Incrementally compile cached Dear ImGui core + DX9/Win32 backend object files
$ImGuiSources = @(
    (Join-Path $ImGuiDir "imgui.cpp"),
    (Join-Path $ImGuiDir "imgui_draw.cpp"),
    (Join-Path $ImGuiDir "imgui_tables.cpp"),
    (Join-Path $ImGuiDir "imgui_widgets.cpp"),
    (Join-Path $ImGuiDir "backends\imgui_impl_dx9.cpp"),
    (Join-Path $ImGuiDir "backends\imgui_impl_win32.cpp")
)

$ImGuiObjects = @()
foreach ($src in $ImGuiSources) {
    $base = [System.IO.Path]::GetFileNameWithoutExtension($src)
    $obj  = Join-Path $ImGuiObjDir "$base.o"
    $ImGuiObjects += $obj
    $needsCompile = (-not (Test-Path $obj)) -or ((Get-Item $src).LastWriteTimeUtc -gt (Get-Item $obj).LastWriteTimeUtc)
    if ($needsCompile) {
        Write-Host "[IMGUI] Compiling $base.cpp" -ForegroundColor DarkCyan
        & $Compiler @CommonFlags "-Wno-unused-parameter" "-c" $src "-o" $obj
        if ($LASTEXITCODE -ne 0) { throw "Failed to compile $src" }
    }
}

# 2. Compile GTA5UIKit sources & link with ImGui objects + D3D9
$Sources = @(Get-ChildItem (Join-Path $ProjectDir "src") -Filter "*.cpp" | ForEach-Object { $_.FullName })
if ($Sources.Count -eq 0) {
    throw "No .cpp source files found in src/"
}

$Flags = @($CommonFlags) + @(
    "-shared",
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers"
)
if (-not $Debug) { $Flags += "-s" }

$LinkFlags = @(
    "-static",
    "-static-libgcc",
    "-static-libstdc++",
    "-Wl,--kill-at",
    "-ld3d9",
    "-ldwmapi",
    "-luser32",
    "-lgdi32",
    "-lshell32"
)

Write-Host "[BUILD] Compiling $($Sources.Count) source file(s) + Dear ImGui -> $OutAsi" -ForegroundColor Cyan
& $Compiler @Flags @Sources @ImGuiObjects -o $OutAsi @LinkFlags
if ($LASTEXITCODE -ne 0) { throw "Compilation failed with exit code $LASTEXITCODE" }

$SizeKB = [math]::Round((Get-Item $OutAsi).Length / 1024, 1)
Write-Host "[OK] Built $OutAsi ($SizeKB KB)" -ForegroundColor Green

if (Test-Path $ObjDump) {
    $Header = & $ObjDump -f $OutAsi | Select-String "file format"
    $Imports = & $ObjDump -p $OutAsi | Select-String "DLL Name:"
    Write-Host "[VERIFY] $Header" -ForegroundColor DarkGray
    Write-Host "[VERIFY] Imports: $(($Imports | ForEach-Object { $_.ToString().Trim() }) -join ', ')" -ForegroundColor DarkGray
}

if (-not $NoDist) {
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
    Copy-Item -Force $OutAsi (Join-Path $DistDir "$ModName.asi")
    $DefaultIni = Join-Path $ProjectDir "config\$ModName.ini"
    $TargetIni  = Join-Path $DistDir "$ModName.ini"
    if ((Test-Path $DefaultIni) -and ($OverwriteIni -or (-not (Test-Path $TargetIni)))) {
        Copy-Item -Force $DefaultIni $TargetIni
    }
    $LangSrcDir = Join-Path $ProjectDir "config\lang"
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
    Write-Host "[DIST] Copied to $DistDir\$ModName.asi" -ForegroundColor Green
}
