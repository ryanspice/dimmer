# WinUI preview checks

These checks cover the original 0.1.0 preview. For the current Windows tray app, see [Dimmer Native verification](../native/README.md#verification).

From the repository root, use an x64 .NET SDK on Windows.

~~~powershell
dotnet build .\Dimmer.csproj -c Release
dotnet build .\tests\DesktopChecks.csproj -c Release
$exe = '.\bin\Release\net8.0-windows10.0.19041.0\win-x64\Dimmer.exe'
$probe = Start-Process -FilePath $exe -ArgumentList '--verify-hidden' -WindowStyle Hidden -PassThru -Wait
$probe.ExitCode
.\tests\bin\Release\net8.0-windows\DesktopChecks.exe --startup
~~~

The hidden probe exits with 0 after a successful launch, 3 if another preview owns the session or 4 if WinUI activation failed. The startup check briefly registers a test tray icon and exercises recovery. The optional `--bounds` and `--input` checks display a temporary 2% shade. The input check needs one click on its test button. See [black shade verification](Black-shade.md) for the optional color test.

The current preview falls back to the basic tray when the WinUI activation class is unavailable (0x80040111) or unregistered (0x80040154) before the application callback begins. The startup test injects both errors and checks that later failures still propagate.

## Results from 17 December 2026

## What failed and what changed

Spice-Book-2023 recorded .NET Runtime event 1026 and Application Error 1000 for Dimmer 0.1.0, PID 19848, at 03:17:12 local. The exception was COM error `0x80040111` in `Microsoft.UI.Xaml.Application.Start` before the XAML initialization callback. Windows Error Reporting also recorded APPCRASH. This proves a process crash. It does not establish the external cause or identify any separate short-lived launch.

The original portable build came from `c535e89` and included .NET 8.0.26. Both it and the local Release rebuild of `c464c51` passed the hidden check from the home directory. WinUI and Windows App Runtime DLL hashes agreed. The clean build included .NET 8.0.34. The [self-contained SDK defaults](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/self-contained-deploy/deploy-self-contained-apps) and the merged manifest already covered the XAML activation class. There was no evidence that a global runtime installation, changed system settings or a fixed working directory would solve the error.

The new guard handles just that HRESULT before the callback. Normal startup retains WinUI. Recovery uses the existing Windows Forms runtime for the same tray commands and passive shade. A failed WinUI probe returns 4 and a duplicate probe returns 3. Late or unrelated exceptions propagate. The recovery path passed an injected-error test on both machines. Neither successful normal launch proves which controls were used, or that the original OS failure can no longer occur.

## Evidence for the startup checkpoint

Both hosts reported Windows build 26300 and one active display per check. Each Release build used an isolated source branch based on `c464c514fe78d67e198aeb9ffc26c7eb8dc76fab`. The executable still reports the base commit because the changes were tested before commit. These results cover that local startup checkpoint only.

| Check | Spice-Book-2023 | Spice-PC-2023 |
| --- | --- | --- |
| Compiler | Isolated x64 .NET SDK 10.0.405, MSBuild 18.9.25 | Existing x64 SDK 8.0.428, MSBuild 17.11.71 |
| Hidden startup | PID 9564, exit 0 | PID 41168, exit 0 |
| Injected recovery | Shell confirmed PID 11644, removed on exit | Shell confirmed PID 38672, removed on exit |
| Normal launch | PID 23772, session 1, independent tray checks through 1,329.5 s | PID 41520, session 1, tray checked through 52.8 s and process still responding after 17 minutes |
| Shell registration | HRESULT 0, nonempty icon bounds | HRESULT 0, nonempty icon bounds |
| 2% test layer | Native hit-test, button click and target after clear passed | Native hit-test, button click and target after clear passed |
| Sample duration | 30.247 s | 30.133 s |
| Process CPU time | 0.015625 s | 0 s recorded |
| Mean working set | 95.24 MiB | 108.81 MiB |
| Mean private memory | 25.23 MiB | 124.21 MiB |

The test used the production `DimLayer` source and its own button, with automatic cleanup. Shell checks used [Shell_NotifyIconGetRect](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicongetrect) for the verified process and the first [.NET 8 NotifyIcon ID](https://github.com/dotnet/winforms/blob/v8.0.26/src/System.Windows.Forms/src/System/Windows/Forms/NotifyIcon.cs). Shell registration does not prove flyout usability. No full taskbar, monitor-resize, dock, touch, sleep or lock acceptance was recorded. Other Windows versions, macOS and Linux remain unverified.

Samples measured each idle process after startup, with no requested dimming changes, using process CPU deltas and six memory samples five seconds apart. Zero recorded CPU time means no increment was visible at this resolution. No matched old-app baseline, hardware backlight change, panel luminance, system-wide power, GPU or DWM measurements were taken. No power-saving or percentage-improvement claim follows.

## Surface Book shade check

The test used one 3000 × 2000 display. Windows reported the working area as (0, 84) at 3000 × 1916. At 2% the black layer covered (0, 0) at 3000 × 2000, including the 84-pixel taskbar strip. Its native window was layered, transparent to input, non-activating and marked as a tool window. Windows returned a constant alpha of 5/255. This value describes software opacity. It does not measure physical brightness.

`DesktopChecks --bounds` first verified the full rectangle, then resized only the test layer to half width and height. A local `WM_SETTINGCHANGE` sent to its own production notification sink restored the same window to the full monitor. Clearing the test shade destroyed its native handle. No Windows display settings changed. Actual resolution, rotation, docking and taskbar interaction still need separate tests.

### One bounded overlay sample

`DesktopChecks --sample` ran the production layer in a separate process, PID 1172, on AC power. The replacement tray stayed running. Each phase measured process CPU time from start to finish and sampled memory every five seconds, with layer creation or destruction outside the timed interval. The tester verified the layer at the beginning and end of the active phase and cleared it before exit.

| Test shade | Elapsed time | CPU seconds | Mean working set | Mean private memory | Memory samples |
| --- | ---: | ---: | ---: | ---: | ---: |
| Clear, first | 10.0239 s | 0.093750 | 39.178 MiB | 9.107 MiB | 2 |
| 2% | 20.0061 s | 0.046875 | 39.940 MiB | 9.137 MiB | 4 |
| Clear, last | 10.0245 s | 0 recorded | 39.986 MiB | 9.113 MiB | 2 |

These are tester totals, including message-loop and sampling overhead. Startup work, runtime warm-up and the coarse CPU counter matter at this scale. The two clear periods disagree. This run cannot establish the incremental cost of dimming or a percentage improvement.

The original 2.0.1.0 executable still matched SHA-256 `3251630556D4979D5126D4525318C94DA12FEFEC7013D9F118E68AA7E707D504`. The user had closed it. A graceful exit had previously required user intervention, so the test avoided relaunching it and stacking two overlays. A matched old-app comparison needs a separate controlled session with one dimmer at a time, matching display content, brightness, power source and duration. Spicebook stayed on AC, so there is no battery-discharge figure. No luminance or wall-power meter was available.

## Tooling and rollback

Spicebook has Git and an isolated SDK in `C:\Dev\DimmerDevelopment\sdk` from the [Microsoft Windows binary distribution](https://learn.microsoft.com/en-us/dotnet/core/install/windows#manual-install). The 10.0.405 x64 ZIP matched the [release metadata](https://builds.dotnet.microsoft.com/dotnet/release-metadata/10.0/releases.json) SHA-512 and the host had a valid Windows signature. The local `C:\Dev\DimmerDevelopment\Build-Dimmer.cmd` wrapper completed successfully. Before committing the source, the resulting `Dimmer.dll` matched the live deployment at SHA-256 `28226C3C353D7374F2BCB491499DE99B1E3B31567BB325C3FDD08F190ADAFDCB`. Later builds may report a different source commit. Its SDK settings are process-local. The production app remains self-contained. The test runner uses the existing .NET 8 desktop runtime. The [8.0 release feed](https://builds.dotnet.microsoft.com/dotnet/release-metadata/8.0/releases.json) marks this target out of support. Plan a separate runtime upgrade.

On Spice-PC, invoking the installed SDK triggered maintenance of three existing WebAssembly workload packs, adding 8.0.34 versions of WebAssembly SDK, Mono browser-wasm runtime and AOT cross-compiler. It was interrupted before the next pack completed. No uninstall was attempted. Subsequent builds invoked SDK MSBuild directly with workload resolution disabled and the shared build lease held.

Spicebook's previous portable directory remains intact under `C:\Dev\DimmerDevelopment\rollback-c535e89`. The original third-party app was left in its original location. Exit the current session's Dimmer before starting any earlier version. No automatic login item, service or scheduled task was created.
