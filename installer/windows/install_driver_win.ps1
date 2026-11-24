# Script PowerShell para instalacao/vinculacao de driver WinUSB no Windows
# Requer privilegios de Administrador
[CmdletBinding()]
param(
    [switch]$Force,
    [switch]$Inspect,
    [switch]$ListCompatible,
    [string]$BackupDirectory,
    [string]$VerifyBackup,
    [string]$InstanceId
)

$ErrorActionPreference = 'Stop'
if ($InstanceId -and !($Inspect -or $ListCompatible -or $BackupDirectory)) {
    Write-Error '-InstanceId so pode ser usado em consultas e exportacao.' -ErrorAction Continue
    exit 2
}

if ($VerifyBackup) {
    $directory = (Get-Item -LiteralPath $VerifyBackup).FullName
    $manifest = Get-Content -LiteralPath (Join-Path $directory 'driver-backup.json') -Raw | ConvertFrom-Json
    $files = @(Get-ChildItem -LiteralPath $directory -Recurse -File |
        Where-Object FullName -ne (Join-Path $directory 'driver-backup.json'))
    if ($files.Count -ne @($manifest.Files).Count -or
        !($files | Where-Object Extension -eq '.inf') -or
        !($files | Where-Object Extension -eq '.cat')) {
        Write-Error 'Os arquivos do backup nao correspondem ao manifesto.' -ErrorAction Continue
        exit 1
    }
    foreach ($file in $files) {
        $relative = $file.FullName.Substring($directory.Length + 1)
        $entry = @($manifest.Files | Where-Object Path -eq $relative)
        if ($entry.Count -ne 1 -or $entry[0].SHA256 -ne (Get-FileHash -LiteralPath $file.FullName).Hash) {
            Write-Error "SHA-256 divergente: $relative" -ErrorAction Continue
            exit 1
        }
        if ($file.Extension -eq '.cat' -and
            (Get-AuthenticodeSignature -LiteralPath $file.FullName).Status -ne 'Valid') {
            Write-Error "Assinatura invalida ou nao verificada: $relative" -ErrorAction Continue
            exit 1
        }
    }
    Write-Host 'Backup verificado.'
    exit 0
}

function Get-HantekDriverBinding {
    Get-PnpDevice -PresentOnly | Where-Object {
        $_.InstanceId -match '^USB\\VID_0783&PID_(5725|1008)\\' -and
            (!$InstanceId -or $_.InstanceId -eq $InstanceId)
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

if ($BackupDirectory) {
    $bindings = @(Get-HantekDriverBinding)
    if ($bindings.Count -ne 1 -or $bindings[0].Inf -notmatch '^oem[0-9]+\.inf$') {
        Write-Error 'Selecione uma unica instancia Hantek com pacote OEM ativo usando -InstanceId.' -ErrorAction Continue
        exit 1
    }
    $binding = $bindings[0]
    $directory = New-Item -ItemType Directory -Path $BackupDirectory
    & pnputil.exe /export-driver $binding.Inf $directory.FullName
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $payload = @(Get-ChildItem -LiteralPath $directory.FullName -Recurse -File)
    $catalogs = @($payload | Where-Object Extension -eq '.cat')
    if (!($payload | Where-Object Extension -eq '.inf') -or !$catalogs.Count) {
        Write-Error 'A exportacao nao produziu INF e catalogo.' -ErrorAction Continue
        exit 1
    }
    $signatures = @(foreach ($catalog in $catalogs) {
        $signature = Get-AuthenticodeSignature -LiteralPath $catalog.FullName
        [ordered]@{
            Path = $catalog.FullName.Substring($directory.FullName.Length + 1)
            Status = $signature.Status.ToString()
            Signer = $signature.SignerCertificate.Subject
        }
    })
    $manifest = [ordered]@{
        Driver = $binding
        CatalogSignatures = $signatures
        Files = @($payload | ForEach-Object {
            [ordered]@{
                Path = $_.FullName.Substring($directory.FullName.Length + 1)
                SHA256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
            }
        })
    }
    $manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $directory.FullName 'driver-backup.json') -Encoding UTF8
    if ($signatures | Where-Object { $_.Status -ne 'Valid' }) {
        Write-Warning 'Pacote exportado, mas a assinatura do catalogo nao foi validada.'
        exit 1
    }
    exit 0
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

Write-Host "[1/2] Registrando pacote de driver com pnputil..." -ForegroundColor Green
& pnputil.exe /add-driver "$infPath"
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
    Write-Warning "Pacote registrado. Para associar WinUSB, selecione a instancia do Hantek no Gerenciador de Dispositivos ou no Zadig."
    exit 1
}

Write-Host "[OK] Concluido com sucesso." -ForegroundColor Green
