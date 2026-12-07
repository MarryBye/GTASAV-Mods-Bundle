param(
    [string]$Version = "",
    [switch]$CreateZips,
    [switch]$Debug,
    [switch]$OverwriteIni,
    [switch]$CleanObj,
    [switch]$Standalone,
    [string[]]$Only = @()
)

$ErrorActionPreference = "Stop"
$RootDir      = $PSScriptRoot
$DistRoot     = Join-Path $RootDir "dist"
$DistBundle   = Join-Path $DistRoot "GTASAV"

if ([string]::IsNullOrWhiteSpace($Version)) {
    try {
        $tag = (& git -C $RootDir describe --tags --abbrev=0 2>$null)
        if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($tag)) {
            $Version = $tag.Trim()
        } else {
            $Version = "dev"
        }
    } catch {
        $Version = "dev"
    }
}

if (-not $Standalone -and $Only.Count -eq 0) {
    Write-Host "=== Building Unified GTASAV.asi ($Version -> dist\GTASAV\) ===" -ForegroundColor Cyan
    $unifiedScript = Join-Path $RootDir "ModDev_Unified\build.ps1"
    $buildArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $unifiedScript)
    if ($Debug)        { $buildArgs += "-Debug" }
    if ($OverwriteIni) { $buildArgs += "-OverwriteIni" }
    if ($CleanObj)     { $buildArgs += "-CleanObj" }

    & powershell @buildArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build unified GTASAV.asi"
    }

    if ($CreateZips) {
        $BundleZip = Join-Path $DistRoot "GTASAV-$Version.zip"
        if (Test-Path $BundleZip) { Remove-Item -Force $BundleZip }
        Compress-Archive -Path $DistBundle -DestinationPath $BundleZip -Force
        Write-Host "[PACK] Created $BundleZip" -ForegroundColor Green
    }

    Write-Host "=== Done! Unified GTASAV.asi ready in $DistBundle ===" -ForegroundColor Cyan
    exit 0
}

# Optional legacy standalone per-module build mode (-Standalone or -Only <ModName>)
$AllMods = @(
    @{ Folder = "ModDev_UIKit";       Name = "GTA5UIKit" },
    @{ Folder = "ModDev_ModernMenu";  Name = "GTA5ModernMenu" },
    @{ Folder = "ModDev_Progression"; Name = "GTA5Progression" },
    @{ Folder = "ModDev_GTA5Weapons"; Name = "GTA5AmmuNation" },
    @{ Folder = "ModDev_GTA5Garage";  Name = "GTA5GarageAndTuning" },
    @{ Folder = "ModDev_Inventory";   Name = "GTA5Inventory" },
    @{ Folder = "ModDev_Phone";       Name = "GTA5Phone" },
    @{ Folder = "ModDev_EarlyUnlock"; Name = "GTA5EarlyUnlock" },
    @{ Folder = "ModDev_GTA5Physics"; Name = "GTA5Physics" }
)

if ($Only.Count -gt 0) {
    $ExpandedOnly = @($Only | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" })
    $Mods = @($AllMods | Where-Object { ($ExpandedOnly -contains $_.Name) -or ($ExpandedOnly -contains $_.Folder) })
    if ($Mods.Count -eq 0) {
        $valid = ($AllMods | ForEach-Object { $_.Name }) -join ", "
        throw "No matching mods for -Only ($($ExpandedOnly -join ', ')). Valid names: $valid"
    }
} else {
    $Mods = $AllMods
}

if ($Only.Count -eq 0 -and (Test-Path $DistBundle)) {
    Remove-Item -Recurse -Force $DistBundle
}
New-Item -ItemType Directory -Force -Path $DistBundle | Out-Null

Write-Host "=== Building $($Mods.Count) standalone GTA SA ASI plugin(s) ($Version -> dist\GTASAV\) ===" -ForegroundColor Cyan

foreach ($m in $Mods) {
    $script = Join-Path $RootDir "$($m.Folder)\build.ps1"
    $buildArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $script)
    if ($Debug) { $buildArgs += "-Debug" }
    if ($OverwriteIni) { $buildArgs += "-OverwriteIni" }

    & powershell @buildArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to build $($m.Name)"
    }
}

if ($CreateZips) {
    $BundleZip = Join-Path $DistRoot "GTASAV-$Version.zip"
    if (Test-Path $BundleZip) { Remove-Item -Force $BundleZip }
    Compress-Archive -Path $DistBundle -DestinationPath $BundleZip -Force
    Write-Host "[PACK] Created $BundleZip" -ForegroundColor Green
}

Write-Host "=== Done! ($($Mods.Count) standalone ASI plugin(s) built into $DistBundle) ===" -ForegroundColor Cyan
