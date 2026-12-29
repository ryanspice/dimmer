# Dimmer Native 1.2.1 for Windows

A standalone x64 Windows tray utility. The native build runs independently of the existing WinUI project. Use one dimming app at a time to avoid stacking shades. Exit other brightness schedulers before testing this one's schedule.

## About Dimmer Native

Choose **About Dimmer Native** in the tray menu for credits. [Dimmer by Nelson Pires](https://www.nelsonpires.com/software/dimmer) inspired the per-screen shade. [Twinkle Tray by Alexander Frangos](https://twinkletray.com/) inspired the tray-based hardware brightness controls.

## Popup appearance

Open **… → Appearance** for Slim mode, a monochrome tray icon that follows the Windows taskbar theme, and separate visibility switches for the popup icon, title, HDR/SDR badge, display selector, sliders, presets, status, link and clear controls. The SDR brightness slider only appears when Windows supplies that control. Slim and normal mode remember their own layouts. Turn off **Slider percentages** to hide values and nits. Turn off **Slider titles** too for shorter, full-width sliders. For precise input, press Tab to focus a slider, type a number and press Enter. The popup title has a separate switch. **Backdrop → Auto (system)** is the default for new and reset settings. It requests Windows’ flyout material when effects are available and uses solid during battery saver. Existing Windows flyout, Mica and solid choices are preserved. Windows theme follows the taskbar theme. The popup uses a solid fallback when system transparency is disabled, in high contrast, in remote sessions or when DWM declines the material. Opening motion respects Windows client-area animation settings. Hide **Three-dot menu** to remove the dots. Right-click the popup or tray icon to reach **Appearance → Reset appearance**. If all controls are hidden, the menu button remains available. The popup matches the active shade and tint on its own monitor. Errors and numeric entry prompts can temporarily show the status line.

## Connecting displays

The Book’s built-in screen keeps its own Extra dim level, Windows brightness setting and offset. On a desktop, Dimmer remembers the first primary display. Changing which screen Windows calls primary leaves that choice in place.

**Upgrading from 1.1.x** keeps the main display’s settings. Other screens start clear the first time you use each setup in 1.2.x, even if you previously saved a shade for them. Their old monitor settings remain in the INI. Upgrading from 1.2.0 keeps your existing choices for each setup.

New external screens start at **0% Extra dim** with automatic dimming and linking off. The **?** beside Extra dim is available even when the main display is selected. If you hide that slider, use **… → Use main display dimming**. Nothing pops up when you connect a screen.

- Ignore **?** to keep the defaults and decide later. Choose **No** to keep those defaults and dismiss the question for this setup.
- Choose **Yes** to copy the main display’s current Extra dim percentage to the unconfigured screens. With the Book closed, Dimmer uses its last saved level. If the Book follows Windows, the copied percentage includes the offset. It does not follow later backlight changes. Inherited displays participate in scheduled, app and idle dimming. Their hardware brightness stays unchanged.
- To set a different level, select a screen and adjust Extra dim yourself. That screen keeps its manual choice when you answer for the others.

Dimmer remembers each combination of displays separately, including external-only and mirrored setups. Mirrored screens share a single shade while duplicated. Switching back restores your previous settings. Changing a port can give Windows a new monitor ID.

When a monitor returns, it catches up with the schedule or active app profile without resetting adjustments on other screens. If you inherit a temporary app profile, the new screen returns to the main display’s usual dim level when the profile ends.

If Windows cannot identify all the screens, you can still dim them manually. Temporary levels survive retries while the same layout remains connected. Dimmer clears them when the layout changes and never saves them under a Windows display number.

**Replacing a desktop monitor** requires a one-time choice. Disconnect the previous main display, select the replacement, then choose **… → Use as main display** and confirm. The new main keeps its current dimming and becomes eligible for scheduled and app-specific hardware brightness changes. The option is unavailable on a Book, on mirrors, and while Windows cannot identify the setup.

## Follow Windows brightness

For a built-in panel stuck at full backlight, select the panel and open **… → Extra dim follows Windows brightness**. Dimmer reads brightness through WMI every 1.5 seconds until Windows sends a brightness notification. It then uses the level in each notification, confirms it through WMI a second later, and keeps a 15-second backup check. A missed change restores faster polling. It applies 100 minus the reported percentage, capped at 75% Extra dim before any offset. For example, 38% brightness gives 62% Extra dim. The reading reflects changes exposed by the driver, including automatic adjustments when reported. It does not measure actual panel luminance. If the backlight still works, the additional shade may be too dark.

While following Windows, toggle **… → Edit dim offset**. Use − to brighten and + to darken in one-point steps. Click the center to reset. Hide the editor with the same menu command. Dimmer saves the signed correction per display and limits the resulting shade to 0–90%. The offset applies after the 75% cap, so it still works at minimum Windows brightness. For example, 36% Windows brightness with a −10 offset gives 54% Extra dim.

**Include taskbar** also tracks classic and XAML tray overflow windows, Notifications, Quick Settings, Widgets, Start and Search. Dimmer checks after shell show, uncloak and foreground events and again at 380 and 900 ms. Checks deferred during a Dimmer menu resume when it closes. Recovery raises only Dimmer’s own click-through layers. Windows may reserve higher stacking levels for shell surfaces.

Turning the option off restores the manual shade. Moving the Extra dim slider changes the offset and keeps following. Clear exits follow mode. Pause suspends it. Follow takes precedence over preset shade values, and idle dimming can darken the screen further. A missed sample keeps the last reading. If a rescan finds no matching WMI panel, Dimmer keeps the last reading and tries again. It also saves that reading, so the right shade is there at sign-in before Windows reports the brightness. The mode itself never writes hardware brightness.

## Dimming Windows system popups

In the tray menu, enable **Include taskbar**, then **Dim system popups (single SDR display)**. This optional mode uses the [Windows full-screen color effect](https://learn.microsoft.com/en-us/windows/win32/api/magnification/nf-magnification-magsetfullscreencoloreffect) so Quick Settings and Notifications can follow Extra dim even when Windows places them above normal overlays. It changes desktop RGB output and leaves hardware brightness and zoom alone. Avoid this mode if you use another desktop color filter.

The effect applies across the desktop, so Dimmer uses the regular click-through shade for multiple displays, cloned screens, HDR, unknown display modes, active zoom or an existing nonidentity full-screen color effect. Pause, Clear, session lock and normal exit release the effect if it still matches Dimmer’s last write. Uncheck **Dim system popups** to return to the regular shade. Screen captures may differ from physical output.

## Dim the mouse pointer

Windows draws the pointer above every dimming layer, so it normally stays bright. Turn on **Dim mouse pointer** in the tray menu to use darker copies of your own pointers, including their size and animations. With several displays, the pointer matches the least dimmed one. Inverting pointers become light with a dark edge. While HDR is on, Dimmer adjusts the pointer and its own panel to match how Windows blends the shade.

Pause, Clear, lock and exit bring your originals back, and so does a Windows security prompt while it is open. If Dimmer is force-closed, reopening it restores them. Apps that draw their own pointer, such as some games and design tools, keep theirs bright.

## Install on Windows

Get the installer, standalone executable and SHA-256 checksums from [Windows releases](https://github.com/ryanspice/dimmer/releases). Check the version on the release page or [build 1.2.1](#build-and-launch) from this source. The binaries are unsigned. Exit any running copy first. If you use a portable DimmerNative.ini beside the old executable, copy it beside the new one before launching to keep those settings.

## Build and launch

Build on Windows x64 with Visual Studio 2022 Build Tools (Desktop C++ and Windows SDK) or LLVM-MinGW. The script selects LLVM-MinGW only when clang++ reports an x64 MinGW target. Otherwise it uses MSVC. Supply its clang++.exe path with -Compiler if needed.

```powershell
.\native\build.ps1
.\bin\native\DimmerNative.exe
```

For a portable build, copy the resulting executable by itself. Launch with `--tray` to start hidden.

For a per-user installer, install NSIS 3 and run `.\native\build-installer.ps1`. Supply `-MakeNSIS` with the compiler path if needed. Exit Dimmer before installing or upgrading. Run the setup executable in `bin\installer` and select **Start with Windows** to launch in the tray at sign-in. For unattended installation use `/S /STARTUP`. Silent setup leaves the app closed until you launch it or sign in.

Setup installs to `%LOCALAPPDATA%\Programs\DimmerNative` and adds a Start menu shortcut. Right-click the tray icon to toggle **Start with Windows** later. Exit Dimmer and use Windows **Installed apps** to uninstall. Settings and logs are retained.

Clear dimming resets the shades on the connected displays. Pause is temporary. See [Connecting displays](#connecting-displays) for what happens when you dock or undock.

## Controls

- Left-click the sun to open or dismiss the panel. Choose the display by name or number. Right-click the icon or open the three dots for options. Escape or clicking outside the panel, including on the taskbar, dismisses it. Click a percentage or tab to a slider, type a value and press Enter. Tab moves between controls, arrows adjust sliders and Enter activates buttons.
- Brightness adjusts an internal backlight through WMI or a supported external display through DDC/CI. Extra dim adds a black layer from 0 to 90%. Displays without a hardware control still support dimming. Duplicated outputs with ambiguous hardware mapping are skipped.
- Link displays sends the same levels to all available screens. Use **Display limits** to set a minimum and maximum from the selected display's current brightness. Limits apply to presets and commands too. DDC contrast steps target the selected screen only.
- Scroll over the tray icon for brightness or hold Shift to adjust dimming. Middle-click pauses or resumes the shade. In the panel scroll over Extra dim to adjust the shade.
- Ctrl+Alt+Up/Down changes brightness. Ctrl+Alt+Right/Left changes extra dimming. Ctrl+Alt+Home clears all shades. Disable global shortcuts in the menu if another app uses them.
- **Clear dimming** and **Exit Dimmer** remove software layers. Hardware changes persist on the monitor. **Turn displays off** requests Windows display sleep.
- **Include taskbar** uses full monitor bounds. Turning it off uses the Windows work area. A shell event triggers an order check and raises displaced layers without activating them. Exclusive fullscreen, secure desktop and shell extensions can change coverage.

- The tray menu offers warm tint, Windows/light/dark themes, per-display DDC volume and power, and SDR content brightness steps on supported HDR displays. DDC volume assumes a 0–100 scale. Power-off may require the physical power button to wake. Windows display sleep is separate.
- HDR reads require active HDR and advanced color info v2. The experimental SDR write uses an undocumented Windows packet, as in [Twinkle Tray’s HDR adapter](https://github.com/xanderfrangos/twinkle-tray/blob/v1.17.2/src/modules/windows-hdr/windows-hdr.cc). The HDR switch requests a mode change only on supported modern paths. Older Windows drivers with only legacy advanced color information show a read-only status. Windows menus follow the popup theme and defer to system drawing in high contrast.

## HDR and reconnects

The badge reports Windows HDR state on the selected output. **Brightness** adjusts the hardware backlight. **SDR brightness** sets the white level Windows uses for standard content while HDR is on. The nits shown are the [Windows reference white level](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-displayconfig_sdr_white_level), not a measurement of the panel. **Extra dim** adds a software shade. Click the HDR switch at the top or focus it with Tab and press Space. This changes Windows HDR only on the selected display, even when linked. The screen may briefly blank. Dimmer rechecks Windows before showing the new state. SDR-only, mirrored and unidentified outputs have no switch.

Opening the panel, Windows settings changes and a 15-second timer check active paths and HDR without DDC writes. The app rescans after device changes, unlock and resume. At sign-in, unlock and resume it applies the last known shade first, without waiting for the monitors to answer. Failed queries and missing displays trigger retries at 1, 3, 10, 30 and then 60 seconds. Newly connected displays with no initial hardware reading get three early retries. The app checks active monitor identities before writes and skips ambiguous mirrors. A disconnected display can acquire a new ID on a different port.

## Start with Windows

**Start with Windows** registers a sign-in task for your account, named `DimmerNative-<username>`. It avoids the delay Windows adds to ordinary startup apps. Turn it off from the Dimmer menu or in Task Scheduler. It does not appear in Task Manager's startup list. If Windows blocks the task, Dimmer uses the ordinary startup entry. Upgrades leave startup off if you turned it off in Task Scheduler or Task Manager.

## Tray recovery and logs

If Dimmer cannot register its icon at startup or after a taskbar restart, Dimmer lifts the shade and keeps your saved levels. It retries after 1, 2, 4, 8 and 16 seconds, then every 30 seconds. When the icon comes back, Dimmer reapplies the shade. To quit while the icon is missing, reopen Dimmer, right-click the panel and choose **Exit Dimmer**.

Press **Win + R**, enter `%LOCALAPPDATA%\DimmerNative` and open the log that matches the problem. Both logs use UTC and stay on this PC even when settings are in OneDrive.

- **Missing icon or unexpected exit** — In `lifecycle.log`, look for `start-tray` or `start-panel`, then `tray-ready`. On the sixth failed attempt, `tray-retrying-30s` marks the slower retry interval and repeats every 30 minutes while retries continue. An open panel shows the warning. Otherwise, Dimmer can show a ten-second notice without taking focus. Recovery dismisses the notice unless you activated the panel.
- **Missing monitor or HDR control** — In `display-events.log`, check the display count, active paths, white levels and error codes. The log starts over at 256 KiB and omits serial numbers and window titles.

For an unexpected exit, compare entries with the same process ID (`pid`). A normal shutdown ends with `event=exit detail=0`. If that line is missing, check **Event Viewer → Windows Logs → Application** at the same time. A missing entry alone cannot distinguish a crash from a forced stop or interrupted shutdown. A drop in `uptime_ms` between launches indicates Windows restarted.

The lifecycle log rotates at 256 KiB and keeps one backup (`lifecycle.log.1`). If a reader locks the backup, the current log can grow to 512 KiB. Writes then pause until rotation succeeds. The next successful entry in the same process reports how many entries were missed in `skipped`.

## Presets and automation

Day starts at 07:00 with 80% brightness and no shade. Evening starts at 18:00 with 45% brightness and 20% shade. Night starts at 22:00 with 20% brightness and 55% shade. **Save current levels as** replaces a preset using the selected screen. Scheduling is opt-in. It sets brightness and shade on the main display and only the shade on screens that inherited its dimming. Manual adjustments on scheduled screens last until the next time boundary or restart. Idle dimming adds a minimum 55% shade after five minutes on the main and inherited screens and restores the previous shade on activity.

Right-click the tray icon and choose **Settings location → Open current folder** to find your settings. **Choose folder** copies your settings into a new settings.ini and switches immediately. If one already exists, Dimmer asks before loading it on the next launch. **Use default on next launch** returns to your original portable or local file. The folder choice stays on this PC.

For OneDrive, choose a separate folder per computer, such as `OneDrive\Dimmer\Laptop`. Keep it available offline. Sharing one file between running copies can overwrite changes. If your chosen folder is unavailable at startup, Dimmer uses the portable or local file and checks the folder every five seconds for up to ten minutes. It waits for you to unlock Windows and finish any open menu, prompt or slider adjustment before switching.

If a dimming change fails to save, leave Dimmer running while the folder recovers. Dimmer keeps the change in memory and retries even if the display disconnects. Unsaved changes can be lost if you exit while the file is still unavailable.

By default, preferences live in `%LOCALAPPDATA%\DimmerNative\settings.ini`. To customize the schedule, exit first and set Hour0, Hour1 and Hour2 under [Dimmer] to ascending whole hours from 0 through 23. Invalid sequences use the defaults. Display limits are keyed by the Windows monitor interface path. Changing ports or adapters can change that identity.

For portable mode create an empty DimmerNative.ini beside the executable before launch. It takes precedence over Local AppData. Exit before editing. Use a writable folder.

| INI section | Options |
|---|---|
| [Dimmer] | Theme 0 follows Windows, 1 light, 2 dark. Tint is a decimal Windows COLORREF. Scroll enables the tray wheel. Step sets the wheel and hotkey increment from 1 to 50. RefreshSeconds defaults to 0 (event-driven), positive values use at least 5 seconds. |
| [Dimmer] | DimPointer=1 dims the mouse pointer. DimSystemPopups=1 and IncludeTaskbar=1 match the tray options. |
| [Dimmer] | Set Schedule=1 for automatic presets. Hour0 through Hour2 and Minute0 through Minute2 set ascending local starts. Brightness0 through Brightness2 and Shade0 through Shade2 hold the levels. |
| [Dimmer] | Solar=1 uses sunrise and sunset for the first two scheduled presets. Supply Latitude100 and Longitude100 as signed hundredths of degrees, east positive. [NOAA equations](https://gml.noaa.gov/grad/solcalc/solareqns.PDF) use the current Windows UTC offset. Missing coordinates, polar conditions or sunset after Night fall back to fixed times. |
| [Dimmer] | Idle=1 enables IdleMinutes (1–1440) and IdleShade (0–90). Profiles=1 enables foreground rules. |
| [Profiles] | Map an executable filename to 0 for Day, 1 for Evening or 2 for Night. For example, reader.exe=1. Foreground changes apply the preset to the main display and the preset shade to screens that inherited its dimming. Dimmer checks again every 15 seconds, or every second if the foreground hook is unavailable. Returning to an unlisted app restores the previous levels, then schedule changes apply. |
| [Dimmer] and [Setup-…] | MainDisplay holds the main monitor ID. BuiltIn=1 in the panel’s own section protects its identity when Windows hides the internal path. Setup sections remember Link and the separate software shade for each external output. Mode 1 is manual, 2 inherits dimming rules. Unanswered outputs have no saved mode. |
| [full monitor ID from --List] | Name, Order (lowest first), Shade, FollowWindows, DimOffset (−90 to 90), Minimum, Maximum and Midpoint. Midpoint is the hardware percentage at a logical 50%, from 1 to 99. Two linear segments join 0, midpoint and 100. Limits clamp the logical brightness. VcpCode enables a custom DDC menu (1–255 except power), with 11 steps to VcpMax (default 100). Per-screen Brightness0…2 and Shade0…2 override global presets. |
| [Hotkeys] | Key1…5 are Windows virtual-key numbers for clear, brightness up/down and shade up/down. Zero disables a binding. Modifiers1…5 use the Windows mask (Alt 1, Ctrl 2, Shift 4, Win 8). Target2…5 accept a full monitor ID or * for all, otherwise use selected/linked displays. |

## Command line

Use --List to print monitor numbers, IDs and names. Run the tray app first for other commands. Numbering follows the panel. Commands use the selected target even when Link displays is on.

```powershell
.\DimmerNative.exe --List
.\DimmerNative.exe --Panel
.\DimmerNative.exe --MonitorID=UID123 --Offset=-5 --Overlay
.\DimmerNative.exe --MonitorNum=1 --Set=50
.\DimmerNative.exe --All --Offset=-5
.\DimmerNative.exe --All --Dim=20
.\DimmerNative.exe --clear
```

Exit 0 means accepted for panel and shade commands, or confirmed by readback for every queued hardware command. --All skips unsupported screens. Exit 2 indicates invalid syntax, 3 no running app, 4 delivery failure, 5 busy or unavailable, 6 failed confirmation and 7 timeout after 10 seconds. A failed confirmation can still mean the hardware changed. Refresh before repeating a command. Periodic hardware refresh is off by default. Lightweight display and HDR probes run independently.

Choose either --Panel or --Overlay. The command set follows the [1.17.2 reference](https://github.com/xanderfrangos/twinkle-tray/blob/v1.17.2/README.md). --MonitorID accepts a unique case-insensitive substring. Ambiguous matches fail. --Panel opens the controls and --Overlay briefly shows the panel without activation. Raw CLI commands are off by default. Set AllowRawVcp=1 under [Dimmer] and restart to enable them. --VCP=code:value sends a raw DDC command in decimal or hex (0x prefix). Check the monitor manual first. Raw writes bypass calibrated limits and may change power or input.

## Security boundaries

Run as a standard user from a folder you control. Treat the executable and its portable configuration as trusted files. Local Windows messages are not authenticated. Other apps on the same desktop at a compatible integrity level can request brightness changes. Enabling raw VCP extends that access to device-specific settings. Keep it disabled unless needed. The tray menu has separate controls for power, volume and custom features. Diagnostic logs stay on this PC.

## Coverage and remaining work

| Reference area | Native coverage | Still open |
|---|---|---|
| [Dimmer 2.0.1](https://www.nelsonpires.com/software/dimmer) | Per-screen shade, linked controls, tint, portable settings, resume, taskbar coverage | Full range and behavior comparison, visible multi-monitor and touch tests |
| [Twinkle Tray 1.17.2](https://github.com/xanderfrangos/twinkle-tray/releases/tag/v1.17.2) controls | WMI, DDC brightness and contrast, VCP, monitor volume and power, SDR content brightness, calibration, hotkeys | Custom feature sliders, device-specific normalizations, hardware write/readback on the PC, mixed-DPI docking |
| Automation | Three timed presets, sunrise/sunset, per-display overrides, idle, app profiles, startup | Arbitrary event lists, gradual transitions, profile editor, full action binding and startup policies |
| Shell and integration | Tray and wheel, light/dark, temporary panel, CLI | Separate compact OSD, personalization options, translations, settings migration, UDP integration and updater |

## Verification

Run `./native/test.ps1 -Transparent` after building to store results in a fresh .ai/evidence folder. For a manual check from a writable directory, run `Start-Process .\DimmerNative.exe -ArgumentList '--check' -Wait -PassThru`. Inspect Dimmer-check.txt and Dimmer-panel.png in the working directory. Each check replaces those two outputs. A nonzero process exit indicates failure.

- --check reads the displays, renders the production panel offscreen and checks range conversions, schedule boundaries, command parsing and slider mapping.
- --check-transparent exercises tray registration and taskbar recovery at zero opacity. A hit test at zero opacity does not establish visible-shade input behavior.
- --check-overlay also registers a temporary icon, applies 2% dimming, lowers only its own shades and invokes the repair handler. It checks window order, focus and work area bounds, then clears. A taskbar hidden behind another surface skips the hit test.
- --check-backlight writes the current WMI brightness back unchanged and reads it again. It does not exercise external monitor writes.

For live acceptance verify Start, tray icons, pinned apps and touch on an unlocked desktop. Check mixed DPI, Explorer restart, docking, lock and resume, hardware hotkeys, actual monitor response, wheel input and schedules. The order check alone cannot establish visual coverage or click delivery.
