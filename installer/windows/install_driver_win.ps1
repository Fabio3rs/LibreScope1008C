# Script PowerShell para instalacao/vinculacao de driver WinUSB no Windows
# Requer privilegios de Administrador
[CmdletBinding()]
param(
    [switch]$Force,
    [switch]$Inspect
)

$ErrorActionPreference = 'Stop'

function Get-HantekDriverBinding {
    Get-PnpDevice -PresentOnly | Where-Object {
        $_.InstanceId -match '^USB\\VID_0783&PID_(5725|1008)\\'
    } | ForEach-Object {
        [pscustomobject]@{
            InstanceId = $_.InstanceId
            Status = $_.Status
            Service = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Service).Data
        }
    }
}

if ($Inspect) {
    Get-HantekDriverBinding
    exit 0
}

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " LibreScope 1008C - Instalador de Driver WinUSB (Windows) " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Warning "Este script necessita de privilegios administrativos para instalar pacotes de driver."
    Write-Host "Reiniciando em modo elevado..." -ForegroundColor Yellow
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($Force) { $arguments += ' -Force' }
    $elevated = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -Wait -PassThru
    exit $elevated.ExitCode
}

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$infPath = Join-Path $scriptDir "hantek1008c_winusb.inf"

if (-not (Test-Path $infPath)) {
    Write-Error "Arquivo INF nao encontrado em: $infPath"
    exit 1
}

Write-Host "[1/2] Adicionando e instalando pacote de driver com pnputil..." -ForegroundColor Green
& pnputil.exe /add-driver "$infPath" /install
$pnpCode = $LASTEXITCODE
if ($pnpCode -ne 0) { exit $pnpCode }

Write-Host "[2/2] Verificando presenca do dispositivo USB (VID: 0x0783, PID: 0x5725)..." -ForegroundColor Green
$bindings = @(Get-HantekDriverBinding)

if (!$bindings.Count) {
    Write-Warning "Pacote registrado. Conecte o Hantek e confira a associacao com -Inspect."
    exit 0
}
$bindings | Format-Table -AutoSize
if ($bindings | Where-Object { $_.Service -ne 'WinUSB' -or $_.Status -ne 'OK' }) {
    Write-Warning "A associacao WinUSB ainda nao esta ativa em todos os dispositivos Hantek presentes."
    exit 1
}

Write-Host "[OK] Concluido com sucesso." -ForegroundColor Green
