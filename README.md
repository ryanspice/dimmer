# Dimmer

[![Windows build](https://github.com/ryanspice/dimmer/actions/workflows/build.yml/badge.svg)](https://github.com/ryanspice/dimmer/actions/workflows/build.yml)
[![Source version](https://img.shields.io/badge/source%20version-0.1.0-blue)](#build-and-run)

Dim the whole Windows display from the system tray, including below the monitor's lowest brightness setting. The tray normally opens one small Mica flyout. A basic tray stays available if Windows cannot supply the WinUI application factory at startup. The dimming layer is separate from the controls: it is designed to sit above the desktop without taking focus or intercepting clicks.

**Status** — Windows x64 source preview **0.1.0**, developed and tested on Windows 11. There is no signed installer or packaged release yet. On the Surface Book and desktop PC, Windows confirmed tray registration and a test button received a click through a temporary shade. See [startup checks and measurements](docs/Windows-verification.md). Full taskbar, touch, docking and matched old-app comparisons remain open.

## Why I built it

I bought a Surface Book with a broken backlight and have relied on dimming tools ever since. The tools helped me keep using the machine, but they never worked quite the way I wanted: the taskbar could sit outside the dim layer and display changes could leave things out of sync. Dimmer is a software workaround, not a repair for a failed backlight. The replacement should just dim the screen: Start, the tray and the apps underneath should still receive every click. The only visible app window should be the controls I asked to open.

The other goal is idle cost. A static shade doesn't need to capture the desktop or redraw on a timer. This project uses small, event-driven layers so there is something concrete to compare against the old setup. The 90% idle CPU reduction remains an unverified target. On the Surface Book, the local Release app used 0.015625 CPU seconds over 30.247 seconds of idle time, with a mean working set of 95.24 MiB. This sample has no matching run of the old app.

## What it does

| Feature | Current behavior |
| --- | --- |
| Tray controls | Left-click to toggle the flyout. The slider runs from 0% to 75% software dimming. |
| Clear and Exit | **Clear dimming** restores the undimmed display and keeps the app running. **Exit** also removes the tray app. |
| Display coverage | One click-through layer per active monitor. It uses full monitor bounds, not only the work area. |
| Display changes | Reconciles layers on display changes and resume. It clears them on session lock and reapplies the current level on unlock. |
| App switching | The passive layers are not normal task-switcher windows. Opening the flyout is the only interaction that deliberately brings controls forward. |
| Local operation | No login, telemetry, network connection, startup entry or saved brightness profile. Relaunching starts with dimming off. |

## Build and run

Install Git and an **x64 .NET SDK** on Windows 11. SDK 10.0.405 and 8.0.428 built this target. Use a supported SDK for new development. The app still targets .NET 8, which needs a separate runtime upgrade. The first build restores the pinned Windows App SDK packages. You don't need administrator access to run Dimmer.

Run this once in PowerShell:

~~~powershell
New-Item -ItemType Directory -Force C:\Dev | Out-Null
git clone https://github.com/ryanspice/dimmer.git C:\Dev\dimmer
Set-Location C:\Dev\dimmer
dotnet build .\Dimmer.csproj
~~~

If you've already cloned it, use `git pull --ff-only` from the existing checkout instead. The WinUI build output is a directory; keep its supporting files together with the executable.

### Check startup before dimming

~~~powershell
$exe = '.\bin\Debug\net8.0-windows10.0.19041.0\win-x64\Dimmer.exe'
$smoke = Start-Process -FilePath $exe -ArgumentList '--verify-hidden' -PassThru -Wait -WindowStyle Hidden
if ($smoke.ExitCode -ne 0) { throw "Hidden startup failed: $($smoke.ExitCode)" }
~~~

Exit any running copy of **this** app before the smoke test. The test boots WinUI, creates the flyout without showing it, probes a hidden layered window, and exits. It does not open the tray or change the display. Exit 3 means another copy owns the session. Exit 4 means WinUI activation failed. On normal launch only, a missing WinUI factory (0x80040111 before initialization) opens the basic Windows Forms tray controls instead.

### Desktop checks

Run the checks below in an unlocked Windows session with the .NET 8 desktop runtime. The startup check briefly registers a test icon and injects the early activation failure. The input check uses a temporary 2% shade. Click the test button once. It clears on click or after 45 seconds. The bounds check resizes its own shade, then verifies that a local settings notification restores full coverage. The optional 40-second sample measures the test process with its shade off, at 2%, and off again. Neither check changes Windows display settings.

~~~powershell
dotnet build .\tests\DesktopChecks.csproj -c Release
$checks = '.\tests\bin\Release\net8.0-windows\DesktopChecks.exe'
& $checks --startup
& $checks --input
& $checks --bounds
# Optional, with a steady desktop and no other shade active
& $checks --sample
# With one running copy, verify shell registration by process ID.
& $checks --tray (Get-Process Dimmer).Id
~~~

### Use the app

~~~powershell
Start-Process -FilePath $exe -WindowStyle Hidden
~~~

1. Find **Dimmer** in the notification area. Check the tray overflow arrow if the icon is hidden.
2. Open the flyout and try a low setting, such as 15%. Close the flyout, then try Start, the clock and a pinned app. They should remain clickable.
3. If you already use another dimming app, exit it manually before comparing the two. This project does not stop or uninstall any other dimmer. If layers appear to stack, clear Dimmer first.
4. To undo the effect, right-click the tray icon and use **Clear dimming**. Use **Exit** to stop completely.

## How it works

- [App.xaml.cs](App.xaml.cs) owns the tray lifecycle and WinUI 3 Mica flyout. Its placement follows the taskbar's monitor and DPI.
- [DimLayer.cs](DimLayer.cs) uses native [Windows layered windows](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features) with alpha, click-through and no-activation styles. It does not read the screen, apply a filter to captured pixels or poll the display.
- [ShellBroadcasts.cs](ShellBroadcasts.cs) listens for system setting changes and Explorer's taskbar recreation. A hidden notification window has no controls.
- [Dimmer.csproj](Dimmer.csproj) specifies the x64 Windows build and pinned UI SDK dependencies.

## Automated builds and platform targets

GitHub Actions builds Windows x64 on pushes and pull requests to main. It checks that the project, manifest and README agree on the version and verifies that the executable was produced. The badge reports the actual workflow result. CI does not publish binaries or exercise clicks, displays or the system tray.

| Platform | Status |
| --- | --- |
| Windows 11 x64 | Release build, hidden startup, lasting tray registration and the click-through check passed on two Windows 11 machines. Full device acceptance remains open. |
| Older Windows | **Unverified.** Test Windows 10 with a plain native flyout when Mica is unavailable. A standalone legacy build for still-older Windows needs its own compiler/runtime and physical acceptance. Not available yet. |
| macOS | **Unsupported in this preview and unverified.** Planned menu-bar app and one passive, click-through layer per display. No package or support claim yet. |
| Linux | **Unsupported in this preview and unverified.** Planned separately for X11 and Wayland. Desktop/compositor support determines whether a passive layer is feasible; a test on one desktop will not count for all. |

The cross-platform goal is the same small tray or menu-bar workflow, not identical rendering code. Each target needs its own build, input-pass-through and multi-display checks.

## Limitations and verification

This is a software shade, not a backlight controller. It does not change the hardware brightness setting or claim panel power savings. The [display controls plan](docs/Display-controls.md) covers hardware controls, per-monitor presets, sensors, schedules and HDR separately from this preview. A fullscreen application, system security surface or shell change can affect overlay order; test the apps and display modes you use.

For a real comparison on a Surface Book:

- Try Start, pinned apps, Explorer, touch, the notification area and taskbar auto-hide. Restart Explorer while dimming is active and check that the tray and correct layering return.
- Rotate, change DPI or resolution, dock an external display, and lock/resume. Check that the shade covers each active monitor without gaps or stale layers.
- Compare the old and new dimmers separately at the same apparent brightness, topology and power mode. Capture several matched idle and interaction runs, including both process and DWM CPU/GPU cost, wakeups and memory. If the old dimmer is already below measurement resolution, publish absolute numbers rather than a percentage.

For bug reports, include the Windows build, display count, DPI, whether the taskbar auto-hides, and steps to reproduce. Don't include screenshots with private contents. If dimming is stuck, clear or exit from the tray before collecting anything.
