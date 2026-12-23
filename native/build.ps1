param([string]$Compiler = 'clang++.exe', [string]$OutputDirectory)
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot '..\bin\native'
if ($OutputDirectory) { $out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory) }
New-Item -ItemType Directory -Force -Path $out | Out-Null
$clang = Get-Command $Compiler -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
$useMinGW = $false
if ($clang) {
    $target = & $clang.Source -dumpmachine
    $useMinGW = $LASTEXITCODE -eq 0 -and $target -match '^x86_64-.*(mingw|windows-gnu)'
}
if (!$useMinGW) {
    if ($PSBoundParameters.ContainsKey('Compiler')) { throw 'Expected an x64 MinGW-targeting clang++' }
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'Install MSVC x64 or supply LLVM MinGW clang++' }
    # Do not let cmd.exe expand environment references embedded in build paths.
    if (("$vs$PSScriptRoot$out") -match '[%!"\r\n]') { throw 'Unsupported character in MSVC build path' }
    $env:VSCMD_SKIP_SENDTELEMETRY = '1'
    $compile = 'call "{0}\VC\Auxiliary\Build\vcvars64.bat" && rc /nologo /I "{1}" /fo "{2}\native.res" "{1}\native.rc" && cl /nologo /std:c++20 /O2 /GS /guard:cf /EHsc /MT /utf-8 /W3 /DUNICODE /D_UNICODE /DNOMINMAX /D_WIN32_WINNT=0x0A00 "{1}\main.cpp" "{2}\native.res" /Fo"{2}\main.obj" /Fe"{2}\DimmerNative.exe" /link /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /guard:cf /SUBSYSTEM:WINDOWS user32.lib shlwapi.lib advapi32.lib gdiplus.lib gdi32.lib shell32.lib shcore.lib dwmapi.lib dxva2.lib ole32.lib oleaut32.lib wbemuuid.lib taskschd.lib wtsapi32.lib uuid.lib' -f $vs,$PSScriptRoot,$out
    & "$env:SystemRoot\System32\cmd.exe" /d /v:off /c $compile
} else {
    $windres = Join-Path (Split-Path $clang.Source) 'x86_64-w64-mingw32-windres.exe'
    if (!(Test-Path -LiteralPath $windres)) { $windres = 'windres.exe' }
    & $windres -I "$PSScriptRoot" -i "$PSScriptRoot\native.rc" -O coff -o "$out\native.o"
    if ($LASTEXITCODE) { throw 'Resource compilation failed' }
    & $clang.Source -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNOMINMAX -municode -mwindows -static -s "$PSScriptRoot\main.cpp" "$out\native.o" -o "$out\DimmerNative.exe" -lgdiplus -lgdi32 -lshell32 -lshcore -ldwmapi -ldxva2 -lole32 -loleaut32 -lwbemuuid -ltaskschd -lwtsapi32 -luuid -ladvapi32 -lshlwapi
}
if ($LASTEXITCODE) { throw 'Native build failed' }
Get-Item "$out\DimmerNative.exe" | Select-Object FullName, Length
