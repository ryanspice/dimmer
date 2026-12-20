# Dimmer Native

A standalone x64 Windows tray utility. The native build runs independently of the existing WinUI project. Use one dimming app at a time to avoid stacking shades. Exit other brightness schedulers before testing this one's schedule.

## Build and launch

Build on Windows x64 with Visual Studio 2022 Build Tools (Desktop C++ and Windows SDK) or LLVM-MinGW. The script selects LLVM-MinGW only when clang++ reports an x64 MinGW target. Otherwise it uses MSVC. Supply its clang++.exe path with -Compiler if needed.

```powershell
.\native\build.ps1
.\bin\native\DimmerNative.exe
```

Copy the resulting executable by itself. No installer or admin privileges are required. Launch with --tray to start hidden. Startup is opt-in through the tray menu. Extra dim is restored by display ID. A new configuration starts clear. Schedules and foreground profiles can change hardware levels automatically when enabled. Clear dimming resets saved shades. Pause is temporary.

## Controls

- Left-click the sun to open or dismiss the panel. Choose the display by name or number. Right-click the icon or open the three dots for options. Escape dismisses the panel. Click a percentage or tab to a slider, type a value and press Enter. Tab moves between controls, arrows adjust sliders and Enter activates buttons.
- Brightness adjusts an internal backlight through WMI or a supported external display through DDC/CI. Extra dim adds a black layer from 0 to 75%. Displays without a hardware control still support dimming. Duplicated outputs with ambiguous hardware mapping are skipped.
- Link displays sends the same levels to all available screens. Use **Display limits** to set a minimum and maximum from the selected display's current brightness. Limits apply to presets and commands too. DDC contrast steps target the selected screen only.
- Scroll over the tray icon for brightness or hold Shift to adjust dimming. Middle-click pauses or resumes the shade. In the panel scroll over Extra dim to adjust the shade.
- Ctrl+Alt+Up/Down changes brightness. Ctrl+Alt+Right/Left changes extra dimming. Ctrl+Alt+Home clears all shades. Disable global shortcuts in the menu if another app uses them.
- **Clear dimming** and **Exit Dimmer** remove software layers. Hardware changes persist on the monitor. **Turn displays off** requests Windows display sleep.
- **Include taskbar** uses full monitor bounds. Turning it off uses the Windows work area. A shell event triggers an order check and raises displaced layers without activating them. Exclusive fullscreen, secure desktop and shell extensions can change coverage.

- The tray menu offers warm tint, Windows/light/dark themes, per-display DDC volume and power, and SDR content brightness steps on supported HDR displays. DDC volume assumes a 0–100 scale. Power-off may require the physical power button to wake. Windows display sleep is separate.
- HDR reads require active HDR and advanced color info v2. The experimental SDR write uses an undocumented Windows packet, as in [Twinkle Tray’s HDR adapter](https://github.com/xanderfrangos/twinkle-tray/blob/v1.17.2/src/modules/windows-hdr/windows-hdr.cc). No HDR mode changes are requested.

## HDR and reconnects

The badge reports Windows HDR state on the selected output. **Brightness** adjusts the hardware backlight. **SDR brightness** sets the white level Windows uses for standard content while HDR is on. The nits shown are the [Windows reference white level](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-displayconfig_sdr_white_level), not a measurement of the panel. **Extra dim** adds a software shade. The controls do not toggle Windows HDR. Use the display settings shortcut to change HDR mode.

Opening the panel, Windows settings changes and a 15-second timer check active paths and HDR without DDC writes. The app rescans after device changes, unlock and resume. Failed queries and missing displays trigger retries at 1, 3, 10, 30 and then 60 seconds. Newly connected displays with no initial hardware reading get three early retries. The app checks active monitor identities before writes and skips ambiguous mirrors. A disconnected display can acquire a new ID on a different port.

The local display-events.log beside the settings file stores UTC inventory and mode events, display counts, path availability, white levels and error codes. It starts over after 256 KiB. No serial numbers or window titles are recorded.

## Presets and automation

Day starts at 07:00 with 80% brightness and no shade. Evening starts at 18:00 with 45% brightness and 20% shade. Night starts at 22:00 with 20% brightness and 55% shade. **Save current levels as** replaces a preset using the selected screen. Scheduling is opt-in and targets all displays. Manual adjustments last until the next time boundary or restart. Idle dimming adds a minimum 55% shade after five minutes and restores the previous shade on activity.

Preferences live in `%LOCALAPPDATA%\DimmerNative\settings.ini`. To customize the schedule, exit first and set Hour0, Hour1 and Hour2 under [Dimmer] to ascending whole hours from 0 through 23. Invalid sequences use the defaults. Display limits are keyed by the Windows monitor interface path. Changing ports or adapters can change that identity.

For portable mode create an empty DimmerNative.ini beside the executable before launch. It takes precedence over Local AppData. Exit before editing. Use a writable folder.

| INI section | Options |
|---|---|
| [Dimmer] | Theme 0 follows Windows, 1 light, 2 dark. Tint is a decimal Windows COLORREF. Scroll enables the tray wheel. Step sets the wheel and hotkey increment from 1 to 50. RefreshSeconds defaults to 0 (event-driven), positive values use at least 5 seconds. |
| [Dimmer] | Set Schedule=1 for automatic presets. Hour0 through Hour2 and Minute0 through Minute2 set ascending local starts. Brightness0 through Brightness2 and Shade0 through Shade2 hold the levels. |
| [Dimmer] | Solar=1 uses sunrise and sunset for the first two scheduled presets. Supply Latitude100 and Longitude100 as signed hundredths of degrees, east positive. [NOAA equations](https://gml.noaa.gov/grad/solcalc/solareqns.PDF) use the current Windows UTC offset. Missing coordinates, polar conditions or sunset after Night fall back to fixed times. |
| [Dimmer] | Idle=1 enables IdleMinutes (1–1440) and IdleShade (0–75). Profiles=1 enables foreground rules. |
| [Profiles] | Map an executable filename to 0 for Day, 1 for Evening or 2 for Night. For example, reader.exe=1. A one-second check applies the preset to all displays. Returning to an unlisted app restores the previous levels, then schedule changes apply. |
| [full monitor ID from --List] | Name, Order (lowest first), Shade, Minimum, Maximum and Midpoint. Midpoint is the hardware percentage at a logical 50%, from 1 to 99. Two linear segments join 0, midpoint and 100. Limits clamp the logical brightness. VcpCode enables a custom DDC menu (1–255 except power), with 11 steps to VcpMax (default 100). Per-screen Brightness0…2 and Shade0…2 override global presets. |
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
