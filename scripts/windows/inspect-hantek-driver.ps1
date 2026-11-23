[CmdletBinding(SupportsShouldProcess)]
param(
    [string]$InstanceId,
    [string]$ExportVendorDriver
)

$ErrorActionPreference = 'Stop'
$hardwareId = 'USB\VID_0783&PID_5725'
$matchesFound = @(Get-PnpDevice -PresentOnly | Where-Object {
    $_.InstanceId.StartsWith($hardwareId + '\', [StringComparison]::OrdinalIgnoreCase)
})
if ($InstanceId) {
    $matchesFound = @($matchesFound | Where-Object InstanceId -eq $InstanceId)
}
if ($matchesFound.Count -ne 1) {
    throw "Expected one present Hantek 0783:5725, found $($matchesFound.Count). Check passthrough or specify -InstanceId."
}
$device = $matchesFound[0]
$properties = @{}
Get-PnpDeviceProperty -InstanceId $device.InstanceId | ForEach-Object {
    $properties[$_.KeyName] = $_.Data
}
$inf = $properties['DEVPKEY_Device_DriverInfPath']
$state = [ordered]@{
    InstanceId = $device.InstanceId
    Status = [string]$device.Status
    ProblemCode = $properties['DEVPKEY_Device_ProblemCode']
    Service = $properties['DEVPKEY_Device_Service']
    Provider = $properties['DEVPKEY_Device_DriverProvider']
    Version = $properties['DEVPKEY_Device_DriverVersion']
    PublishedInf = $inf
}
[pscustomobject]$state
if (-not $ExportVendorDriver) { return }
if ($state.Service -ne 'DSO6CDE' -or $state.Provider -notmatch 'Hantek' -or $inf -notmatch '^oem[0-9]+\.inf$') {
    throw 'Vendor export requires the installed Hantek driver. Preserve any previous vendor backup.'
}
if (-not $PSCmdlet.ShouldProcess($ExportVendorDriver, "Export $inf and verify its signed catalog")) { return }
$dir = New-Item -ItemType Directory -Path $ExportVendorDriver -ErrorAction Stop
& pnputil.exe /export-driver $inf $dir.FullName
if ($LASTEXITCODE -ne 0) { throw "PnPUtil export failed ($LASTEXITCODE)" }
$files = @(Get-ChildItem -LiteralPath $dir.FullName -Recurse -File)
$vendorInf = @($files | Where-Object Name -ieq 'hantek1008.inf')
$catalog = @($files | Where-Object Extension -ieq '.cat')
if ($vendorInf.Count -ne 1 -or $catalog.Count -ne 1 -or -not ($files.Extension -contains '.sys')) {
    throw 'Export incomplete: INF, CAT and SYS are required.'
}
if ((Get-AuthenticodeSignature -LiteralPath $catalog[0].FullName).Status -ne 'Valid') {
    throw 'The exported catalog signature could not be validated.'
}
$state['RestoreInf'] = $vendorInf[0].FullName
$state['SHA256'] = @($files | Get-FileHash -Algorithm SHA256 | Select-Object Path, Hash)
$state | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $dir.FullName 'backup.json') -Encoding UTF8
