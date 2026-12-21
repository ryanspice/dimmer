[CmdletBinding()]
param([string]$MakeNSIS)

$ErrorActionPreference = 'Stop'
if (!$MakeNSIS) {
    $command = Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) { $MakeNSIS = $command.Source }
    else {
        $MakeNSIS = @(
            "${env:ProgramFiles(x86)}\NSIS\makensis.exe"
            "$env:LOCALAPPDATA\tauri\NSIS\makensis.exe"
        ) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
    }
}
if (!$MakeNSIS) { throw 'Install NSIS 3 or supply -MakeNSIS with its executable path.' }
$root = Split-Path $PSScriptRoot
$out = Join-Path $root 'bin\installer'
$payload = Join-Path $out 'payload'
& "$PSScriptRoot\build.ps1" -OutputDirectory $payload | Out-Host
$binary = Join-Path $payload 'DimmerNative.exe'
$version = (Get-Item $binary).VersionInfo.ProductVersion
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'Unexpected Dimmer version' }
$installer = Join-Path $out "DimmerNative-$version-x64-Setup.exe"
& $MakeNSIS /V3 "/DVERSION=$version" "/DBINARY=$binary" "/DOUTPUT=$installer" "$PSScriptRoot\installer.nsi"
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $installer)) { throw 'Installer build failed' }
Get-FileHash -LiteralPath $installer
