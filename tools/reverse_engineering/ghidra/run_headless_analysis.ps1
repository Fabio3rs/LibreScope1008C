# Script PowerShell para execução reproduzível do Ghidra Headless no Hantek 1008C
param (
    [string]$GhidraDir = "C:\ghidra_12.2_PUBLIC",
    [string]$ProjectDir = "$PSScriptRoot\ghidra_project",
    [string]$TargetBinary = "Hantek1008C\MeasDll.dll"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path "$GhidraDir\support\analyzeHeadless.bat")) {
    Write-Error "Ghidra analyzeHeadless.bat não encontrado em $GhidraDir\support\"
}

$AbsBinary = Resolve-Path $TargetBinary
$BinaryDir = Split-Path $AbsBinary -Parent
$BinaryName = Split-Path $AbsBinary -Leaf

if (-not (Test-Path $ProjectDir)) {
    New-Item -ItemType Directory -Path $ProjectDir | Out-Null
}

$ScriptPath = "$PSScriptRoot"

Write-Host "=========================================================="
Write-Host "Executando Ghidra Headless Analyzer..."
Write-Host "Ghidra: $GhidraDir"
Write-Host "Projeto: $ProjectDir"
Write-Host "Alvo: $AbsBinary"
Write-Host "Script: $ScriptPath\ExportFunctionsAndXrefs.java"
Write-Host "=========================================================="

& "$GhidraDir\support\analyzeHeadless.bat" `
    $ProjectDir `
    "LibreScopeProject" `
    -import $AbsBinary `
    -scriptPath $ScriptPath `
    -postScript "ExportFunctionsAndXrefs.java" `
    -overwrite `
    -readOnly

Write-Host "Análise concluída com sucesso."
