# Script PowerShell para instalacao/vinculacao de driver WinUSB no Windows
# Requer privilegios de Administrador
[CmdletBinding()]
param(
    [switch]$Force,
    [switch]$Inspect,
    [switch]$ListCompatible
)

$ErrorActionPreference = 'Stop'

function Get-HantekDriverBinding {
    Get-PnpDevice -PresentOnly | Where-Object {
        $_.InstanceId -match '^USB\\VID_0783&PID_(5725|1008)\\'
    } | ForEach-Object {
        $device = $_
        $properties = @{}
        $keys = @(
            'DEVPKEY_Device_Service', 'DEVPKEY_Device_DriverInfPath',
            'DEVPKEY_Device_DriverProvider', 'DEVPKEY_Device_DriverVersion',
            'DEVPKEY_Device_HardwareIds'
        )
        Get-PnpDeviceProperty -InstanceId $device.InstanceId -KeyName $keys | ForEach-Object {
            $properties[$_.KeyName] = $_.Data
        }
        [pscustomobject]@{
            InstanceId = $device.InstanceId
            Status = $device.Status
            Service = $properties['DEVPKEY_Device_Service']
            Inf = $properties['DEVPKEY_Device_DriverInfPath']
            Provider = $properties['DEVPKEY_Device_DriverProvider']
            Version = $properties['DEVPKEY_Device_DriverVersion']
            HardwareIds = $properties['DEVPKEY_Device_HardwareIds']
        }
    }
}

if ($ListCompatible) {
    $bindings = @(Get-HantekDriverBinding)
    if (!$bindings.Count) {
        Write-Warning 'Nenhum dispositivo Hantek conectado.'
        exit 1
    }
    foreach ($binding in $bindings) {
        & pnputil.exe /enum-devices /instanceid $binding.InstanceId /drivers
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
    exit 0
}

if ($Inspect) {
    Get-HantekDriverBinding
    exit 0
}

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host " LibreScope 1008C - Instalador de Driver WinUSB (Windows) " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

$infPath = Join-Path $PSScriptRoot 'hantek1008c_winusb.inf'
if (!(Test-Path -LiteralPath $infPath -PathType Leaf)) {
    Write-Error "Arquivo INF nao encontrado em: $infPath" -ErrorAction Continue
    exit 1
}
$catalogEntry = Select-String -LiteralPath $infPath -Pattern '^\s*CatalogFile\s*=\s*([^;]+)' | Select-Object -First 1
if (!$catalogEntry) {
    Write-Error 'O INF nao declara o catalogo do pacote WinUSB.' -ErrorAction Continue
    exit 1
}
$catalogName = $catalogEntry.Matches[0].Groups[1].Value.Trim()
$catalogPath = Join-Path $PSScriptRoot $catalogName
if (!(Test-Path -LiteralPath $catalogPath -PathType Leaf)) {
    Write-Error "Catalogo ausente: $catalogPath. Use o pacote assinado completo ou associe WinUSB com Zadig." -ErrorAction Continue
    exit 1
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Warning "Este script necessita de privilegios administrativos para instalar pacotes de driver."
    Write-Host "Reiniciando em modo elevado..." -ForegroundColor Yellow
    $arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    if ($Force) { $arguments += ' -Force' }
    $elevated = Start-Process powershell.exe -ArgumentList $arguments -Verb RunAs -Wait -PassThru
    exit $elevated.ExitCode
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
