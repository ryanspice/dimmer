# Canopy Dimmer · Surface Book prototype

Independent, tray-only Windows 11 dimming candidate. The one controls window adapts the tray, Mica and DPI-aware anchoring pattern from PocketMic 8512ef6; no PocketMic receiver or original Dimmer binary is shipped. The overlay uses full monitor bounds, not the working area, and changes only for a user setting or a display/session event. No timers, GPU capture, startup registration, persistence or automatic launch. Dimming defaults to off; the tray always offers Clear and Exit.

## Acceptance on Spicebook

- At nonzero dimming, test Start, pinned app, clock, tray, desktop context menu and dragging between apps; the overlays must never activate or intercept mouse or touch. Open the Mica panel above the overlay; dismiss it back to the tray without clearing dimming.
- Exercise taskbar auto-hide and Explorer restart; Windows may promote shell surfaces, so do not claim taskbar coverage until these cases pass.
- Rotate the internal panel, change resolution and DPI, attach/remove a monitor with a non-primary origin, sleep/lock/resume. Verify each existing screen has exactly one overlay, removed outputs disappear, and controls stay on screen.
- At the same brightness/dimming and display topology, compare stock and candidate over three matched idle and interaction captures. Measure per-process and DWM CPU/GPU, wakeups, and memory. Target at least 90% less measurable idle CPU cost; if stock is already below measurement resolution, report absolute values instead of a percentage.
- This version uses software attenuation for the requested below-minimum dimming. Internal panel brightness and external DDC/CI are separate follow-up backends, not prerequisites for taskbar dimming.

## Build and run on Windows 11

Install the x64 .NET 8 SDK and Git. From PowerShell:

~~~powershell
git clone https://github.com/ryanspice/canopy-dimmer.git C:\Dev\canopy-dimmer
Set-Location C:\Dev\canopy-dimmer
dotnet build .\Dimmer.csproj
$exe = '.\bin\Debug\net8.0-windows10.0.19041.0\win-x64\Dimmer.exe'
$smoke = Start-Process -FilePath $exe -ArgumentList '--verify-hidden' -PassThru -Wait -WindowStyle Hidden
if ($smoke.ExitCode -ne 0) { throw "Hidden startup test failed: $($smoke.ExitCode)" }
Start-Process -FilePath $exe -WindowStyle Hidden
~~~

The hidden self-test opens no visible window and never applies dimming. To try the app, open the tray icon (possibly under the overflow arrow) and move the dimming slider. **Clear dimming** and **Exit** are available from the tray menu. This prototype does not register itself for startup or replace any existing dimmer.
