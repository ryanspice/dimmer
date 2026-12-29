# Dimmer

[![Windows source v1.2.0](https://img.shields.io/badge/Windows_source-v1.2.0-7454bc)](native/README.md) · **[Windows x64 downloads](https://github.com/ryanspice/dimmer/releases/latest)** · [All tags](https://github.com/ryanspice/dimmer/tags) · [Main branch ZIP](https://github.com/ryanspice/dimmer/archive/refs/heads/main.zip)

I bought a Surface Book with a broken backlight. The Windows brightness slider moved. The screen stayed bright.

I wanted the slider back and the taskbar to dim with everything else.

From the tray, adjust each monitor, toggle HDR where supported, or use **Extra dim** when 0% is still too bright. On my Book I use **… → Extra dim follows Windows brightness**.

The Book keeps its settings when you plug in a monitor. New screens start at 0% Extra dim. Click **?** beside the slider to copy the main display’s dimming, or leave them clear.

Upgrading from 1.1.x keeps your main display’s dimming. Previously configured external screens start clear until you [choose settings for that setup](native/README.md#connecting-displays).

<img src="docs/screenshots/dark.png" width="260" alt="Dark mode with HDR"> <img src="docs/screenshots/light.png" width="260" alt="Light mode"> <img src="docs/screenshots/slim.png" width="260" alt="Slim mode">

If tray registration fails at startup or after a taskbar restart, Dimmer lifts the shade, keeps your settings and tries again. [Check the local logs](native/README.md#tray-recovery-and-logs) if it keeps happening.

Exit Dimmer before upgrading. The installer is unsigned. Choose **Start with Windows** to keep it in the tray.

## Build it on Windows

```powershell
.\native\build.ps1
.\bin\native\DimmerNative.exe
```

[Windows guide](native/README.md) · [macOS and Linux previews](native/desktop/README.md) · [Original WinUI source preview **0.1.0**](Dimmer.csproj)

The original WinUI preview has [basic tray recovery and desktop checks](docs/Windows-verification.md). Use Dimmer Native for the per-display settings above.

Thanks to Nelson Pires for [Dimmer](https://www.nelsonpires.com/software/dimmer) and Alexander Frangos for [Twinkle Tray](https://twinkletray.com/).

## More of my projects

- [PocketMic LAN](https://github.com/ryanspice/pocketmic-lan) turns your phone into a mic for your PC.
- [SynergyWebOS](https://github.com/ryanspice/SynergyWebOS) shares your keyboard and mouse with a rooted webOS TV.
- [HomeWebOS](https://github.com/ryanspice/HomeWebOS) is my custom launcher for LG TVs.

If Dimmer made your screen easier on the eyes, you can [buy me a coffee ☕](https://www.buymeacoffee.com/ryanspice).
