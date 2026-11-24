# Script PowerShell para instalacao/vinculacao de driver WinUSB no Windows
# Requer privilegios de Administrador
[CmdletBinding()]
param(
    [switch]$Force
)

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " LibreScope 1008C - Instalador de Driver WinUSB (Windows) " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Warning "Este script necessita de privilegios administrativos para instalar pacotes de driver."
    Write-Host "Reiniciando em modo elevado..." -ForegroundColor Yellow
    Start-Process powershell.exe -ArgumentList ("-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`"") -Verb RunAs
    exit
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$infPath = Join-Path $scriptDir "hantek1008c_winusb.inf"

if (-not (Test-Path $infPath)) {
    Write-Error "Arquivo INF nao encontrado em: $infPath"
    exit 1
}

Write-Host "[1/2] Adicionando e instalando pacote de driver com pnputil..." -ForegroundColor Green
$pnpOutput = & pnputil.exe /add-driver "$infPath" /install 2>&1
Write-Host $pnpOutput

Write-Host "[2/2] Verificando presenca do dispositivo USB (VID: 0x0783, PID: 0x5725)..." -ForegroundColor Green
$dev = Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like "*VID_0783&PID_5725*" -or $_.InstanceId -like "*VID_0783&PID_1008*" }

if ($dev) {
    Write-Host "Dispositivo Hantek 1008C detectado:" -ForegroundColor Green
    $dev | Format-Table -Property FriendlyName, Status, Class, InstanceId -AutoSize
} else {
    Write-Host "Dispositivo nao conectado no momento. Ao conectar na porta USB, o Windows associara automaticamente o WinUSB." -ForegroundColor Yellow
}

Write-Host "[OK] Concluido com sucesso." -ForegroundColor Green
