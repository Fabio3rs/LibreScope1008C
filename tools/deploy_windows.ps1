# Script de empacotamento e distribuicao standalone para Windows (x64)
# LibreScope1008C Native (C++23 & Qt Quick)
[CmdletBinding()]
param(
    [string]$BuildDir = "build_qt6_official",
    [string]$OutDir = "dist/LibreScope1008C-v1.0.0-windows-x64"
)

$ErrorActionPreference = "Stop"

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " LibreScope 1008C - Windows Deployment & Packaging (G39)  " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$rootDir = (Get-Item "$scriptDir\..").FullName
Set-Location $rootDir

if (-not (Test-Path "$BuildDir/hantek_quick.exe")) {
    Write-Host "[1/6] Compilando executaveis com Ninja..." -ForegroundColor Yellow
    $env:PATH = "C:\Qt6\6.7.0\mingw_64\bin;C:\Qt6\Tools\mingw1310_64\bin;C:\Qt6\Tools\Ninja;$env:PATH"
    ninja -C $BuildDir all
} else {
    Write-Host "[1/6] Executaveis prontos em $BuildDir." -ForegroundColor Green
}

if (Test-Path $OutDir) {
    Remove-Item -Recurse -Force $OutDir
}
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

Write-Host "[2/6] Copiando binarios principais..." -ForegroundColor Green
$binaries = @(
    "hantek_quick.exe",
    "librescope_acqd.exe",
    "hantek_cli.exe",
    "librescope_doctor.exe",
    "librescope_export.exe",
    "librescope_recovery.exe"
)

foreach ($b in $binaries) {
    $src = Join-Path $BuildDir $b
    if (Test-Path $src) {
        Copy-Item $src $OutDir
        Write-Host "      + $b" -ForegroundColor Gray
    } else {
        Write-Warning "Binario $b nao encontrado em $BuildDir"
    }
}

Write-Host "[3/6] Implantando runtime Qt 6 e modulos QML com windeployqt..." -ForegroundColor Green
$windeploy = "C:\Qt6\6.7.0\mingw_64\bin\windeployqt.exe"
if (Test-Path $windeploy) {
    & $windeploy --qmldir "$rootDir/qml" --plugindir "$OutDir/plugins" --no-translations "$OutDir/hantek_quick.exe"
} else {
    Write-Warning "windeployqt nao encontrado em C:\Qt6\6.7.0\mingw_64\bin"
}

Write-Host "[4/6] Copiando biblioteca libusb-1.0..." -ForegroundColor Green
$libusbSrc = "$rootDir/libusb-1.0.30/MinGW64/dll/libusb-1.0.dll"
if (Test-Path $libusbSrc) {
    Copy-Item $libusbSrc $OutDir
} elseif (Test-Path "$rootDir/.work/ci-sdk/MinGW64/dll/libusb-1.0.dll") {
    Copy-Item "$rootDir/.work/ci-sdk/MinGW64/dll/libusb-1.0.dll" $OutDir
}

Write-Host "[5/6] Copiando presets automotivos, regras udev, drivers e documentacao..." -ForegroundColor Green
# Presets AMR
$targetWfm = Join-Path $OutDir "Hantek1008C/Auto/wfm"
New-Item -ItemType Directory -Path $targetWfm -Force | Out-Null
if (Test-Path "$rootDir/Hantek1008C/Auto/wfm") {
    Copy-Item "$rootDir/Hantek1008C/Auto/wfm/*.amr" $targetWfm
}

# Driver WinUSB e udev
$targetInstaller = Join-Path $OutDir "installer/windows"
New-Item -ItemType Directory -Path $targetInstaller -Force | Out-Null
Copy-Item "$rootDir/installer/windows/*" $targetInstaller

$targetUdev = Join-Path $OutDir "udev"
New-Item -ItemType Directory -Path $targetUdev -Force | Out-Null
Copy-Item "$rootDir/udev/*" $targetUdev

# Docs
Copy-Item "$rootDir/README.md" $OutDir
if (Test-Path "$rootDir/LICENSE") { Copy-Item "$rootDir/LICENSE" $OutDir }

Write-Host "[6/6] Criando arquivo compactado ZIP para distribuicao..." -ForegroundColor Green
$distDir = Split-Path -Parent $OutDir
$zipPath = "$distDir/LibreScope1008C-v1.0.0-windows-x64.zip"
if (Test-Path $zipPath) { Remove-Item $zipPath }
Compress-Archive -Path "$OutDir/*" -DestinationPath $zipPath

Write-Host "==========================================================" -ForegroundColor Green
Write-Host " [OK] Pacote de distribuicao criado com sucesso:" -ForegroundColor Green
Write-Host "      Diretorio: $OutDir" -ForegroundColor White
Write-Host "      Arquivo:   $zipPath" -ForegroundColor White
Write-Host "==========================================================" -ForegroundColor Green
