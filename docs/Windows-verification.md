# Windows verification · 17 December 2026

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
| Normal launch | PID 23772, session 1, independent checks through 96.7 s | PID 41520, session 1, independent checks through 52.8 s |
| Shell registration | HRESULT 0, nonempty icon bounds | HRESULT 0, nonempty icon bounds |
| 2% test layer | Native hit-test, button click and target after clear passed | Native hit-test, button click and target after clear passed |
| Sample duration | 30.247 s | 30.133 s |
| Process CPU time | 0.015625 s | 0 s recorded |
| Mean working set | 95.24 MiB | 108.81 MiB |
| Mean private memory | 25.23 MiB | 124.21 MiB |

The test used the production `DimLayer` source and its own button, with automatic cleanup. Shell checks used [Shell_NotifyIconGetRect](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyicongetrect) for the verified process and the first [.NET 8 NotifyIcon ID](https://github.com/dotnet/winforms/blob/v8.0.26/src/System.Windows.Forms/src/System/Windows/Forms/NotifyIcon.cs). Shell registration does not prove flyout usability. No full taskbar, monitor-resize, dock, touch, sleep or lock acceptance was recorded. Other Windows versions, macOS and Linux remain unverified.

Samples measured each idle process after startup, with no requested dimming changes, using process CPU deltas and six memory samples five seconds apart. Zero recorded CPU time means no increment was visible at this resolution. No matched old-app baseline, hardware backlight change, panel luminance, system-wide power, GPU or DWM measurements were taken. No power-saving or percentage-improvement claim follows.

## Tooling and rollback

Spicebook has Git and an isolated SDK in `C:\Dev\DimmerDevelopment\sdk` from the [Microsoft Windows binary distribution](https://learn.microsoft.com/en-us/dotnet/core/install/windows#manual-install). The 10.0.405 x64 ZIP matched the [release metadata](https://builds.dotnet.microsoft.com/dotnet/release-metadata/10.0/releases.json) SHA-512 and the host had a valid Windows signature. Run `C:\Dev\DimmerDevelopment\Build-Dimmer.cmd` to rebuild the isolated checkout. Its SDK settings are process-local. The production app remains self-contained. The test runner uses the existing .NET 8 desktop runtime. The [8.0 release feed](https://builds.dotnet.microsoft.com/dotnet/release-metadata/8.0/releases.json) marks this target out of support. Plan a separate runtime upgrade.

On Spice-PC, invoking the installed SDK triggered maintenance of three existing WebAssembly workload packs, adding 8.0.34 versions of WebAssembly SDK, Mono browser-wasm runtime and AOT cross-compiler. It was interrupted before the next pack completed. No uninstall was attempted. Subsequent builds invoked SDK MSBuild directly with workload resolution disabled and the shared build lease held.

Spicebook's previous portable directory remains intact under `C:\Dev\DimmerDevelopment\rollback-c535e89`. The original third-party app was left in its original location. Exit the current session's Dimmer before starting any earlier version. No automatic login item, service or scheduled task was created.
