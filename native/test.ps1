[CmdletBinding()]
param([switch]$Transparent, [string]$Binary = 'bin/native/DimmerNative.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$exe = (Resolve-Path (Join-Path $root $Binary)).Path
$dir = New-Item -ItemType Directory (Join-Path $root ('.ai/evidence/native-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')))
$mode = if ($Transparent) { '--check-transparent' } else { '--check' }
$cases = @(
    @{ Args = $mode; Expected = 0 },
    @{ Args = '--List'; Expected = 0 },
    @{ Args = '--MonitorNum=0 --Set=0'; Expected = 2 },
    @{ Args = '--All --Dim=91'; Expected = 2 },
    @{ Args = '--MonitorID=X --VCP=256:0'; Expected = 2 },
    @{ Args = '--Overlay --Panel'; Expected = 2 },
    @{ Args = '--List --Panel'; Expected = 2 }
)
$i = 0
foreach ($case in $cases) {
    $out = Join-Path $dir "command-$i.txt"
    # Start-Process -PassThru can lose ExitCode in Windows PowerShell 5.1.
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $exe
    $info.WorkingDirectory = $dir.FullName
    $info.Arguments = $case.Args
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $proc = [Diagnostics.Process]::Start($info)
    try {
        $output = $proc.StandardOutput.ReadToEndAsync()
        if (!$proc.WaitForExit(45000)) { throw "Test timed out. Inspect PID $($proc.Id) and $dir" }
        [IO.File]::WriteAllText($out, $output.GetAwaiter().GetResult())
        $code = $proc.ExitCode
    } finally {
        $proc.Dispose()
    }
    $line = "$($case.Args) exit $code"
    Add-Content (Join-Path $dir 'commands.txt') $line
    if ($code -ne $case.Expected) { throw "$line. Inspect $dir" }
    if ($i -eq 1 -and (Get-Item $out).Length -eq 0) { throw 'Empty display list' }
    $i++
}
$results = Get-Content (Join-Path $dir 'Dimmer-check.txt')
if ($results -match '^FAIL') { throw "Failed check in $dir" }
Get-FileHash $exe,(Join-Path $PSScriptRoot '*.hpp'),(Join-Path $PSScriptRoot 'main.cpp'),(Join-Path $PSScriptRoot 'version.h'),(Join-Path $PSScriptRoot 'native.rc') | Export-Csv (Join-Path $dir 'hashes.csv') -NoTypeInformation
$results
$dir.FullName
